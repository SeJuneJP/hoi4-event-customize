#include "bridge_state.hpp"
#include "game_abi.hpp"
#include "rtti_scanner.hpp"

#include <windows.h>
#include <MinHook.h>

#include <atomic>
#include <new>
#include <utility>

namespace ep::bridge {
namespace {

using G = GameImage;
using Addr = std::uintptr_t;
using Method = void (*)(void*);
using Destroy = void* (*)(void*, unsigned);
using SetText = void (*)(void*, GameString*);
using GetToken = const GameString* (*)(std::int32_t);
using Allocate = void* (*)(std::size_t);
// On 1.20.2.1 the accepted path sets BL=1 and returns it in AL; rejection clears AL.
using Post = bool (*)(void*, ButtonCommand*, std::uint8_t);
using Resolve = void* (*)(const void*);

template <typename T>
T field(const void* object, std::size_t offset) {
    T value;
    std::memcpy(&value, static_cast<const unsigned char*>(object) + offset, sizeof(value));
    return value;
}

struct EventKey {
    std::uint64_t definition;
    std::uint32_t instance;
    std::uint32_t actor;
    bool operator==(const EventKey& other) const {
        return definition == other.definition && instance == other.instance && actor == other.actor;
    }
};

struct Window {
    void* self{};
    EventKey key{};
    CapturedEvent original;
    std::optional<EventSlot> slot;
    void* title{};
    void* desc{};
    std::vector<void*> options;
};

struct TokenTable {
    std::unordered_map<std::string_view, std::int32_t> ids;
    std::int32_t cursor = 0;
    std::size_t found = 0;
    ULONGLONG retry = 0;

    TokenTable() {
        ids.emplace("ep_sync_receiver_gui", -1);
        for (CharsetToken i = 0; i < EP_RADIX; ++i)
            ids.emplace(sync_action_button_name({SyncOpcode::Digit, i}), -1);
        for (auto i = int(SyncOpcode::BeginTx); i <= int(SyncOpcode::ClearAll); ++i)
            ids.emplace(sync_action_button_name({static_cast<SyncOpcode>(i)}), -1);
    }

