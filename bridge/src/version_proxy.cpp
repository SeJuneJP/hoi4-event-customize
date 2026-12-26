#include "bridge_state.hpp"
#include "ipc_server.hpp"

#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <cwchar>
#include <iterator>

namespace {

constexpr const char* version_names[] = {
    "GetFileVersionInfoA", "GetFileVersionInfoByHandle", "GetFileVersionInfoExA", "GetFileVersionInfoExW",
    "GetFileVersionInfoSizeA", "GetFileVersionInfoSizeExA", "GetFileVersionInfoSizeExW", "GetFileVersionInfoSizeW",
    "GetFileVersionInfoW", "VerFindFileA", "VerFindFileW", "VerInstallFileA", "VerInstallFileW",
    "VerLanguageNameA", "VerLanguageNameW", "VerQueryValueA", "VerQueryValueW",
};
INIT_ONCE version_once = INIT_ONCE_STATIC_INIT;
SRWLOCK log_lock = SRWLOCK_INIT;

} // namespace

extern "C" {
PVOID volatile ep_version_targets[std::size(version_names)]{};
}

namespace {

BOOL CALLBACK load_version(PINIT_ONCE, PVOID, PVOID*) {
    wchar_t path[MAX_PATH + 32];
    const auto len = GetSystemDirectoryW(path, MAX_PATH);
    if (!len || len >= MAX_PATH) return FALSE;
    std::wcscpy(path + len, L"\\version.dll");
    const auto dll = LoadLibraryExW(path, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!dll) return FALSE;
    for (std::size_t i = 0; i < std::size(version_names); ++i)
        InterlockedExchangePointer(&ep_version_targets[i], reinterpret_cast<PVOID>(GetProcAddress(dll, version_names[i])));
    return TRUE;
}

bool is_hoi4() {
    wchar_t path[32768];
    const auto len = GetModuleFileNameW(nullptr, path, std::size(path));
    if (!len || len >= std::size(path)) return false;
    const auto slash = std::wcsrchr(path, L'\\');
    return slash && CompareStringOrdinal(slash + 1, -1, L"hoi4.exe", -1, TRUE) == CSTR_EQUAL;
}

DWORD WINAPI initialize(void* self) {
    // The process owns the hooks and listener until exit.
    HMODULE pinned = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                            reinterpret_cast<LPCWSTR>(self), &pinned)) return 1;
    try {
        auto& state = *new ep::bridge::BridgeState;
        ep::bridge::log("Host bridge initializing");
        if (!ep::bridge::install_hooks(state))
            ep::bridge::log("Game hooks unavailable; proxy forwarding remains active");
        ep::bridge::run_ipc(state);
    } catch (...) {
        ep::bridge::log("Bridge initialization failed");
    }
    return 0;
}

} // namespace

extern "C" PVOID ep_resolve_version_export(unsigned index) noexcept {
    const auto previous_error = GetLastError();
    if (index >= std::size(version_names) || !InitOnceExecuteOnce(&version_once, load_version, nullptr, nullptr)) {
        SetLastError(ERROR_MOD_NOT_FOUND);
        return nullptr;
    }
    const auto target = InterlockedCompareExchangePointer(&ep_version_targets[index], nullptr, nullptr);
    SetLastError(target ? previous_error : ERROR_PROC_NOT_FOUND);
    return target;
}

namespace ep::bridge {

void log(const char* format, ...) noexcept {
    wchar_t path[32768];
    const auto len = GetModuleFileNameW(nullptr, path, std::size(path));
    if (!len || len >= std::size(path)) return;
    auto* slash = std::wcsrchr(path, L'\\');
    constexpr auto name = L"hoi4_event_prank.log";
    if (!slash || slash + std::wcslen(name) + 1 >= path + std::size(path)) return;
    std::wcscpy(slash + 1, name);

    char message[1024];
    std::va_list args;
    va_start(args, format);
    std::vsnprintf(message, sizeof(message), format, args);
    va_end(args);
    SYSTEMTIME time;
    GetLocalTime(&time);
    AcquireSRWLockExclusive(&log_lock);
    if (auto* file = _wfopen(path, L"ab")) {
        std::fprintf(file, "%04u-%02u-%02u %02u:%02u:%02u.%03u [%lu] %s\r\n",
            time.wYear, time.wMonth, time.wDay, time.wHour, time.wMinute, time.wSecond,
            time.wMilliseconds, GetCurrentThreadId(), message);
        std::fclose(file);
    }
    ReleaseSRWLockExclusive(&log_lock);
}

} // namespace ep::bridge

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH && is_hoi4()) {
        DisableThreadLibraryCalls(self);
        if (const auto thread = CreateThread(nullptr, 0, initialize, self, 0, nullptr)) CloseHandle(thread);
    }
    return TRUE;
}
