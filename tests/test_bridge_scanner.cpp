#include "rtti_scanner.hpp"
#include "scripted_gui.hpp"
#include "upcoming_game.hpp"

#include <windows.h>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>

namespace ep::bridge {
void log(const char* fmt, ...) noexcept {
    std::va_list args;
    va_start(args, fmt);
    std::vfprintf(stderr, fmt, args);
    std::fputc('\n', stderr);
    va_end(args);
}
}

namespace {
using namespace ep;
using namespace ep::bridge;

void check(bool ok, const char* message) {
    if (ok) return;
    std::fprintf(stderr, "%s\n", message);
    std::exit(7);
}

void test_upcoming_game() {
    check(fire_hour(60759360, 1680) == 60761040, "delays are relative to the game clock");
    check(fire_date(60761040) == "1936.03.12" && fire_date(60760776) == "1936.03.01",
          "game dates use 365-day years, even in 1936");
    check(fire_date(60759359) == "1935.12.31", "wrong game hour epoch or year boundary");
    check(fire_date(0).empty() && !fire_hour(0, 100) && !fire_hour(60759360, INT32_MAX),
          "invalid or overflowed game dates must stay unavailable");
    alignas(8) unsigned char storage[0x470]{};
    GameString tags[3]{GameString{}, GameString::borrow("GER"), GameString::borrow("X01")};
    const auto* table = tags;
    std::memcpy(storage + 0x358, &table, sizeof(table));
    const std::int32_t count = 3;
    std::memcpy(storage + 0x364, &count, sizeof(count));
    check(country_tag(storage, 1) == "GER" && country_tag(storage, 2) == "X01", "country tag lookup failed");
    check(country_tag(storage, 3).empty() && country_tag(nullptr, 1).empty() && country_tag(storage, -1).empty(),
          "unexpected lookup outside country tag table");
    const auto id = GameString::borrow("GER_a_long_focus_id");
    std::memcpy(storage + 0x18, &id, sizeof(id));
    check(game_id(storage, 0x18) == "GER_a_long_focus_id" && game_id(nullptr, 0x18).empty(),
          "long focus IDs need an owned copy and empty focus needs clearing");
    auto invalid = id;
    invalid.ptr = reinterpret_cast<char*>(1);
    std::memcpy(storage + 0x18, &invalid, sizeof(invalid));
    check(game_id(storage, 0x18).empty(), "unreadable string storage must not crash the game");
}

void test_dispatch() {
    const std::string_view short_text = "123456789012345", long_text = "1234567890123456";
    const auto small = GameString::borrow(short_text);
    const auto large = GameString::borrow(long_text);
    check(small.view() == short_text && small.capacity == 15 && !small.buffer[15], "Bad inline GameString");
    check(large.view() == long_text && large.capacity == 16 && large.ptr == long_text.data(), "Bad borrowed string");

    using G = GameImage;
    G game;
    static int db, tpl, session;
    static void* database = nullptr;
    static bool loaded = false, complete = false;
    game.locations[G::ScriptedWindowDatabase] = reinterpret_cast<std::uintptr_t>(&database);
    game.locations[G::GetScriptedWindowDatabase] = reinterpret_cast<std::uintptr_t>(+[]() -> void* {
        check(database != nullptr, "Getter called before database initialization");
        return database;
    });
    game.locations[G::FindScriptedWindowTemplate] = reinterpret_cast<std::uintptr_t>(
        +[](void* owner, const GameString* name) -> void* {
            check(owner == &db && name->view() == "ep_sync_receiver_gui", "Wrong template lookup");
            return loaded ? &tpl : nullptr;
        });
    game.locations[G::FindScriptedEffect] = reinterpret_cast<std::uintptr_t>(
        +[](void* owner, const GameString* name) -> void* {
            check(owner == &tpl, "Wrong effect lookup");
            const auto key = name->view();
            if (key == "ep_d67_click" || (!complete && (key == "ep_d00_click" || key == "ep_d00"))) return nullptr;
            return owner;
        });
    ScriptedGuiTable gui;
    gui.update(game, 0);
    check(!gui.ready() && !gui.found(), "Missing database is not ready");
    database = &db;
    gui.update(game, 1000);
    check(!gui.ready() && !gui.found(), "Missing template is not ready");
    loaded = true;
    gui.update(game, 2000);
    check(!gui.ready() && gui.found() == 85, "One missing effect must block dispatch");
    complete = true;
    gui.update(game, 3000);
    check(gui.ready() && gui.found() == 86, "Failed to recover after load");
    check(gui.effect({SyncOpcode::Digit, 67}) == "ep_d67", "Bare-key fallback failed");
    check(gui.effect({SyncOpcode::Digit, 0}) == "ep_d00_click", "Click key should win");

    alignas(16) static unsigned char storage[0x98];
    static void* scope = nullptr;
    static unsigned posts = 0;
    game.locations[G::Allocate] = reinterpret_cast<std::uintptr_t>(+[](std::size_t size) -> void* {
        check(size == sizeof(storage), "Wrong command size");
        return storage;
    });
    game.locations[G::ScopeCtor] = reinterpret_cast<std::uintptr_t>(+[](void* s) {
        check(!scope && s, "Scope reused before destruction");
        scope = s;
    });
    game.locations[G::ScopeSetCountry] = reinterpret_cast<std::uintptr_t>(+[](void* s, const std::int32_t* tag, std::uint8_t flag) {
        check(scope == s && *tag == 42 && flag == 1, "Country scope was not set correctly");
    });
    game.locations[G::ScopeDtor] = reinterpret_cast<std::uintptr_t>(+[](void* s) {
        check(scope == s, "Wrong scope destroyed");
        scope = nullptr;
    });
    game.locations[G::ScriptedEffectCtor] = reinterpret_cast<std::uintptr_t>(
        +[](void* mem, const GameString* window, const GameString* key, void* s, const void* vars) -> void* {
            const unsigned char empty[24]{};
            check(mem == storage && scope && scope == s && !std::memcmp(vars, empty, sizeof(empty)), "Bad scope or temp vars");
            check(window->view() == "ep_sync_receiver_gui" && key->view() == "ep_cmd_fire_country_event_click",
                  "Wrong scripted window or effect name");
            return mem;
        });
    game.locations[G::PostCommand] = reinterpret_cast<std::uintptr_t>(+[](void* owner, void* cmd, std::uint8_t flag) {
        check(owner == &session && cmd == storage && !flag, "Wrong PostCommand arguments");
        return ++posts == 1;
    });
    const auto key = gui.effect({SyncOpcode::FireCountryEvent});
    check(post_scripted_effect(game, &session, 42, key) && !scope, "Accepted post failed or leaked scope");
    check(!post_scripted_effect(game, &session, 42, key) && !scope && posts == 2, "Rejected post retried or leaked scope");
    database = nullptr;
    gui.update(game, 4000);
    check(!gui.ready() && !gui.found(), "Stale effects after database unload");
}
}