    bool ready() const { return found == ids.size(); }
    void update(const GameImage& game, ULONGLONG now) {
        if (ready() || now < retry) return;
        const auto limit = *reinterpret_cast<const std::int32_t*>(game[G::MaxToken]);
        if (limit < 1 || limit > 10000000) return;
        const auto lookup = reinterpret_cast<GetToken>(game[G::GetToken]);
        const auto stop = std::min(cursor + 4096, limit + 1);
        for (; cursor < stop && !ready(); ++cursor) {
            const auto* token = lookup(cursor);
            if (!token || token->size < 6 || token->size > 48) continue;
            const auto text = token->view();
            if (text.substr(0, 3) != "ep_") continue;
            const auto it = ids.find(text);
            if (it != ids.end() && it->second < 0) {
                it->second = cursor;
                ++found;
            }
        }
        if (!ready() && cursor > limit) retry = now + 1000;
    }
};

struct Runtime {
    GameImage game;
    BridgeState* state;
    Method setup{}, select{}, pump{};
    Destroy destroy{};
    SetText set_text{};
    std::atomic<DWORD> ui_thread{0};
    TokenTable tokens;
    ULONGLONG last_tick = 0;
    std::vector<Window> windows;
    std::deque<EventKey> local_events;
};

Runtime* runtime;
thread_local Window* building;
thread_local bool pumping;

void describe(CapturedEvent& event, const void* definition) {
    if (!definition) return;
    event.event_id = field<GameString>(definition, 0x40).view();
    event.window_type = field<std::uint8_t>(definition, 0x424) ? EventWindowType::News : EventWindowType::Country;
}

void publish_active(Runtime& rt) {
    auto& state = *rt.state;
    state.active_window_seq = rt.windows.empty() ? 0 : rt.windows.back().original.seq;
    if (state.hot_patch && state.hot_patch->window_seq != state.active_window_seq) state.hot_patch.reset();
}

void setup_hook(void* self) {
    auto& rt = *runtime;
    auto& state = *rt.state;
    Window window;
    std::optional<std::size_t> index;
    std::uint64_t revision = 0;
    try {
        const auto* definition = field<void*>(self, 0x68);
        window.self = self;
        window.key = {definition ? field<std::uint64_t>(definition, 8) : 0,
                      field<std::uint32_t>(self, 0x60), field<std::uint32_t>(self, 0x70)};
        describe(window.original, definition);
        std::lock_guard lock(state.mutex);
        const auto previous = std::find_if(rt.windows.begin(), rt.windows.end(),
            [self](const auto& entry) { return entry.self == self; });
        if (previous != rt.windows.end()) {
            if (previous->key == window.key) {
                window.original.seq = previous->original.seq;
                window.slot = previous->slot;
            }
            rt.windows.erase(previous);
            publish_active(rt);
        }
        if (!window.original.seq) {
            index = state.engine.matching_slot(window.original);
            if (index) window.slot = state.engine.slots[*index];
        }
        if (!state.engine.global_enabled) window.slot.reset();
        revision = state.slot_revision;
    } catch (...) {
        log("Could not prepare event capture");
        return rt.setup(self);
    }

    const auto outer = std::exchange(building, &window);
    rt.setup(self);
    building = outer;
    if (!window.title && !window.desc && window.options.empty()) return;
    try {
        std::lock_guard lock(state.mutex);
        if (!window.original.seq) {
            window.original.seq = state.engine.capture(window.original);
            rt.local_events.push_back(window.key);
            if (rt.local_events.size() > OverrideEngine::history_capacity) rt.local_events.pop_front();
            if (revision == state.slot_revision && index && window.slot->consume_on_trigger) {
                state.engine.consume(*index, window.original.seq);
                ++state.slot_revision;
            }
        }
        rt.windows.push_back(std::move(window));
        publish_active(rt);
    } catch (...) {
        log("Could not retain event capture");
    }
}

void* destroy_hook(void* self, unsigned flags) {
    auto& rt = *runtime;
    {
        std::lock_guard lock(rt.state->mutex);
        rt.windows.erase(std::remove_if(rt.windows.begin(), rt.windows.end(),
            [self](const auto& window) { return window.self == self; }), rt.windows.end());
        publish_active(rt);
    }
    return rt.destroy(self, flags);
}

// The game consumes its by-value argument. A new string must use the game heap,
// never the bridge's statically linked C++ allocator.
void set_fresh(void* box, std::string_view text) {
    GameString temporary;
    if (box && temporary.assign(text, reinterpret_cast<Allocate>(runtime->game[G::Allocate])))
        runtime->set_text(box, &temporary);
}

__attribute__((noinline)) void text_hook(void* box, GameString* input) {
    auto& rt = *runtime;
    auto* window = building;
    if (!window || !input || !box) return rt.set_text(box, input);
    const auto caller = reinterpret_cast<Addr>(__builtin_return_address(0));
    std::optional<std::string> changed;
    try {
        auto& event = window->original;
        const auto original = input->view();
        const auto* slot = window->slot ? &*window->slot : nullptr;
        std::string_view override_text;
        if (caller == rt.game[G::TitleReturn]) {
            event.title = original;
            window->title = box;
            if (slot) override_text = slot->title;
        } else if (caller == rt.game[G::DescReturn]) {
            event.desc = original;
            window->desc = box;
            if (slot) override_text = slot->desc;
        } else if (caller == rt.game[G::OptionReturn]) {
            const auto i = event.options.size();
            event.options.emplace_back(original);
            window->options.push_back(box);
            if (slot && i < slot->options.size()) override_text = slot->options[i];
        } else {
            slot = nullptr;
        }
        if (slot) {
            auto rendered = OverrideEngine::edit_field(original, override_text, *slot);
            if (rendered != original && rendered.size() <= 4094) changed.emplace(std::move(rendered));
        }
    } catch (...) {
        log("Could not capture event field");
    }
    // Let SetText release its own incoming buffer, including MSVC large allocations.
    rt.set_text(box, input);
    if (changed) set_fresh(box, *changed);
}

void select_hook(void* command) {
    auto& rt = *runtime;
    if (command) {
        try {
            const EventKey key{field<std::uint64_t>(command, 0x2c), field<std::uint32_t>(command, 0x28),
                               field<std::uint32_t>(command, 0x34)};
            CapturedEvent event;
            if (key.definition) {
                const auto resolve = reinterpret_cast<Resolve>(rt.game[G::ResolveDefinition]);
                describe(event, resolve(static_cast<const unsigned char*>(command) + 0x2c));
            }
            auto& state = *rt.state;
            std::lock_guard lock(state.mutex);
            auto& engine = state.engine;
            const auto local = std::find(rt.local_events.begin(), rt.local_events.end(), key);
            if (local != rt.local_events.end()) {
                // This host event already consumed its slot during Setup.
                rt.local_events.erase(local);
                if (engine.global_enabled) state.presync_pending = !engine.presync();
            } else if (engine.global_enabled && !event.event_id.empty()) {
                for (std::size_t i = 0; i < engine.slots.size(); ++i) {
                    const auto& slot = engine.slots[i];
                    if (!slot.enabled || slot.mode != SlotMode::HijackNext ||
                        slot.target_scope == TargetScope::Host || slot.window_type != event.window_type ||
                        (!slot.match_event_id.empty() && slot.match_event_id != event.event_id)) continue;
                    if (slot.consume_on_trigger) {
                        engine.consume(i);
                        ++state.slot_revision;
                    }
                    state.presync_pending = !engine.presync();
                    break;
                }
            }
        } catch (...) {
            log("Could not advance event queue");
        }
    }
    rt.select(command);
}

void* virtual_get(Addr global, std::size_t offset) {
    auto* object = *reinterpret_cast<void**>(global);
    if (!object) return nullptr;
    auto* vtable = field<void*>(object, 0);
    if (!vtable) return nullptr;
    auto method = field<void* (*)(void*)>(vtable, offset);
    return method ? method(object) : nullptr;
}

std::int32_t local_tag(const GameImage& game) {
    if (const auto* tag = virtual_get(game[G::PlayerApp], 0xa0)) {
        const auto value = field<std::int32_t>(tag, 0);
        if (value > 0) return value;
    }
    const auto* state = *reinterpret_cast<void**>(game[G::PlayerState]);
    if (!state) return 0;
    const auto first = field<std::int32_t>(state, 0x520);
    return first > 0 ? first : field<std::int32_t>(state, 0x524);
}

void apply_pending(Runtime& rt) {
    std::optional<HotPatch> patch;
    Window window;
    {
        auto& state = *rt.state;
        std::lock_guard lock(state.mutex);
        if (!state.hot_patch || rt.windows.empty()) return;
        patch = std::exchange(state.hot_patch, std::nullopt);
        auto& active = rt.windows.back();
        if (active.original.seq != patch->window_seq || patch->slot.target_scope == TargetScope::Friends) return;
        active.slot = patch->slot;
        window = active;
    }
    const auto edited = OverrideEngine::edit(window.original, patch->slot);
    set_fresh(window.title, edited.title);
    set_fresh(window.desc, edited.desc);
    for (std::size_t i = 0; i < std::min(window.options.size(), edited.options.size()); ++i)
        set_fresh(window.options[i], edited.options[i]);
}

void tick(Runtime& rt) {
    const auto now = GetTickCount64();
    if (now - rt.last_tick < 25) return;
    rt.last_tick = now;
    apply_pending(rt);
    auto& state = *rt.state;
    auto& tokens = rt.tokens;
    if (!tokens.ready()) {
        tokens.update(rt.game, now);
        std::lock_guard lock(state.mutex);
        state.tokens_found = tokens.found;
        state.tokens_ready = tokens.ready();
        if (!tokens.ready()) return;
        log("Resolved all %zu Workshop tokens", tokens.found);
    }
    {
        std::lock_guard lock(state.mutex);
        if (state.presync_pending) state.presync_pending = !state.engine.presync();
        if (!state.engine.sync_queue_size()) return;
    }
    auto* session = virtual_get(rt.game[G::GameApp], 0x88);
    if (!session) return;
    const auto country = local_tag(rt.game);
    if (country <= 0) return;
    auto allocate = reinterpret_cast<Allocate>(rt.game[G::Allocate]);
    auto post = reinterpret_cast<Post>(rt.game[G::PostCommand]);
    for (unsigned i = 0; i < 10; ++i) {
        std::int32_t button;
        {
            std::lock_guard lock(state.mutex);
            const auto* next = state.engine.next_sync_action();
            if (!next) break;
            button = tokens.ids.at(sync_action_button_name(*next));
            state.engine.complete_sync_action();
        }
        auto* storage = allocate(sizeof(ButtonCommand));
        if (!storage) {
            log("Command allocation failed");
            std::lock_guard lock(state.mutex);
            state.engine.discard_sync();
            break;
        }
        auto* cmd = new (storage) ButtonCommand{rt.game[G::ButtonVtable]};
        cmd->country = static_cast<std::uint32_t>(country);
        cmd->button = static_cast<std::uint32_t>(button);
        cmd->gui = static_cast<std::uint32_t>(tokens.ids.at("ep_sync_receiver_gui"));
        // PostCommand takes ownership even on rejection. Never delete or retry this object.
        if (!post(session, cmd, 0)) {
            log("PostCommand rejected button %d; dropping incomplete stream", button);
            std::lock_guard lock(state.mutex);
            state.engine.discard_sync();
            break;
        }
    }
}

void pump_hook(void* device) {
    auto& rt = *runtime;
    rt.pump(device);
    if (pumping || building) return;
    DWORD unset = 0;
    const auto current = GetCurrentThreadId();
    rt.ui_thread.compare_exchange_strong(unset, current);
    if (rt.ui_thread != current) return;
    pumping = true;
    try {
        tick(rt);
    } catch (...) {
        log("Game-thread queue processing failed");
    }
    pumping = false;
}

template <typename Fn>
bool hook(G::Symbol address, Fn detour, Fn& original) {
    auto* target = reinterpret_cast<void*>(runtime->game[address]);
    auto status = MH_CreateHook(target, reinterpret_cast<void*>(detour), reinterpret_cast<void**>(&original));
    if (status == MH_OK) status = MH_QueueEnableHook(target);
    if (status != MH_OK) log("Hook %p: %s", target, MH_StatusToString(status));
    return status == MH_OK;
}

} // namespace

bool install_hooks(BridgeState& state) {
    const auto image = scan_game(GetModuleHandleW(nullptr));
    if (!image) return false;
    state.hoi4_version = image->exact_build ? "1.20.2.1" : "dynamic";
    runtime = new Runtime{*image, &state};
    if (MH_Initialize() != MH_OK) return false;
    if (!hook(G::SetText, text_hook, runtime->set_text) ||
        !hook(G::Destroy, destroy_hook, runtime->destroy) ||
        !hook(G::Setup, setup_hook, runtime->setup) ||
        !hook(G::SelectOption, select_hook, runtime->select) ||
        !hook(G::Pump, pump_hook, runtime->pump) || MH_ApplyQueued() != MH_OK) {
        MH_Uninitialize();
        return false;
    }
    std::lock_guard lock(state.mutex);
    state.hooks_ready = true;
    log("Event window, option and pump hooks ready");
    return true;
}

} // namespace ep::bridge
