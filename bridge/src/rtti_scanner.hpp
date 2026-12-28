#pragma once

#include <array>
#include <cstdint>
#include <optional>

namespace ep::bridge {

struct GameImage {
    enum Symbol {
        Allocate, Release, GameApp, PlayerApp, PlayerState,
        PostCommand, ButtonVtable, SelectOption, Setup, Destroy, SetText, Pump,
        TitleReturn, DescReturn, OptionReturn, ResolveDefinition,
        ScriptedEffectVtable, ScriptedEffectCtor, GetScriptedWindowDatabase, ScriptedWindowDatabase,
        FindScriptedWindowTemplate, FindScriptedEffect, ScopeCtor, ScopeSetCountry, ScopeDtor,
        DelayedEventVtable, DelayedEventCtor, DelayedEventDtor,
        SetNationalFocusCommandVtable, SetCurrentFocus, AssignCurrentFocus, Count
    };

    std::array<std::uintptr_t, Count> locations{};
    bool exact_build = false;
    std::uintptr_t operator[](Symbol name) const { return locations[name]; }
};

// Accepts only loader-mapped PE images, including read-only SEC_IMAGE_NO_EXECUTE test views.
std::optional<GameImage> scan_game(const void* module, bool force_dynamic = false);

} // namespace ep::bridge
