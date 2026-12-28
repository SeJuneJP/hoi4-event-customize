#include "steam_installer.hpp"

#include <windows.h>
#include <tlhelp32.h>
#include <bcrypt.h>
#include <shlobj.h>

#include <array>
#include <atomic>
#include <fstream>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <system_error>
#include <vector>

namespace fs = std::filesystem;

namespace prank {
namespace {
constexpr auto mod_name = "hoi4_event_prank";
constexpr auto bridge_name = "version.dll";
constexpr auto receipt_name = "version.dll.event-prank.sha256";
constexpr auto backup_name = "version.dll.before-event-prank.bak";
std::atomic<unsigned> temp_id{0};

fs::path temp_near(fs::path path) {
    path += L".ep-tmp-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(++temp_id);
    return path;
}

void move_file(const fs::path& from, const fs::path& to, bool overwrite = false) {
    const auto flags = MOVEFILE_WRITE_THROUGH | (overwrite ? MOVEFILE_REPLACE_EXISTING : 0);
    if (!MoveFileExW(from.c_str(), to.c_str(), flags))
        throw std::system_error(GetLastError(), std::system_category(), "MoveFileExW");
}

std::wstring reg_path(HKEY root, const wchar_t* key, const wchar_t* value) {
    DWORD len = 0;
    if (RegGetValueW(root, key, value, RRF_RT_REG_SZ, nullptr, nullptr, &len) != ERROR_SUCCESS) return {};
    std::wstring result(len / sizeof(wchar_t), L'\0');
    if (RegGetValueW(root, key, value, RRF_RT_REG_SZ, nullptr, result.data(), &len) != ERROR_SUCCESS) return {};
    result.resize(result.find(L'\0'));
    return result;
}

std::vector<std::string> vdf_tokens(std::istream& stream) {
    std::vector<std::string> tokens;
    char c;
    while (stream.get(c)) {
        if (c == '/' && stream.peek() == '/') {
            stream.ignore((std::numeric_limits<std::streamsize>::max)(), '\n');
        } else if (c == '"') {
            std::string token;
            while (stream.get(c) && c != '"') {
                if (c == '\\' && (stream.peek() == '\\' || stream.peek() == '"')) stream.get(c);
                token += c;
            }
            tokens.push_back(std::move(token));
        } else if (c == '{' || c == '}') {
            tokens.emplace_back(1, c);
        }
    }
    return tokens;
}

bool regular(const fs::path& file) {
    std::error_code error;
    return fs::is_regular_file(file, error);
}

std::string workshop_id(const fs::path& descriptor) {
    std::ifstream input(descriptor, std::ios::binary);
    std::string line;
    while (std::getline(input, line)) {
        const auto first = line.find_first_not_of(" \t");
        if (first == line.npos || line.compare(first, 14, "remote_file_id") != 0) continue;
        const auto equal = line.find('=', first + 14);
        if (equal == line.npos) continue;
        const auto digits = line.find_first_not_of(" \t\"", equal + 1);
        if (digits == line.npos) continue;
        const auto end = line.find_first_not_of("0123456789", digits);
        const auto id = line.substr(digits, end - digits);
        if (!id.empty() && id.size() <= 20) return id;
    }
    return {};
}

std::string sha256(const fs::path& file) {
    std::ifstream input(file, std::ios::binary);
    if (!input) return {};
    BCRYPT_ALG_HANDLE algorithm{};
    BCRYPT_HASH_HANDLE hash{};
    std::array<unsigned char, 32> digest{};
    std::array<char, 64 * 1024> bytes{};
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) return {};
    auto status = BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0);
    while (status >= 0 && input) {
        input.read(bytes.data(), bytes.size());
        if (input.gcount() > 0) status = BCryptHashData(hash, reinterpret_cast<PUCHAR>(bytes.data()),
                                                      static_cast<ULONG>(input.gcount()), 0);
    }
    if (status >= 0) status = BCryptFinishHash(hash, digest.data(), digest.size(), 0);
    if (hash) BCryptDestroyHash(hash);
    BCryptCloseAlgorithmProvider(algorithm, 0);
    if (status < 0 || input.bad()) return {};
    std::string hex;
    for (const auto byte : digest) {
        hex += "0123456789abcdef"[byte >> 4];
        hex += "0123456789abcdef"[byte & 15];
    }
    return hex;
}

void require_game(const InstallPaths& paths) {
    if (!is_game_directory(paths.game)) throw std::runtime_error("未找到 hoi4.exe，请选择游戏目录");
}

