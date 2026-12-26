#include "http_server.hpp"

#include <windows.h>
#include <shellapi.h>

#include <atomic>
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {
constexpr UINT tray_message = WM_APP + 1;
constexpr UINT open_command = 101, copy_command = 102, exit_command = 103;
std::atomic<bool> exit_headless{false};

fs::path executable_directory() {
    std::wstring path(32768, L'\0');
    const auto count = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (!count || count >= path.size()) throw std::runtime_error("Cannot resolve executable directory");
    path.resize(count);
    return fs::path(path).parent_path();
}

fs::path environment_directory(const wchar_t* key) {
    const auto size = GetEnvironmentVariableW(key, nullptr, 0);
    if (!size) return {};
    std::wstring value(size, L'\0');
    const auto count = GetEnvironmentVariableW(key, value.data(), size);
    value.resize(count);
    return value;
}

fs::path registered_app(HKEY root, const wchar_t* exe) {
    const auto key = std::wstring(L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\") + exe;
    DWORD bytes = 0;
    const auto mask = RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ;
    if (RegGetValueW(root, key.c_str(), nullptr, mask, nullptr, nullptr, &bytes) != ERROR_SUCCESS) return {};
    std::wstring path(bytes / sizeof(wchar_t), L'\0');
    if (RegGetValueW(root, key.c_str(), nullptr, mask, nullptr, path.data(), &bytes) != ERROR_SUCCESS) return {};
    path.resize(path.find(L'\0'));
    return path;
}

bool launch_app(const std::wstring& url) {
    const auto args = L"--app=" + url + L" --window-size=1280,840";
    std::vector<fs::path> paths;
    for (const auto* executable : {L"msedge.exe", L"chrome.exe"}) {
        for (const auto root : {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE})
            paths.push_back(registered_app(root, executable));
        const auto relative = std::wstring(executable) == L"msedge.exe" ?
            fs::path(L"Microsoft/Edge/Application/msedge.exe") : fs::path(L"Google/Chrome/Application/chrome.exe");
        for (const auto* key : {L"ProgramFiles(x86)", L"ProgramFiles", L"LOCALAPPDATA"}) {
            const auto root = environment_directory(key);
            if (!root.empty()) paths.push_back(root / relative);
        }
    }
    for (const auto& path : paths) {
        std::error_code error;
        if (fs::is_regular_file(path, error) &&
            reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", path.c_str(), args.c_str(),
                                                    nullptr, SW_SHOWNORMAL)) > 32)
            return true;
    }
    return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", url.c_str(), nullptr,
                                                  nullptr, SW_SHOWNORMAL)) > 32;
}

void copy_url(HWND owner, const std::string& url) {
    if (url.empty()) {
        MessageBoxW(owner, L"请先在控制台中开启手机遥控。", L"HOI4 事件控制台", MB_OK | MB_ICONINFORMATION);
        return;
    }
    if (!OpenClipboard(owner)) return;
    const std::wstring text(url.begin(), url.end());
    const auto bytes = (text.size() + 1) * sizeof(wchar_t);
    if (auto block = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
        if (auto* memory = GlobalLock(block)) {
            CopyMemory(memory, text.c_str(), bytes);
            GlobalUnlock(block);
            EmptyClipboard();
            if (SetClipboardData(CF_UNICODETEXT, block)) block = nullptr;
        }
        if (block) GlobalFree(block);
    }
    CloseClipboard();
}

struct Tray {
    prank::Controller& controller;
    bool browser;
    HWND window = nullptr;
    NOTIFYICONDATAW icon{};
    UINT taskbar_created = 0;

    void open() const {
        const auto url = L"http://127.0.0.1:" + std::to_wstring(controller.port());
        if (!launch_app(url)) MessageBoxW(window, url.c_str(), L"请在浏览器中打开", MB_OK | MB_ICONINFORMATION);
    }

    void add_icon() {
        Shell_NotifyIconW(NIM_ADD, &icon);
        icon.uVersion = NOTIFYICON_VERSION_4;
        Shell_NotifyIconW(NIM_SETVERSION, &icon);
    }

