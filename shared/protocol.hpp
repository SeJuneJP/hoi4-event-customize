#pragma once

#include "charset_table.hpp"

namespace ep {

enum class SlotMode { HijackNext, NativeCountry, NativeNews };
enum class EditStyle { Replace, Patch, Hybrid };
enum class TargetScope { All, Friends, Host };
enum class EventWindowType { Country, News };

struct PatchRule {
    std::string find;
    std::string replace;
};

struct EventSlot {
    bool enabled = false;
    bool consume_on_trigger = true;
    SlotMode mode = SlotMode::HijackNext;
    EditStyle edit_style = EditStyle::Replace;
    TargetScope target_scope = TargetScope::All;
    EventWindowType window_type = EventWindowType::Country;
    std::string match_event_id;
    std::string title;
    std::string desc;
    std::array<std::string, 4> options;
    std::vector<PatchRule> patch_rules;
};

struct CapturedEvent {
    std::uint64_t seq = 0;
    std::string event_id;
    EventWindowType window_type = EventWindowType::Country;
    std::string title;
    std::string desc;
    std::vector<std::string> options;
};

enum class SyncOpcode {
    None, Digit, BeginTx, FieldTitle, FieldDesc, FieldB1, FieldB2, FieldB3, FieldB4, Commit,
    OverlayCountryOn, OverlayNewsOn, OverlayOff, FireCountryEvent, FireNewsEvent,
    TargetAll, TargetFriends, TargetHost, ClearAll,
};

struct SyncAction {
    SyncOpcode opcode = SyncOpcode::None;
    CharsetToken digit = 0;
};

inline std::string_view sync_action_button_name(const SyncAction& action) {
    switch (action.opcode) {
    case SyncOpcode::None: return {};
    case SyncOpcode::Digit: {
        static constexpr auto names = [] {
            std::array<std::array<char, 7>, EP_RADIX> result{};
            for (std::size_t i = 0; i < result.size(); ++i)
                result[i] = {{'e', 'p', '_', 'd', char('0' + i / 10), char('0' + i % 10)}};
            return result;
        }();
        if (action.digit >= names.size()) return {};
        const auto& name = names[action.digit];
        return {name.data(), name.size() - 1};
    }
    case SyncOpcode::BeginTx: return "ep_cmd_begin_tx";
    case SyncOpcode::FieldTitle: return "ep_cmd_field_title";
    case SyncOpcode::FieldDesc: return "ep_cmd_field_desc";
    case SyncOpcode::FieldB1: return "ep_cmd_field_b1";
    case SyncOpcode::FieldB2: return "ep_cmd_field_b2";
    case SyncOpcode::FieldB3: return "ep_cmd_field_b3";
    case SyncOpcode::FieldB4: return "ep_cmd_field_b4";
    case SyncOpcode::Commit: return "ep_cmd_commit";
    case SyncOpcode::OverlayCountryOn: return "ep_cmd_overlay_country_on";
    case SyncOpcode::OverlayNewsOn: return "ep_cmd_overlay_news_on";
    case SyncOpcode::OverlayOff: return "ep_cmd_overlay_off";
    case SyncOpcode::FireCountryEvent: return "ep_cmd_fire_country_event";
    case SyncOpcode::FireNewsEvent: return "ep_cmd_fire_news_event";
    case SyncOpcode::TargetAll: return "ep_cmd_target_all";
    case SyncOpcode::TargetFriends: return "ep_cmd_target_friends";
    case SyncOpcode::TargetHost: return "ep_cmd_target_host";
    case SyncOpcode::ClearAll: return "ep_cmd_clear_all";
    }
    return {};
}

// The caller resolves patch rules against captured event text before syncing.
// SyncOpcode::None preloads the slot without changing overlay mode or firing an event.
inline std::vector<SyncAction> build_slot_sync_actions(
    const EventSlot& slot, SyncOpcode after_commit, std::size_t* unmapped = nullptr) {
    std::vector<SyncAction> actions{{SyncOpcode::BeginTx}};
    std::size_t replacements = 0;
    const auto append = [&](SyncOpcode field, std::string_view text, std::size_t max_tokens) {
        if (text.empty()) return;
        std::size_t field_replacements = 0;
        const auto tokens = encode_utf8_to_tokens(text, &field_replacements, max_tokens);
        replacements += field_replacements;
        actions.push_back({field});
        for (const auto token : tokens) {
            actions.push_back({SyncOpcode::Digit, static_cast<CharsetToken>(token / EP_RADIX)});
            actions.push_back({SyncOpcode::Digit, static_cast<CharsetToken>(token % EP_RADIX)});
        }
    };
    append(SyncOpcode::FieldTitle, slot.title, EP_MAX_TITLE);
    append(SyncOpcode::FieldDesc, slot.desc, EP_MAX_DESC);
    constexpr std::array option_fields{SyncOpcode::FieldB1, SyncOpcode::FieldB2,
        SyncOpcode::FieldB3, SyncOpcode::FieldB4};
    for (std::size_t i = 0; i < option_fields.size(); ++i)
        append(option_fields[i], slot.options[i], EP_MAX_BTN);

    actions.push_back({SyncOpcode::Commit});
    switch (slot.target_scope) {
    case TargetScope::All: actions.push_back({SyncOpcode::TargetAll}); break;
    case TargetScope::Friends: actions.push_back({SyncOpcode::TargetFriends}); break;
    case TargetScope::Host: actions.push_back({SyncOpcode::TargetHost}); break;
    }
    if (after_commit != SyncOpcode::None) actions.push_back({after_commit});
    if (unmapped) *unmapped = replacements;
    return actions;
}

inline std::vector<SyncAction> build_slot_sync_actions(
    const EventSlot& slot, std::size_t* unmapped = nullptr) {
    switch (slot.mode) {
    case SlotMode::NativeCountry:
        return build_slot_sync_actions(slot, SyncOpcode::FireCountryEvent, unmapped);
    case SlotMode::NativeNews:
        return build_slot_sync_actions(slot, SyncOpcode::FireNewsEvent, unmapped);
    case SlotMode::HijackNext:
        return build_slot_sync_actions(slot, slot.window_type == EventWindowType::News
            ? SyncOpcode::OverlayNewsOn : SyncOpcode::OverlayCountryOn, unmapped);
    }
    return build_slot_sync_actions(slot, SyncOpcode::None, unmapped);
}

} // namespace ep
