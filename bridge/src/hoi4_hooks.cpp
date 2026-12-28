#include "bridge_state.hpp"
#include "scripted_gui.hpp"
#include "upcoming_game.hpp"

#include <windows.h>
#include <MinHook.h>

#include <atomic>
#include <utility>

namespace ep::bridge {
namespace {

using G = GameImage;
using Addr = std::uintptr_t;
using Method = void (*)(void*);
using Destroy = void* (*)(void*, unsigned);
using SetText = void (*)(void*, GameString*);
using Allocate = void* (*)(std::size_t);
using Resolve = void* (*)(const void*);
using ConstructDelayed = void* (*)(void*, void*, const std::int32_t*, void*, std::int32_t);
using AssignFocus = void (*)(void*, void*);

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

struct Runtime {
    GameImage game;
    BridgeState* state;
    Method setup{}, select{}, pump{};
    Destroy destroy{};
    ConstructDelayed construct_delayed{};
    Destroy destroy_delayed{};
    AssignFocus assign_focus{};
    SetText set_text{};
    std::atomic<DWORD> ui_thread{0};
    ScriptedGuiTable gui;
    bool logged_ready = false;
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

const void* player_state(const GameImage& game) {
    return *reinterpret_cast<void* const*>(game[G::PlayerState]);
}

void* delayed_ctor_hook(void* self, void* definition, const std::int32_t* actor, void* scope, std::int32_t delay) {
    auto& rt = *runtime;
    auto* result = rt.construct_delayed(self, definition, actor, scope, delay);
    if (!result || !definition) return result;
    try {
        const auto* session = player_state(rt.game);
        const auto tag = game_field<std::int32_t>(result, 0xc0);
        DelayedEvent event{
            game_id(definition, 0x40),
            game_field<std::uint8_t>(definition, 0x424) ? EventWindowType::News : EventWindowType::Country,
            tag, country_tag(session, tag), fire_hour(game_field<std::int32_t>(session, 0x468), delay)
        };
        std::lock_guard lock(rt.state->mutex);
        rt.state->upcoming.observe_session(reinterpret_cast<Addr>(session));
        rt.state->upcoming.add_delayed(reinterpret_cast<Addr>(result), std::move(event));
    } catch (...) {
        log("Could not retain delayed event");
    }
    return result;
}

void* delayed_dtor_hook(void* self, unsigned flags) {
    auto& rt = *runtime;
    try {
        std::lock_guard lock(rt.state->mutex);
        rt.state->upcoming.remove_delayed(reinterpret_cast<Addr>(self));
    } catch (...) {
        log("Could not remove delayed event");
    }
    return rt.destroy_delayed(self, flags);
}

// SetCurrentFocus forwards to this manager. Completion also calls it directly
// with a null focus. Read the committed value in case the assignment nested.
void assign_focus_hook(void* manager, void* focus) {
    auto& rt = *runtime;
    rt.assign_focus(manager, focus);
    try {
        const auto* session = player_state(rt.game);
        const auto* country = game_field<const void*>(manager, 0x08);
        const auto tag = game_field<std::int32_t>(country, 0x08);
        if (tag <= 0) return;
        const auto* current = game_field<const void*>(manager, 0x10);
        ActiveFocus active{game_id(current, 0x18), country_tag(session, tag), GetTickCount64()};
        std::lock_guard lock(rt.state->mutex);
        rt.state->upcoming.observe_session(reinterpret_cast<Addr>(session));
        rt.state->upcoming.set_focus(tag, std::move(active));
    } catch (...) {
        log("Could not retain current focus");
    }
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
    rt.gui.update(rt.game, now);
    const auto* current_state = player_state(rt.game);
    const auto country = current_state ? local_tag(rt.game) : 0;
    if (rt.gui.ready() && !rt.logged_ready) {
        log("Resolved ep_sync_receiver_gui and all %zu button effects", rt.gui.found() - 1);
        rt.logged_ready = true;
    }
    {
        std::lock_guard lock(state.mutex);
        state.upcoming.observe_session(reinterpret_cast<Addr>(current_state));
        state.local_actor_tag = country;
        state.tokens_found = rt.gui.found();
        state.tokens_ready = rt.gui.ready();
        if (!state.tokens_ready) return;
        if (state.presync_pending) state.presync_pending = !state.engine.presync();
        if (!state.engine.sync_queue_size()) return;
    }
    auto* session = virtual_get(rt.game[G::GameApp], 0x88);
    if (!session) return;
    if (country <= 0) return;
    for (unsigned i = 0; i < 10; ++i) {
        SyncAction action;
        {
            std::lock_guard lock(state.mutex);
            const auto* next = state.engine.next_sync_action();
            if (!next) break;
            action = *next;
            state.engine.complete_sync_action();
        }
        const auto effect = rt.gui.effect(action);
        if (action.opcode == SyncOpcode::Commit || action.opcode == SyncOpcode::FireCountryEvent ||
            action.opcode == SyncOpcode::FireNewsEvent)
            log("Posting %.*s for country %d", int(effect.size()), effect.data(), country);
        if (!post_scripted_effect(rt.game, session, country, effect)) {
            log("Command construction or PostCommand failed for %.*s; dropping incomplete stream",
                int(effect.size()), effect.data());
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
    if (rt.ui_thread.compare_exchange_strong(unset, current))
        log("UI tick active on thread %lu", current);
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
        !hook(G::DelayedEventDtor, delayed_dtor_hook, runtime->destroy_delayed) ||
        !hook(G::DelayedEventCtor, delayed_ctor_hook, runtime->construct_delayed) ||
        !hook(G::AssignCurrentFocus, assign_focus_hook, runtime->assign_focus) ||
        !hook(G::Pump, pump_hook, runtime->pump) || MH_ApplyQueued() != MH_OK) {
        MH_Uninitialize();
        return false;
    }
    std::lock_guard lock(state.mutex);
    state.hooks_ready = true;
    log("Event window, option, delayed event, focus and pump hooks ready");
    return true;
}

} // namespace ep::bridge