    static LRESULT CALLBACK dispatch(HWND window, UINT message, WPARAM wp, LPARAM lp) {
        if (message == WM_NCCREATE) {
            const auto* create = reinterpret_cast<CREATESTRUCTW*>(lp);
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
        }
        auto* self = reinterpret_cast<Tray*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (!self) return DefWindowProcW(window, message, wp, lp);
        if (message == self->taskbar_created && message) {
            self->add_icon();
            return 0;
        }
        switch (message) {
        case tray_message:
            if (LOWORD(lp) == NIN_SELECT || LOWORD(lp) == NIN_KEYSELECT || LOWORD(lp) == WM_LBUTTONDBLCLK) self->open();
            if (LOWORD(lp) == WM_CONTEXTMENU || LOWORD(lp) == WM_RBUTTONUP) {
                const auto menu = CreatePopupMenu();
                AppendMenuW(menu, MF_STRING, open_command, L"打开控制面板");
                AppendMenuW(menu, MF_STRING, copy_command, L"复制手机遥控地址");
                AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
                AppendMenuW(menu, MF_STRING, exit_command, L"退出程序");
                POINT point{};
                GetCursorPos(&point);
                SetForegroundWindow(window);
                TrackPopupMenu(menu, TPM_RIGHTBUTTON, point.x, point.y, 0, window, nullptr);
                DestroyMenu(menu);
                PostMessageW(window, WM_NULL, 0, 0);
            }
            return 0;
        case WM_COMMAND:
            if (LOWORD(wp) == open_command) self->open();
            if (LOWORD(wp) == copy_command) copy_url(window, self->controller.lan_url());
            if (LOWORD(wp) == exit_command) DestroyWindow(window);
            return 0;
        case WM_DESTROY:
            Shell_NotifyIconW(NIM_DELETE, &self->icon);
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProcW(window, message, wp, lp);
        }
    }

    int run() {
        const auto instance = GetModuleHandleW(nullptr);
        const wchar_t klass[] = L"HOI4EventPrankTray";
        WNDCLASSW wc{};
        wc.hInstance = instance;
        wc.lpszClassName = klass;
        wc.lpfnWndProc = dispatch;
        if (!RegisterClassW(&wc)) throw std::runtime_error("Cannot register tray window");
        window = CreateWindowExW(WS_EX_TOOLWINDOW, klass, L"HOI4 事件控制台", WS_POPUP,
                                0, 0, 0, 0, nullptr, nullptr, instance, this);
        if (!window) throw std::runtime_error("Cannot create tray window");
        taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");
        icon.cbSize = sizeof(icon);
        icon.hWnd = window;
        icon.uID = 1;
        icon.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
        icon.uCallbackMessage = tray_message;
        icon.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
        lstrcpynW(icon.szTip, L"HOI4 事件控制台", static_cast<int>(sizeof(icon.szTip) / sizeof(wchar_t)));
        add_icon();
        if (browser) open();
        MSG message{};
        while (GetMessageW(&message, nullptr, 0, 0) > 0) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        return 0;
    }
};

BOOL WINAPI on_console_event(DWORD event) {
    if (event != CTRL_C_EVENT && event != CTRL_BREAK_EVENT && event != CTRL_CLOSE_EVENT) return FALSE;
    exit_headless = true;
    return TRUE;
}
}

int wmain(int argc, wchar_t** argv) {
    bool headless = false, browser = true;
    unsigned port = 27405;
    unsigned bridge_port = 27404;
    try {
        const auto package = executable_directory();
        auto data = package;
        for (int i = 1; i < argc; ++i) {
            const std::wstring flag = argv[i];
            if (flag == L"--headless") { headless = true; browser = false; }
            else if (flag == L"--no-browser") browser = false;
            else if (flag == L"--data-dir" && i + 1 < argc) data = fs::absolute(argv[++i]);
            else if ((flag == L"--port" || flag == L"--bridge-port") && i + 1 < argc) {
                const std::wstring value = argv[++i];
                if (value.empty() || value.size() > 5 || value.find_first_not_of(L"0123456789") != value.npos)
                    throw std::runtime_error("Invalid --port");
                const auto parsed = std::stoul(value);
                if (parsed > 65535 || (parsed == 0 && flag == L"--bridge-port")) throw std::runtime_error("Invalid port");
                if (flag == L"--port") port = parsed;
                else bridge_port = parsed;
            } else if (flag == L"--help") {
                std::cout << "HOI4EventPrank [--headless] [--no-browser] [--port 27405] [--bridge-port 27404] [--data-dir folder]\n";
                return 0;
            } else throw std::runtime_error("Unknown or incomplete option");
        }
        prank::Controller controller(package, data, bridge_port);
        port = controller.start(port);
        std::cout << "HOI4EventPrank ready: http://127.0.0.1:" << port << std::endl;
        if (!headless) {
            FreeConsole();
            return Tray{controller, browser}.run();
        }
        SetConsoleCtrlHandler(on_console_event, TRUE);
        while (!exit_headless) Sleep(150);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        if (!headless) {
            const auto count = MultiByteToWideChar(CP_UTF8, 0, error.what(), -1, nullptr, 0);
            std::wstring message(count > 0 ? count : 1, L'\0');
            if (count > 0) MultiByteToWideChar(CP_UTF8, 0, error.what(), -1, message.data(), count);
            MessageBoxW(nullptr, message.c_str(), L"HOI4 事件控制台", MB_OK | MB_ICONERROR);
        }
        return 1;
    }
}
