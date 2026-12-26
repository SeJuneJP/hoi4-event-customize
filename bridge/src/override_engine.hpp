#pragma once

#include "shared/protocol.hpp"

#include <deque>
#include <optional>

namespace ep::bridge {

// The owner serializes access when sharing an engine across threads.
class OverrideEngine {
public:
    static constexpr std::size_t history_capacity = 50;
    static constexpr std::size_t queue_capacity = 8192;
    bool global_enabled = true;
    std::array<EventSlot, 3> slots{};

    std::optional<std::size_t> matching_slot(const CapturedEvent& event) const;
    static CapturedEvent edit(const CapturedEvent& event, const EventSlot& slot);
    static std::string edit_field(std::string_view original, std::string_view replacement, const EventSlot& slot);
    bool apply_slot_to_event(const CapturedEvent& event, std::string& title, std::string& desc,
                             std::vector<std::string>& options, int& consumed_slot_idx);
    void consume(std::size_t index, std::uint64_t seq = 0);
    const auto& consumption_history() const { return consumed_; }

    std::uint64_t capture(CapturedEvent event);
    std::vector<CapturedEvent> captured_since(std::uint64_t seq) const;
    const CapturedEvent* latest_match(const EventSlot& slot) const;

    std::size_t build_mp_sync_stream(const EventSlot& slot, SyncOpcode after_commit,
                                     const CapturedEvent* source = nullptr);
    std::size_t presync(std::size_t first = 0);
    bool queue_action(SyncOpcode opcode);
    std::size_t sync_queue_size() const { return sync_.size(); }
    std::vector<SyncAction> take_sync_batch(std::size_t limit);
    const SyncAction* next_sync_action() const { return sync_.empty() ? nullptr : &sync_.front(); }
    void complete_sync_action() { sync_.pop_front(); }
    void discard_sync() { sync_.clear(); }
    void clear_all();

private:
    struct Consumption { std::size_t index; std::uint64_t seq; };
    std::deque<Consumption> consumed_;
    std::deque<CapturedEvent> events_;
    std::deque<SyncAction> sync_;
    std::uint64_t sequence_ = 0;
};

} // namespace ep::bridge
