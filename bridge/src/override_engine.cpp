#include "override_engine.hpp"

namespace ep::bridge {
namespace {

bool matches(const EventSlot& slot, const CapturedEvent& event) {
    return slot.window_type == event.window_type &&
           (slot.match_event_id.empty() || slot.match_event_id == event.event_id);
}

bool patch_text(std::string& text, const std::vector<PatchRule>& rules) {
    constexpr std::size_t limit = 4094;
    if (text.size() > limit) return false;
    for (const auto& rule : rules) {
        if (rule.find.empty()) continue;
        std::size_t pos = 0;
        while ((pos = text.find(rule.find, pos)) != std::string::npos) {
            if (rule.replace.size() > limit - (text.size() - rule.find.size())) return false;
            text.replace(pos, rule.find.size(), rule.replace);
            pos += rule.replace.size();
        }
    }
    return true;
}

} // namespace

std::optional<std::size_t> OverrideEngine::matching_slot(const CapturedEvent& event) const {
    if (!global_enabled) return {};
    for (std::size_t i = 0; i < slots.size(); ++i) {
        const auto& slot = slots[i];
        if (slot.enabled && slot.mode == SlotMode::HijackNext && slot.target_scope != TargetScope::Friends &&
            matches(slot, event)) return i;
    }
    return {};
}

std::string OverrideEngine::edit_field(std::string_view original, std::string_view replacement,
                                       const EventSlot& slot) {
    if (slot.edit_style != EditStyle::Patch && !replacement.empty()) return std::string(replacement);
    std::string output(original);
    if (slot.edit_style != EditStyle::Replace && !patch_text(output, slot.patch_rules))
        return std::string(original);
    return output;
}

CapturedEvent OverrideEngine::edit(const CapturedEvent& event, const EventSlot& slot) {
    auto result = event;
    result.title = edit_field(event.title, slot.title, slot);
    result.desc = edit_field(event.desc, slot.desc, slot);
    for (std::size_t i = 0; i < result.options.size(); ++i)
        result.options[i] = edit_field(event.options[i], i < slot.options.size() ? slot.options[i] : "", slot);
    return result;
}

bool OverrideEngine::apply_slot_to_event(const CapturedEvent& event, std::string& title, std::string& desc,
                                         std::vector<std::string>& options, int& consumed_slot_idx) {
    consumed_slot_idx = -1;
    const auto index = matching_slot(event);
    auto edited = index ? edit(event, slots[*index]) : event;
    title = std::move(edited.title);
    desc = std::move(edited.desc);
    options = std::move(edited.options);
    if (index && slots[*index].consume_on_trigger) {
        consume(*index, event.seq);
        consumed_slot_idx = static_cast<int>(*index);
    }
    return index.has_value();
}

void OverrideEngine::consume(std::size_t index, std::uint64_t seq) {
    if (index >= slots.size()) return;
    consumed_.push_back({index, seq});
    if (consumed_.size() > history_capacity) consumed_.pop_front();
    for (std::size_t i = index + 1; i < slots.size(); ++i) slots[i - 1] = std::move(slots[i]);
    slots.back() = {};
}

std::uint64_t OverrideEngine::capture(CapturedEvent event) {
    event.seq = ++sequence_;
    events_.push_back(std::move(event));
    if (events_.size() > history_capacity) events_.pop_front();
    return sequence_;
}

std::vector<CapturedEvent> OverrideEngine::captured_since(std::uint64_t seq) const {
    const auto first = std::upper_bound(events_.begin(), events_.end(), seq,
        [](std::uint64_t cursor, const CapturedEvent& event) { return cursor < event.seq; });
    return {first, events_.end()};
}

const CapturedEvent* OverrideEngine::latest_match(const EventSlot& slot) const {
    const auto it = std::find_if(events_.rbegin(), events_.rend(),
        [&slot](const CapturedEvent& event) { return matches(slot, event); });
    return it == events_.rend() ? nullptr : &*it;
}

std::size_t OverrideEngine::build_mp_sync_stream(const EventSlot& slot, SyncOpcode after_commit,
                                                 const CapturedEvent* source) {
    auto material = slot;
    if (slot.edit_style != EditStyle::Replace) {
        if (slot.edit_style == EditStyle::Patch) {
            material.title.clear();
            material.desc.clear();
            material.options = {};
        }
        if (const auto* orig = source ? source : latest_match(slot)) {
            // Only transmit changed fields; an omitted field preserves the receiver's own text.
            const auto resolved = edit(*orig, slot);
            if (resolved.title != orig->title) material.title = resolved.title;
            if (resolved.desc != orig->desc) material.desc = resolved.desc;
            for (std::size_t i = 0; i < material.options.size() && i < resolved.options.size(); ++i)
                if (resolved.options[i] != orig->options[i]) material.options[i] = resolved.options[i];
        }
    }
    auto actions = build_slot_sync_actions(material, after_commit);
    if (actions.size() > queue_capacity - sync_.size()) return 0;
    sync_.insert(sync_.end(), actions.begin(), actions.end());
    return actions.size();
}

std::size_t OverrideEngine::presync(std::size_t first) {
    if (global_enabled) {
        const auto match = std::find_if(slots.begin() + std::min(first, slots.size()), slots.end(), [](const EventSlot& slot) {
            return slot.enabled && slot.mode == SlotMode::HijackNext;
        });
        if (match != slots.end()) {
            // The Workshop overlay cannot filter by event ID. Preload, but do not arm it globally.
            const auto opcode = !match->match_event_id.empty() || match->target_scope == TargetScope::Host
                ? SyncOpcode::OverlayOff
                : match->window_type == EventWindowType::News ? SyncOpcode::OverlayNewsOn : SyncOpcode::OverlayCountryOn;
            return build_mp_sync_stream(*match, opcode);
        }
    }
    return queue_action(SyncOpcode::OverlayOff) ? 1 : 0;
}

bool OverrideEngine::queue_action(SyncOpcode opcode) {
    if (sync_.size() == queue_capacity) return false;
    sync_.push_back({opcode});
    return true;
}

std::vector<SyncAction> OverrideEngine::take_sync_batch(std::size_t limit) {
    const auto end = sync_.begin() + std::min(limit, sync_.size());
    std::vector<SyncAction> batch(sync_.begin(), end);
    sync_.erase(sync_.begin(), end);
    return batch;
}

void OverrideEngine::clear_all() {
    slots = {};
    sync_.clear();
    queue_action(SyncOpcode::ClearAll);
}

} // namespace ep::bridge