void require_game_closed(const char* action) {
    const auto proc = detect_game_process();
    if (proc.running)
        throw std::runtime_error("检测到 hoi4.exe 正在运行（PID " + std::to_string(proc.pid) +
                                 "），请先彻底退出游戏后再" + action + "房主桥接");
}

[[noreturn]] void bridge_file_error(const std::system_error& error) {
    const auto code = error.code();
    if (code == std::errc::permission_denied || (code.category() == std::system_category() &&
        (code.value() == ERROR_SHARING_VIOLATION || code.value() == ERROR_LOCK_VIOLATION ||
         code.value() == ERROR_ACCESS_DENIED)))
        throw std::runtime_error("游戏目录下的 version.dll 正在被占用或无权限写入，请先彻底关闭游戏与启动器后再试");
    throw;
}
}

GameProcessInfo detect_game_process() {
    const auto snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) throw std::runtime_error("无法读取游戏进程列表，请重试");
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    GameProcessInfo result;
    for (BOOL more = Process32FirstW(snapshot, &pe); more; more = Process32NextW(snapshot, &pe)) {
        if (_wcsicmp(pe.szExeFile, L"hoi4.exe") == 0) {
            result = {true, pe.th32ProcessID};
            break;
        }
    }
    const auto error = GetLastError();
    CloseHandle(snapshot);
    if (!result.running && error != ERROR_NO_MORE_FILES)
        throw std::runtime_error("无法读取游戏进程列表，请重试");
    return result;
}

