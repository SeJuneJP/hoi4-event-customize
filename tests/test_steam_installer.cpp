#include "steam_installer.hpp"

#include <windows.h>

#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>

namespace fs = std::filesystem;
using namespace prank;

namespace {
std::string read(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) throw std::runtime_error("missing fixture file");
    return {(std::istreambuf_iterator<char>(file)), {}};
}

void check(bool valid, const char* message) {
    if (!valid) throw std::runtime_error(message);
}

struct Workspace {
    fs::path root;
    Workspace() {
        root = fs::temp_directory_path() / ("prank-install-" + std::to_string(GetCurrentProcessId()));
        if (!fs::create_directory(root)) throw std::runtime_error("temporary directory exists");
    }
    ~Workspace() {
        std::error_code ignored;
        fs::remove_all(root, ignored);
    }
};
}

int main() try {
    const auto proc = detect_game_process();
    check(proc.running == (proc.pid != 0), "running process must have a PID");
    Workspace temp;
    InstallPaths paths{temp.root / "package", temp.root / "game", temp.root / "mods"};
    fs::create_directories(paths.package / "mod" / "hoi4_event_prank");
    fs::create_directories(paths.game);
    write_file_atomically(paths.game / "hoi4.exe", "game fixture");
    write_file_atomically(paths.game / "version.dll", "another vendor");
    write_file_atomically(paths.package / "version.dll", "bridge fixture");
    install_bridge(paths);
    check(bridge_installed(paths), "installed copy should be recognized");
    check(read(paths.game / "version.dll") == "bridge fixture", "installed copy should match");
    const auto receipt = paths.game / "version.dll.event-prank.sha256";
    const auto original_receipt = read(receipt);
    fs::remove(receipt);
    {
        // Allow hashing, but deny replacement, just like a loaded DLL.
        const auto locked = CreateFileW((paths.game / "version.dll").c_str(), GENERIC_READ,
                                        FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        check(locked != INVALID_HANDLE_VALUE, "lock installed bridge");
        try {
            install_bridge(paths);
            check(read(receipt) == original_receipt, "matching locked bridge should recover its receipt");
            write_file_atomically(receipt, "stale\n");
            install_bridge(paths);
            check(read(receipt) == original_receipt, "stale receipt should be corrected");
            bool locked_error = false;
            try { uninstall_bridge(paths); }
            catch (const std::runtime_error& e) {
                locked_error = std::string(e.what()).find("version.dll") != std::string::npos;
            }
            check(locked_error, "locked uninstall should identify the DLL");
        } catch (...) {
            CloseHandle(locked);
            throw;
        }
        CloseHandle(locked);
    }
    uninstall_bridge(paths);
    check(read(paths.game / "version.dll") == "another vendor", "foreign DLL should be restored");
    bool refused = false;
    try { uninstall_bridge(paths); } catch (const std::exception&) { refused = true; }
    check(refused && read(paths.game / "version.dll") == "another vendor", "foreign DLL must not be deleted");
    const auto source = paths.package / "mod" / "hoi4_event_prank";
    write_file_atomically(source / "descriptor.mod", "name=\"Fixture\"\n");
    install_mod(paths);
    const auto local = paths.mods / "hoi4_event_prank";
    const auto descriptor = paths.mods / "hoi4_event_prank.mod";
    check(mod_installed(paths), "mod install status");
    check(read(descriptor).find("path=\"mod/hoi4_event_prank\"") != std::string::npos, "launcher path");
    const std::string publication = "remote_file_id=\"1234567890\"\n";
    write_file_atomically(local / "descriptor.mod", read(local / "descriptor.mod") + publication);
    write_file_atomically(descriptor, read(descriptor) + publication);
    write_file_atomically(local / "local-note.txt", "my file");
    install_mod(paths);
    check(read(local / "descriptor.mod").find(publication) != std::string::npos, "preserve Workshop ID");
    check(read(descriptor).find(publication) != std::string::npos, "preserve launcher Workshop ID");
    check(read(local / "local-note.txt") == "my file", "unrelated mod content must survive an update");
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
