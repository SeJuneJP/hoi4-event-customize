#pragma once

#include "override_engine.hpp"

#include <mutex>

namespace ep::bridge {

struct HotPatch {
    std::uint64_t window_seq;
    EventSlot slot;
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
};

void log(const char* format, ...) noexcept;
bool install_hooks(BridgeState& state);

} // namespace ep::bridge
