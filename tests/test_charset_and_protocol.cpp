#include "shared/protocol.hpp"

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

int main() {
    using namespace ep;
    static_assert(EP_RADIX == 68 && EP_CHARSET_SIZE <= EP_RADIX * EP_RADIX);
    static_assert(EP_MAX_TITLE == 36 && EP_MAX_DESC == 160 && EP_MAX_BTN == 24);

    std::size_t unmapped = 0;
    const auto tokens = encode_utf8_to_tokens(u8"A\u4e2d\r\n\u00a7R?\u00a7!\U0001f600", &unmapped);
    assert((tokens == std::vector<CharsetToken>{41, 3755, 1, 2, 39, 7, 39}));
    assert(unmapped == 1);
    assert(decode_tokens_to_utf8(tokens) == u8"A\u4e2d\n\u00a7R?\u00a7!?");
    assert(decode_tokens_to_utf8({0, 65535}) == "?");
    assert((encode_utf8_to_tokens(u8"\u00a7G\u00a7Y\u00a7C\u00a7W", &unmapped, 3) ==
            std::vector<CharsetToken>{3, 4, 5}));
    assert(unmapped == 0);
    assert(encode_utf8_to_tokens("\xF0\x80", &unmapped).size() == 2);
    assert(unmapped == 2);

    // Hash the ordered, NUL-delimited entries independently of the generator.
    std::uint32_t hash = 2166136261u;
    for (std::size_t i = 0; i < EP_CHARSET.size(); ++i) {
        const auto token = static_cast<CharsetToken>(i);
        const auto text = decode_tokens_to_utf8({token});
        assert((encode_utf8_to_tokens(text) ==
                (i == 0 ? std::vector<CharsetToken>{} : std::vector<CharsetToken>{token})));
        for (unsigned char byte : text) hash = (hash ^ byte) * 16777619u;
        hash *= 16777619u;
    }
    assert(hash == EP_CHARSET_HASH);

    EventSlot slot;
    slot.title = u8"A\u4e2d";
    slot.options[2] = " ";
    slot.target_scope = TargetScope::Friends;
    const auto actions = build_slot_sync_actions(slot, SyncOpcode::FireNewsEvent);
    std::vector<std::string_view> names;
    for (const auto& action : actions) names.push_back(sync_action_button_name(action));
    assert((names == std::vector<std::string_view>{
        "ep_cmd_begin_tx", "ep_cmd_field_title", "ep_d00", "ep_d41",
        "ep_d55", "ep_d15", "ep_cmd_field_b3", "ep_d00", "ep_d08",
        "ep_cmd_commit", "ep_cmd_target_friends", "ep_cmd_fire_news_event"
    }));

    slot = {};
    slot.mode = SlotMode::NativeCountry;
    slot.title.assign(EP_MAX_TITLE + 1, 'A');
    slot.desc.assign(EP_MAX_DESC + 1, 'B');
    for (auto& option : slot.options) option.assign(EP_MAX_BTN + 1, 'C');
    const auto bounded = build_slot_sync_actions(slot);
    assert(bounded.size() == 10 + 2 * (36 + 160 + 4 * 24));
    assert(sync_action_button_name(bounded.back()) == "ep_cmd_fire_country_event");
    assert(sync_action_button_name({SyncOpcode::Digit, 67}) == "ep_d67");
    assert(sync_action_button_name({SyncOpcode::Digit, 68}).empty());
}