int wmain(int argc, wchar_t** argv) {
    using namespace ep::bridge;
    test_upcoming_game();
    test_dispatch();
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
    const auto base = reinterpret_cast<std::uintptr_t>(view);
    UnmapViewOfFile(view);
    if (!exact || !fallback || !exact->exact_build || fallback->exact_build ||
        exact->locations != fallback->locations) return 5;
    // Both modes must resolve the scripted GUI dispatch path, not just agree.
    using G = GameImage;
    const struct { G::Symbol symbol; unsigned rva; } expected[] = {
        {G::ScriptedEffectVtable, 0x2a1fe30}, {G::ScriptedEffectCtor, 0x11d4c80},
        {G::GetScriptedWindowDatabase, 0xb07de0}, {G::ScriptedWindowDatabase, 0x33ede28},
        {G::FindScriptedWindowTemplate, 0xb0ea80}, {G::FindScriptedEffect, 0xb0e960},
        {G::ScopeCtor, 0x57d580}, {G::ScopeSetCountry, 0x583010}, {G::ScopeDtor, 0x57dc90},
        {G::Allocate, 0x25aa6fc}, {G::PostCommand, 0x22ce230},
        {G::DelayedEventVtable, 0x2870398}, {G::DelayedEventCtor, 0x1212e40}, {G::DelayedEventDtor, 0x7180b0},
        {G::SetNationalFocusCommandVtable, 0x2a1f3b8}, {G::SetCurrentFocus, 0x75adb0},
        {G::AssignCurrentFocus, 0x2f42f0},
    };
    for (const auto& [symbol, rva] : expected) {
        if ((*exact)[symbol] != base + rva) {
            std::fprintf(stderr, "Missing bridge RVA %#x\n", rva);
            return 6;
        }
    }
    return 0;
}
