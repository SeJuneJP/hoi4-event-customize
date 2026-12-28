#include "ipc_server.hpp"
#include "bridge_state.hpp"
#include "upcoming_game.hpp"

#include "httplib.h"
#include "json.hpp"

#include <charconv>
#include <stdexcept>

namespace ep::bridge {
namespace {

using nlohmann::json;
constexpr char content_type[] = "application/json; charset=utf-8";
constexpr char loopback[] = "127.0.0.1";
constexpr int port = 27404;

const char* window_name(EventWindowType type) { return type == EventWindowType::News ? "news" : "country"; }

template <typename T>
T choice(const json& obj, const char* key, T fallback,
         std::initializer_list<std::pair<std::string_view, T>> values) {
    const auto it = obj.find(key);
    if (it == obj.end()) return fallback;
    const auto& name = it->get_ref<const std::string&>();
    for (const auto& value : values) if (name == value.first) return value.second;
    throw std::invalid_argument(key);
}

std::string text(const json& obj, const char* key) {
    auto value = obj.value(key, std::string{});
    if (value.size() > 4094 || value.find('\0') != std::string::npos) throw std::invalid_argument(key);
    return value;
}

EventSlot read_slot(const json& obj) {
    if (!obj.is_object()) throw std::invalid_argument("slot");
    EventSlot slot;
    slot.enabled = obj.value("enabled", false);
    slot.consume_on_trigger = obj.value("consume_on_trigger", true);
    slot.window_type = choice(obj, "window_type", slot.window_type,
        {{"country", EventWindowType::Country}, {"news", EventWindowType::News}});
    slot.mode = choice(obj, "mode", slot.mode, {{"hijack_next", SlotMode::HijackNext},
        {"fire_native", slot.window_type == EventWindowType::News ? SlotMode::NativeNews : SlotMode::NativeCountry}});
    slot.edit_style = choice(obj, "edit_style", slot.edit_style,
        {{"replace", EditStyle::Replace}, {"patch", EditStyle::Patch}, {"hybrid", EditStyle::Hybrid}});
    slot.target_scope = choice(obj, "target_scope", slot.target_scope,
        {{"all", TargetScope::All}, {"friends", TargetScope::Friends}, {"host", TargetScope::Host}});
    slot.match_event_id = text(obj, "match_event_id");
    slot.title = text(obj, "title");
    slot.desc = text(obj, "desc");
    if (const auto it = obj.find("options"); it != obj.end()) {
        if (!it->is_array() || it->size() > slot.options.size()) throw std::invalid_argument("options");
        for (std::size_t i = 0; i < it->size(); ++i) slot.options[i] = text(json{{"option", (*it)[i]}}, "option");
    }
    if (const auto it = obj.find("patch_rules"); it != obj.end()) {
        if (!it->is_array() || it->size() > 32) throw std::invalid_argument("patch_rules");
        for (const auto& rule : *it) {
            if (!rule.is_object() || !rule.contains("find") || !rule.contains("replace"))
                throw std::invalid_argument("patch_rule");
            slot.patch_rules.push_back({text(rule, "find"), text(rule, "replace")});
        }
    }
    return slot;
}

json write_slots(const OverrideEngine& engine) {
    auto result = json::array();
    for (const auto& slot : engine.slots) {
        auto rules = json::array();
        for (const auto& rule : slot.patch_rules) rules.push_back({{"find", rule.find}, {"replace", rule.replace}});
        result.push_back({
            {"enabled", slot.enabled}, {"consume_on_trigger", slot.consume_on_trigger},
            {"mode", slot.mode == SlotMode::HijackNext ? "hijack_next" : "fire_native"},
            {"window_type", window_name(slot.window_type)}, {"match_event_id", slot.match_event_id},
            {"edit_style", slot.edit_style == EditStyle::Patch ? "patch" :
                slot.edit_style == EditStyle::Hybrid ? "hybrid" : "replace"},
            {"target_scope", slot.target_scope == TargetScope::All ? "all" :
                slot.target_scope == TargetScope::Friends ? "friends" : "host"},
            {"title", slot.title}, {"desc", slot.desc}, {"options", slot.options}, {"patch_rules", std::move(rules)},
        });
    }
    return result;
}

void reply(httplib::Response& res, const json& value, int status = 200) {
    res.status = status;
    res.set_content(value.dump(-1, ' ', false, json::error_handler_t::replace), content_type);
}

void error(httplib::Response& res, int status, const char* message) {
    reply(res, {{"ok", false}, {"error", message}}, status);
}

template <typename Handler>
void post(httplib::Server& server, const char* path, Handler handle) {
    server.Post(path, [handle](const httplib::Request& req, httplib::Response& res) {
        const auto type = req.get_header_value("Content-Type");
        if (type != "application/json" && type.rfind("application/json;", 0) != 0)
            return error(res, 415, "Expected application/json");
        const auto body = json::parse(req.body, nullptr, false);
        if (!body.is_object()) return error(res, 400, "Expected a JSON object");
        try {
            handle(body, res);
        } catch (const json::exception&) {
            error(res, 400, "Invalid request fields");
        } catch (const std::invalid_argument&) {
            error(res, 400, "Invalid request fields");
        }
    });
}

void queued(httplib::Response& res, std::size_t count) {
    if (!count) return error(res, 503, "Sync queue full");
    reply(res, {{"ok", true}, {"queued_actions", count}});
}

std::size_t slot_index(const json& body) {
    const char* key = body.contains("slot_index") ? "slot_index" : "index";
    if (!body.contains(key)) return 0;
    const auto& value = body.at(key);
    if (!value.is_number_integer() || value < 0 || value > 2) throw std::invalid_argument(key);
    return value.get<std::size_t>();
}

} // namespace

void configure_ipc(httplib::Server& server, BridgeState& state, std::string expected_host) {
    server.set_payload_max_length(256 * 1024);
    server.set_read_timeout(3, 0);
    server.set_write_timeout(3, 0);
    server.set_default_headers({{"Cache-Control", "no-store"}, {"X-Content-Type-Options", "nosniff"}});
    server.new_task_queue = [] { return new httplib::ThreadPool(2, 16); };
    server.set_pre_routing_handler([host = std::move(expected_host)](const auto& req, auto& res) {
        using HandlerResponse = httplib::Server::HandlerResponse;
        if (req.remote_addr == loopback && req.get_header_value("Host") == host &&
            !req.has_header("Origin") && req.get_header_value("Sec-Fetch-Site") != "cross-site")
            return HandlerResponse::Unhandled;
        error(res, 403, "Loopback controller only");
        return HandlerResponse::Handled;
    });
    server.Get("/api/status", [&state](const auto&, auto& res) {
        std::lock_guard lock(state.mutex);
        reply(res, {{"ok", true}, {"attached", true}, {"hoi4_version", state.hoi4_version},
            {"hooks_ready", state.hooks_ready}, {"tokens_ready", state.tokens_ready},
            {"tokens_found", state.tokens_found}, {"sync_queue_size", state.engine.sync_queue_size()},
            {"global_enabled", state.engine.global_enabled}, {"slots", write_slots(state.engine)},
            {"active_window_open", state.active_window_seq != 0}});
    });
    server.Get("/api/captured", [&state](const auto& req, auto& res) {
        std::uint64_t since = 0;
        if (req.has_param("since")) {
            const auto param = req.get_param_value("since");
            const auto last = param.data() + param.size();
            const auto parsed = std::from_chars(param.data(), last, since);
            if (parsed.ec != std::errc{} || parsed.ptr != last) return error(res, 400, "Invalid cursor");
        }
        auto events = json::array();
        {
            std::lock_guard lock(state.mutex);
            for (const auto& event : state.engine.captured_since(since))
                events.push_back({{"seq", event.seq}, {"event_id", event.event_id}, {"window_type", window_name(event.window_type)},
                    {"title", event.title}, {"desc", event.desc}, {"options", event.options}});
        }
        reply(res, {{"events", std::move(events)}});
    });
    server.Get("/api/upcoming", [&state](const auto&, auto& res) {
        auto events = json::array();
        auto focuses = json::array();
        {
            std::lock_guard lock(state.mutex);
            const auto is_local = [tag = state.local_actor_tag](std::int32_t actor) {
                return tag > 0 && tag == actor;
            };
            for (const auto& entry : state.upcoming.delayed()) {
                const auto& event = entry.second;
                events.push_back({{"event_id", event.event_id}, {"window_type", window_name(event.window_type)},
                    {"actor_tag", event.actor_tag}, {"country_tag", event.country_tag},
                    {"is_local_player", is_local(event.actor_tag)}, {"fire_hour", event.fire_hour},
                    {"fire_date", fire_date(event.fire_hour)}});
            }
            for (const auto& [actor, focus] : state.upcoming.focuses())
                focuses.push_back({{"focus_id", focus.focus_id}, {"actor_tag", actor}, {"country_tag", focus.country_tag},
                    {"is_local_player", is_local(actor)}, {"updated_ms", focus.updated_ms}});
        }
        reply(res, {{"delayed_events", std::move(events)}, {"active_focuses", std::move(focuses)}});
    });
    post(server, "/api/slots", [&state](const json& body, auto& res) {
        const auto& values = body.at("slots");
        if (!values.is_array() || values.size() != 3) throw std::invalid_argument("slots");
        std::array<EventSlot, 3> slots{read_slot(values[0]), read_slot(values[1]), read_slot(values[2])};
        const auto presync = body.value("presync", false);
        std::lock_guard lock(state.mutex);
        const auto enabled = body.value("global_enabled", state.engine.global_enabled);
        const auto was_enabled = state.engine.global_enabled;
        state.engine.slots = std::move(slots);
        state.engine.global_enabled = enabled;
        state.presync_pending = false;
        ++state.slot_revision;
        if (was_enabled && !enabled) {
            state.hot_patch.reset();
            state.engine.discard_sync();
        }
        if (presync || (was_enabled && !enabled)) return queued(res, state.engine.presync());
        reply(res, {{"ok", true}, {"queued_actions", 0}});
    });
    post(server, "/api/sync_now", [&state](const json& body, auto& res) {
        const auto index = slot_index(body);
        auto opcode = choice(body, "arm_overlay", SyncOpcode::None,
            {{"country", SyncOpcode::OverlayCountryOn}, {"news", SyncOpcode::OverlayNewsOn}, {"off", SyncOpcode::OverlayOff}});
        std::lock_guard lock(state.mutex);
        const auto slot = body.contains("slot") ? read_slot(body.at("slot")) : state.engine.slots[index];
        if (!state.engine.global_enabled || !slot.enabled || !slot.match_event_id.empty() ||
            slot.target_scope == TargetScope::Host) opcode = SyncOpcode::OverlayOff;
        queued(res, state.engine.build_mp_sync_stream(slot, opcode));
    });
    post(server, "/api/fire_native", [&state](const json& body, auto& res) {
        const auto index = slot_index(body);
        std::lock_guard lock(state.mutex);
        auto slot = body.contains("slot") ? read_slot(body.at("slot")) : state.engine.slots[index];
        slot.window_type = choice(body, "type", slot.window_type,
            {{"country", EventWindowType::Country}, {"news", EventWindowType::News}});
        queued(res, state.engine.build_mp_sync_stream(slot, slot.window_type == EventWindowType::News
            ? SyncOpcode::FireNewsEvent : SyncOpcode::FireCountryEvent));
    });
    post(server, "/api/hot_patch", [&state](const json& body, auto& res) {
        auto slot = read_slot(body.contains("slot") ? body.at("slot") : body);
        std::lock_guard lock(state.mutex);
        if (!state.active_window_seq) return error(res, 409, "No active event window");
        if (state.hot_patch) return error(res, 409, "A hot patch is already pending");
        const auto events = state.engine.captured_since(state.active_window_seq - 1);
        if (events.empty() || events.front().seq != state.active_window_seq)
            return error(res, 409, "Active event is no longer retained");
        slot.window_type = events.front().window_type;
        slot.match_event_id = events.front().event_id;
        const auto count = state.engine.build_mp_sync_stream(slot, SyncOpcode::None, &events.front());
        if (!count) return error(res, 503, "Sync queue full");
        state.hot_patch = HotPatch{state.active_window_seq, std::move(slot)};
        reply(res, {{"ok", true}});
    });
    post(server, "/api/advance", [&state](const json&, auto& res) {
        std::lock_guard lock(state.mutex);
        const auto count = state.engine.presync(1);
        if (!count) return error(res, 503, "Sync queue full");
        state.presync_pending = false;
        state.engine.consume(0);
        ++state.slot_revision;
        reply(res, {{"ok", true}, {"slots", write_slots(state.engine)}, {"queued_actions", count}});
    });
    post(server, "/api/clear_all", [&state](const json&, auto& res) {
        std::lock_guard lock(state.mutex);
        state.engine.clear_all();
        state.presync_pending = false;
        state.hot_patch.reset();
        ++state.slot_revision;
        reply(res, {{"ok", true}});
    });
}

void run_ipc(BridgeState& state) {
    httplib::Server server;
    configure_ipc(server, state, "127.0.0.1:27404");
    if (!server.bind_to_port(loopback, port)) {
        log("IPC could not bind %s:%d", loopback, port);
        return;
    }
    log("IPC listening at %s:%d", loopback, port);
    if (!server.listen_after_bind()) log("IPC listener stopped with an error");
}

} // namespace ep::bridge