std::filesystem::path detect_game() {
    std::vector<fs::path> roots;
    for (const auto& value : {
             reg_path(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath"),
             reg_path(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Valve\\Steam", L"InstallPath"),
             reg_path(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Valve\\Steam", L"InstallPath")})
        if (!value.empty()) roots.emplace_back(value);
    roots.emplace_back(L"C:/Program Files (x86)/Steam");
    roots.emplace_back(L"D:/SteamLibrary");
    std::vector<fs::path> libraries = roots;
    for (const auto& root : roots) {
        std::ifstream file(root / "steamapps" / "libraryfolders.vdf", std::ios::binary);
        const auto tokens = vdf_tokens(file);
        for (std::size_t i = 0; i + 1 < tokens.size(); ++i) {
            if (tokens[i] == "path" ||
                (tokens[i].find_first_not_of("0123456789") == std::string::npos &&
                 tokens[i + 1].size() > 2 && tokens[i + 1][1] == ':'))
                libraries.push_back(fs::u8path(tokens[++i]));
        }
    }
    for (const auto& root : libraries) {
        const auto game = root / "steamapps" / "common" / "Hearts of Iron IV";
        if (is_game_directory(game)) return game.lexically_normal();
    }
    return {};
}

std::filesystem::path detect_mod_directory() {
    PWSTR path = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_Documents, KF_FLAG_DEFAULT, nullptr, &path))) return {};
    const fs::path result = fs::path(path) / "Paradox Interactive" / "Hearts of Iron IV" / "mod";
    CoTaskMemFree(path);
    return result;
}

bool is_game_directory(const fs::path& path) {
    return !path.empty() && regular(path / "hoi4.exe");
}

bool bridge_installed(const InstallPaths& paths) {
    if (!is_game_directory(paths.game) || !regular(paths.game / bridge_name)) return false;
    const auto hash = sha256(paths.game / bridge_name);
    if (hash.empty()) return false;
    std::string recorded;
    std::ifstream file(paths.game / receipt_name);
    std::getline(file, recorded);
    return hash == recorded || hash == sha256(paths.package / bridge_name);
}

bool mod_installed(const InstallPaths& paths) {
    return !paths.mods.empty() && regular(paths.mods / mod_name / "descriptor.mod") &&
           regular(paths.mods / "hoi4_event_prank.mod");
}

void write_file_atomically(const fs::path& path, const std::string& contents) {
    const auto staged = temp_near(path);
    try {
        std::ofstream file(staged, std::ios::binary);
        file.write(contents.data(), static_cast<std::streamsize>(contents.size()));
        file.close();
        if (!file) throw std::runtime_error("无法写入文件");
        move_file(staged, path, true);
    } catch (...) {
        std::error_code ignored;
        fs::remove(staged, ignored);
        throw;
    }
}

void install_bridge(const InstallPaths& paths) try {
    require_game(paths);
    const auto source = paths.package / bridge_name;
    const auto destination = paths.game / bridge_name;
    const auto backup = paths.game / backup_name;
    const auto source_hash = sha256(source);
    if (source_hash.empty()) throw std::runtime_error("安装包中缺少可读的 version.dll");
    const auto receipt = paths.game / receipt_name;
    if (regular(destination) && sha256(destination) == source_hash) {
        try {
            std::ifstream file(receipt, std::ios::binary);
            std::array<char, 66> bytes{};
            file.read(bytes.data(), bytes.size());
            const std::string recorded(bytes.data(), file.gcount());
            file.close();
            if (recorded != source_hash + "\n") write_file_atomically(receipt, source_hash + "\n");
        } catch (const std::exception&) {
            // The verified DLL is usable even when its receipt is read-only.
        }
        return;
    }
    require_game_closed("安装");
    const auto staged = temp_near(destination);
    bool saved = false;
    try {
        fs::copy_file(source, staged);
        if (fs::exists(destination) && !bridge_installed(paths)) {
            if (fs::exists(backup)) throw std::runtime_error("发现其他桥接 DLL 和旧备份，未覆盖任何文件");
            move_file(destination, backup);
            saved = true;
        }
        move_file(staged, destination, true);
        write_file_atomically(receipt, source_hash + "\n");
    } catch (...) {
        std::error_code ignored;
        fs::remove(staged, ignored);
        if (saved && !fs::exists(destination, ignored))
            fs::rename(backup, destination, ignored);
        throw;
    }
} catch (const std::system_error& error) {
    bridge_file_error(error);
}

void uninstall_bridge(const InstallPaths& paths) try {
    require_game(paths);
    const auto destination = paths.game / bridge_name;
    const auto backup = paths.game / backup_name;
    const bool has_destination = fs::exists(destination);
    if (has_destination) require_game_closed("卸载");
    if (has_destination && !bridge_installed(paths))
        throw std::runtime_error("当前 version.dll 不属于此控制台，未删除");
    if (fs::exists(backup)) move_file(backup, destination, has_destination);
    else if (has_destination && !DeleteFileW(destination.c_str()))
        throw std::system_error(GetLastError(), std::system_category(), "DeleteFileW");
    fs::remove(paths.game / receipt_name);
} catch (const std::system_error& error) {
    bridge_file_error(error);
}

void install_mod(const InstallPaths& paths) {
    const auto source = paths.package / "mod" / mod_name;
    if (paths.mods.empty()) throw std::runtime_error("找不到 Windows 文档目录");
    if (!regular(source / "descriptor.mod")) throw std::runtime_error("安装包中缺少创意工坊 Mod");
    fs::create_directories(paths.mods);
    const auto destination = paths.mods / mod_name;
    const auto launcher = paths.mods / "hoi4_event_prank.mod";
    const auto staged = temp_near(destination);
    const auto backup = temp_near(paths.mods / "hoi4_event_prank.previous");
    std::ifstream descriptor(source / "descriptor.mod", std::ios::binary);
    std::string metadata((std::istreambuf_iterator<char>(descriptor)), {});
    if (metadata.empty() || descriptor.bad()) throw std::runtime_error("无法读取 Mod 描述文件");
    bool saved = false;
    bool deployed = false;
    try {
        if (fs::exists(destination)) {
            if (!regular(destination / ".event-prank-installed"))
                throw std::runtime_error("同名 Mod 已存在，请先手动备份或移走旧目录");
            auto publication = workshop_id(destination / "descriptor.mod");
            if (publication.empty()) publication = workshop_id(launcher);
            if (!publication.empty()) metadata += "\nremote_file_id=\"" + publication + "\"\n";
            fs::copy(destination, staged, fs::copy_options::recursive | fs::copy_options::skip_symlinks);
            move_file(destination, backup);
            saved = true;
        } else if (fs::exists(launcher)) {
            throw std::runtime_error("发现同名 .mod 文件，请先手动备份或移走它");
        }
        fs::copy(source, staged, fs::copy_options::recursive | fs::copy_options::skip_symlinks |
                                fs::copy_options::overwrite_existing);
        write_file_atomically(staged / "descriptor.mod", metadata);
        write_file_atomically(staged / ".event-prank-installed", "HOI4EventPrank\n");
        move_file(staged, destination);
        deployed = true;
        write_file_atomically(launcher, metadata + "\npath=\"mod/hoi4_event_prank\"\n");
    } catch (...) {
        std::error_code ignored;
        if (deployed) fs::remove_all(destination, ignored);
        if (saved) fs::rename(backup, destination, ignored);
        fs::remove_all(staged, ignored);
        throw;
    }
    // Keep the previous tree: Workshop publishers may have edited bundled files.
}
}
