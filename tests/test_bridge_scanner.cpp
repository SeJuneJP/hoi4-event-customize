#include "rtti_scanner.hpp"

#include <windows.h>
#include <cstdarg>
#include <cstdio>

namespace ep::bridge {
void log(const char* fmt, ...) noexcept {
    std::va_list args;
    va_start(args, fmt);
    std::vfprintf(stderr, fmt, args);
    std::fputc('\n', stderr);
    va_end(args);
}
}

int wmain(int argc, wchar_t** argv) {
    using namespace ep::bridge;
    if (scan_game(GetModuleHandleW(nullptr))) return 1;
    if (argc == 1) return 0;
    const auto file = CreateFileW(argv[1], GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) return 2;
    const auto image = CreateFileMappingW(file, nullptr, PAGE_READONLY | SEC_IMAGE_NO_EXECUTE, 0, 0, nullptr);
    CloseHandle(file);
    if (!image) return 3;
    const auto view = MapViewOfFile(image, FILE_MAP_READ, 0, 0, 0);
    CloseHandle(image);
    if (!view) return 4;
    const auto exact = scan_game(view);
    const auto fallback = scan_game(view, true);
    UnmapViewOfFile(view);
    if (!exact || !fallback || !exact->exact_build || fallback->exact_build ||
        exact->locations != fallback->locations) return 5;
    return 0;
}
