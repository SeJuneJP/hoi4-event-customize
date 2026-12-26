#include "override_engine.hpp"

#include <cstdlib>
#include <iostream>

namespace {

void check(bool ok, const char* message) {
    if (!ok) {
        std::cerr << message << '\n';
        std::exit(1);
    }
}

using namespace ep;
using namespace ep::bridge;

const CapturedEvent original{0, "example.7", EventWindowType::Country,
    u8"\u4e2d\u56fd", u8"\u4e2d\u56fd\u4e2d\u56fd", {"first", "", "third", "fourth", "fifth"}};

void replacement_rotates_three_slots() {
    OverrideEngine engine;
    for (std::size_t i = 0; i < engine.slots.size(); ++i) {
        engine.slots[i].enabled = true;
        engine.slots[i].title = std::to_string(i + 1);
        engine.slots[i].options = {"", "second", "", "last"};
    }
    std::string title, desc;
    std::vector<std::string> options;
    int consumed = -1;
    for (const auto* expected : {"1", "2", "3"}) {
        check(engine.apply_slot_to_event(original, title, desc, options, consumed), "expected matching slot");
        check(consumed == 0 && title == expected, "slots must rotate in order");
        check(desc == original.desc, "blank description must preserve original");
        check(options == std::vector<std::string>{"first", "second", "third", "last", "fifth"},
              "blank buttons and buttons beyond the four overrides must retain their positions");
    }
    check(!engine.apply_slot_to_event(original, title, desc, options, consumed) && consumed == -1,
          "all three one-shot slots must be consumed");
    check(engine.consumption_history().size() == 3, "consumptions must be recorded");
}

void patch_and_hybrid_apply_in_order() {
    EventSlot slot;
    slot.edit_style = EditStyle::Patch;
    slot.title = "explicit";
    slot.patch_rules = {{"", "ignored"}, {u8"\u4e2d\u56fd", u8"\u82f1\u56fd"},
        {u8"\u82f1\u56fd", u8"\u5fb7\u56fd"}, {"first", ""}};
    auto result = OverrideEngine::edit(original, slot);
    check(result.title == u8"\u5fb7\u56fd" && result.desc == u8"\u5fb7\u56fd\u5fb7\u56fd",
          "patch must apply ordered rules to all UTF-8 occurrences and ignore explicit fields");
    check(result.options[0].empty(), "patch must support removing all button text");
    slot.edit_style = EditStyle::Hybrid;
    slot.options[0] = "override";
    slot.options[3] = "must not add buttons";
    auto short_event = original;
    short_event.options.resize(1);
    result = OverrideEngine::edit(short_event, slot);
    check(result.title == "explicit" && result.desc == u8"\u5fb7\u56fd\u5fb7\u56fd" &&
          result.options == std::vector<std::string>{"override"}, "hybrid patches before replacing only existing fields");

    slot.patch_rules = {{"x", std::string(64, 'x')}, {"x", std::string(64, 'x')}};
    check(OverrideEngine::edit_field("x", "", slot) == "x",
          "overlong chained patches must preserve the original field without allocating a large replacement");
    slot.patch_rules = {{"x", std::string(4094, 'a')}};
    check(OverrideEngine::edit_field("x", "", slot).size() == 4094, "must allow a 4094-byte replacement");
}

void matching_skips_incompatible_slots() {
    OverrideEngine engine;
    auto& slot = engine.slots[0];
    slot.enabled = true;
    slot.match_event_id = "example.8";
    engine.slots[1].enabled = true;
    engine.slots[1].mode = SlotMode::NativeCountry;
    auto& matching = engine.slots[2];
    matching.enabled = true;
    matching.match_event_id = "example.7";
    matching.consume_on_trigger = false;
    check(engine.matching_slot(original) == 2, "must skip wrong ID and non-hijack modes");
    auto news = original;
    news.window_type = EventWindowType::News;
    check(!engine.matching_slot(news), "country slot must not match a news event");
    std::string title, desc;
    std::vector<std::string> options;
    int consumed = -1;
    check(engine.apply_slot_to_event(original, title, desc, options, consumed) && consumed == -1 &&
          engine.matching_slot(original) == 2, "persistent slot must not rotate");
    matching.target_scope = TargetScope::Friends;
    check(!engine.matching_slot(original), "friends-only slot must not modify host text");
    matching.target_scope = TargetScope::All;
    engine.global_enabled = false;
    check(!engine.matching_slot(original), "global disable must suppress host matches");
}

void captures_have_a_bounded_monotonic_cursor() {
    OverrideEngine engine;
    for (int i = 0; i < 55; ++i) engine.capture(original);
    auto events = engine.captured_since(0);
    check(events.size() == 50 && events.front().seq == 6 && events.back().seq == 55,
          "history must retain last 50 events with monotonic cursors");
    events = engine.captured_since(53);
    check(events.size() == 2 && events.front().seq == 54 && events.back().title == original.title,
          "cursor query must return only newer original events");
}

void batches_preserve_protocol_order_and_clear_pending_work() {
    OverrideEngine engine;
    EventSlot slot;
    slot.title = "A";
    slot.target_scope = TargetScope::Friends;
    check(engine.build_mp_sync_stream(slot, SyncOpcode::FireNewsEvent) == 7, "wrong action count");
    const auto first = engine.take_sync_batch(2);
    check(first.size() == 2 && first[0].opcode == SyncOpcode::BeginTx &&
          first[1].opcode == SyncOpcode::FieldTitle && engine.sync_queue_size() == 5,
          "batch must pop only its limit, in FIFO order");
    const auto tail = engine.take_sync_batch(20);
    check(tail.size() == 5 && tail[0].digit == 0 && tail[1].digit == 41 &&
          tail[2].opcode == SyncOpcode::Commit && tail[3].opcode == SyncOpcode::TargetFriends &&
          tail[4].opcode == SyncOpcode::FireNewsEvent, "wrong protocol ordering");
    engine.build_mp_sync_stream(slot, SyncOpcode::None);
    engine.clear_all();
    const auto clear = engine.take_sync_batch(20);
    check(clear.size() == 1 && clear[0].opcode == SyncOpcode::ClearAll, "clear must discard unsent work");
}

} // namespace

int main() {
    replacement_rotates_three_slots();
    patch_and_hybrid_apply_in_order();
    matching_skips_incompatible_slots();
    captures_have_a_bounded_monotonic_cursor();
    batches_preserve_protocol_order_and_clear_pending_work();
}
