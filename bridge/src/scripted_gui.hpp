#pragma once

#include "game_abi.hpp"
#include "rtti_scanner.hpp"
#include "shared/protocol.hpp"

#include <string>
#include <unordered_map>

namespace ep::bridge {

inline constexpr std::string_view receiver_gui = "ep_sync_receiver_gui";

class ScriptedGuiTable {
    using G = GameImage;
    using GetDatabase = void* (*)();
    using Lookup = void* (*)(void*, const GameString*);
    std::unordered_map<std::string_view, std::string> effects_;
    void* database_ = nullptr;
    std::size_t found_ = 0;
    std::uint64_t retry_ = 0;

public:
    ScriptedGuiTable() {
        for (CharsetToken i = 0; i < EP_RADIX; ++i)
            effects_.try_emplace(sync_action_button_name({SyncOpcode::Digit, i}));
        for (auto i = int(SyncOpcode::BeginTx); i <= int(SyncOpcode::ClearAll); ++i)
            effects_.try_emplace(sync_action_button_name({static_cast<SyncOpcode>(i)}));
    }

    std::size_t found() const { return found_; }
    bool ready() const { return found_ == effects_.size() + 1; }
    std::string_view effect(const SyncAction& action) const {
        return effects_.at(sync_action_button_name(action));
    }

    void update(const GameImage& game, std::uint64_t now) {
        // The getter itself can assert when the backing global is null during load.
        auto* current = *reinterpret_cast<void* const*>(game[G::ScriptedWindowDatabase]);
        if (database_ != current) {
            database_ = current;
            found_ = retry_ = 0;
        }
        if (!current || ready() || now < retry_) return;
        retry_ = now + 1000;
        found_ = 0;
        auto* db = reinterpret_cast<GetDatabase>(game[G::GetScriptedWindowDatabase])();
        if (!db) return;
        const auto gui = GameString::borrow(receiver_gui);
        auto* tpl = reinterpret_cast<Lookup>(game[G::FindScriptedWindowTemplate])(db, &gui);
        if (!tpl) return;
        found_ = 1;
        const auto lookup = reinterpret_cast<Lookup>(game[G::FindScriptedEffect]);
        for (auto& [button, key] : effects_) {
            key.assign(button).append("_click");
            const auto click = GameString::borrow(key);
            if (!lookup(tpl, &click)) {
                key.assign(button);
                const auto bare = GameString::borrow(key);
                if (!lookup(tpl, &bare)) continue;
            }
            ++found_;
        }
    }
};

inline bool post_scripted_effect(const GameImage& game, void* session, std::int32_t country,
                                 std::string_view effect) {
    using G = GameImage;
    using Allocate = void* (*)(std::size_t);
    using ScopeMethod = void (*)(void*);
    using SetCountry = void (*)(void*, const std::int32_t*, std::uint8_t);
    using Construct = void* (*)(void*, const GameString*, const GameString*, void*, const void*);
    using Post = bool (*)(void*, void*, std::uint8_t);

    alignas(16) std::byte scope[0xb0]{};
    reinterpret_cast<ScopeMethod>(game[G::ScopeCtor])(scope);
    struct ScopeGuard {
        ScopeMethod destroy;
        void* scope;
        ~ScopeGuard() { destroy(scope); }
    } guard{reinterpret_cast<ScopeMethod>(game[G::ScopeDtor]), scope};
    reinterpret_cast<SetCountry>(game[G::ScopeSetCountry])(scope, &country, 1);
    void* storage = reinterpret_cast<Allocate>(game[G::Allocate])(0x98);
    if (!storage) return false;
    const auto gui = GameString::borrow(receiver_gui);
    const auto key = GameString::borrow(effect);
    const EmptyTempVars vars{};
    auto* cmd = reinterpret_cast<Construct>(game[G::ScriptedEffectCtor])(storage, &gui, &key, scope, &vars);
    // PostCommand owns the command even on rejection; AL reports acceptance.
    return cmd && reinterpret_cast<Post>(game[G::PostCommand])(session, cmd, 0);
}

} // namespace ep::bridge
