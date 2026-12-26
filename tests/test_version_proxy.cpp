#include <windows.h>

#include <array>
#include <cstdio>
#include <vector>

int wmain(int argc, wchar_t** argv) {
    if (argc != 2) return 1;
    const auto proxy = LoadLibraryW(argv[1]);
    if (!proxy) {
        std::fprintf(stderr, "Cannot load proxy: %lu\n", GetLastError());
        return 1;
    }
    constexpr std::array names{
        "GetFileVersionInfoA", "GetFileVersionInfoByHandle", "GetFileVersionInfoExA", "GetFileVersionInfoExW",
        "GetFileVersionInfoSizeA", "GetFileVersionInfoSizeExA", "GetFileVersionInfoSizeExW", "GetFileVersionInfoSizeW",
        "GetFileVersionInfoW", "VerFindFileA", "VerFindFileW", "VerInstallFileA", "VerInstallFileW",
        "VerLanguageNameA", "VerLanguageNameW", "VerQueryValueA", "VerQueryValueW",
    };
    for (WORD i = 0; i < names.size(); ++i) {
        const auto by_name = GetProcAddress(proxy, names[i]);
        if (!by_name || by_name != GetProcAddress(proxy, MAKEINTRESOURCEA(i + 1))) {
            std::fprintf(stderr, "Invalid export name or ordinal: %s\n", names[i]);
            return 1;
        }
    }
    const auto get_size = reinterpret_cast<decltype(&GetFileVersionInfoSizeW)>(GetProcAddress(proxy, names[7]));
    const auto get_info = reinterpret_cast<decltype(&GetFileVersionInfoExW)>(GetProcAddress(proxy, names[3]));
    const auto query = reinterpret_cast<decltype(&VerQueryValueW)>(GetProcAddress(proxy, names[16]));
    const auto size = get_size(L"kernel32.dll", nullptr);
    std::vector<char> buffer(size);
    void* root = nullptr;
    UINT root_size = 0;
    if (!size || !get_info(FILE_VER_GET_LOCALISED, L"kernel32.dll", 0, size, buffer.data()) ||
        !query(buffer.data(), L"\\", &root, &root_size) || root_size < sizeof(VS_FIXEDFILEINFO) ||
        static_cast<const VS_FIXEDFILEINFO*>(root)->dwSignature != 0xfeef04bd) {
        std::fputs("Proxy did not return valid Windows version information\n", stderr);
        return 1;
    }
    FreeLibrary(proxy);
    return 0;
}
