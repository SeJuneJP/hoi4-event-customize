#pragma once

#include "override_engine.hpp"

#include <algorithm>
#include <map>
#include <mutex>

namespace ep::bridge {

struct HotPatch {
    std::uint64_t window_seq;
    EventSlot slot;
};

struct DelayedEvent {
    std::string event_id;
    EventWindowType window_type;
    std::int32_t actor_tag;
    std::string country_tag;
    std::int32_t fire_hour;
};

struct ActiveFocus {
    std::string focus_id;
    std::string country_tag;
    std::uint64_t updated_ms{};
};

// All records are owned copies. Callers serialize access with BridgeState::mutex.
class UpcomingEvents {
public:
    void add_delayed(std::uintptr_t key, DelayedEvent event) {
        if (!key) return;
        remove_delayed(key);
        if (event.event_id.empty() || event.event_id.rfind("ep_prank.", 0) == 0) return;
        const auto pos = std::upper_bound(delayed_.begin(), delayed_.end(), event,
            [](const auto& value, const auto& entry) {
                return earlier(value, entry.second);
            });
        if (delayed_.size() == capacity && pos == delayed_.end()) return;
        delayed_.insert(pos, {key, std::move(event)});
        if (delayed_.size() > capacity) delayed_.pop_back();
    }

    void remove_delayed(std::uintptr_t key) {
        const auto pos = std::find_if(delayed_.begin(), delayed_.end(),
            [key](const auto& entry) { return entry.first == key; });
        if (pos != delayed_.end()) delayed_.erase(pos);
    }

    void set_focus(std::int32_t tag, ActiveFocus focus) {
        if (tag <= 0) return;
        if (focus.focus_id.empty()) focuses_.erase(tag);
        else focuses_.insert_or_assign(tag, std::move(focus));
    }

    const auto& delayed() const { return delayed_; }
    const auto& focuses() const { return focuses_; }
    void observe_session(std::uintptr_t session) {
        if (session == session_) return;
        session_ = session;
        delayed_.clear();
        focuses_.clear();
    }

private:
    static constexpr std::size_t capacity = 100;
    static bool earlier(const DelayedEvent& a, const DelayedEvent& b) {
        return a.fire_hour > 0 && (b.fire_hour <= 0 || a.fire_hour < b.fire_hour);
    }

    std::vector<std::pair<std::uintptr_t, DelayedEvent>> delayed_;
    std::map<std::int32_t, ActiveFocus> focuses_;
    std::uintptr_t session_{};
};

struct BridgeState {
    std::mutex mutex;
    OverrideEngine engine;
    std::string hoi4_version = "unverified";
    bool hooks_ready = false;
    bool tokens_ready = false;
    bool presync_pending = false;
    std::size_t tokens_found = 0;
    std::uint64_t active_window_seq = 0;
    std::uint64_t slot_revision = 0;
    std::optional<HotPatch> hot_patch;
    UpcomingEvents upcoming;
    std::int32_t local_actor_tag = 0;
};

void log(const char* format, ...) noexcept;
bool install_hooks(BridgeState& state);

} // namespace ep::bridge
