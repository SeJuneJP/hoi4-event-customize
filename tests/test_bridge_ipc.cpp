#include "bridge_state.hpp"
#include "ipc_server.hpp"

#include "httplib.h"
#include "json.hpp"

#include <cstdlib>
#include <iostream>
#include <thread>

namespace ep::bridge {
void log(const char*, ...) noexcept {}
}

namespace {
using nlohmann::json;

void check(bool ok, const char* message) {
    if (!ok) {
        std::cerr << message << '\n';
        std::exit(1);
    }
}

json response(const httplib::Result& result, int status) {
    check(result && result->status == status, "unexpected HTTP status");
    return json::parse(result->body);
}
} // namespace

int main() {
    using namespace ep;
    using namespace ep::bridge;
    BridgeState state;
    state.hooks_ready = true;
    state.active_window_seq = state.engine.capture({0, "news.1", EventWindowType::News, "Original", "Description", {"A"}});
    state.engine.capture({0, "news.1", EventWindowType::News, "Already closed", "Description", {"A"}});

    httplib::Server server;
    const auto port = server.bind_to_any_port("127.0.0.1");
    check(port > 0, "cannot create test listener");
    configure_ipc(server, state, "127.0.0.1:" + std::to_string(port));
    std::thread listener([&] { server.listen_after_bind(); });
    httplib::Client client("127.0.0.1", port);
    client.set_read_timeout(2, 0);
    const auto post = [&](const char* path, const json& value, int status = 200) {
        return response(client.Post(path, value.dump(), "application/json"), status);
    };

    check(!response(client.Get("/api/status", {{"Host", "example.net"}}), 403)["ok"].get<bool>(),
          "must reject a rebinding host");
    check(!response(client.Get("/api/status", {{"Origin", "https://example.net"}}), 403)["ok"].get<bool>(),
          "must reject a browser origin");
    response(client.Get("/api/captured?since=-1"), 400);
    const auto events = response(client.Get("/api/captured?since=0"), 200)["events"];
    check(events.size() == 2 && events[0]["event_id"] == "news.1" && events[0]["window_type"] == "news",
          "capture schema does not match controller");
    const auto empty = response(client.Get("/api/upcoming"), 200);
    check(empty["delayed_events"] == json::array() && empty["active_focuses"] == json::array(),
          "upcoming feed must start with two empty arrays");
    check(!response(client.Get("/api/upcoming", {{"Origin", "https://example.net"}}), 403)["ok"].get<bool>(),
          "upcoming feed must reject a browser origin");
    {
        std::lock_guard lock(state.mutex);
        state.upcoming.observe_session(1000);
        state.local_actor_tag = 8;
        state.upcoming.add_delayed(1, {"news.1", EventWindowType::News, 7, "ENG", 17000000});
        state.upcoming.add_delayed(2, {"germany.4", EventWindowType::Country, 8, "GER", 60761040});
        state.upcoming.add_delayed(1, {"news.1", EventWindowType::News, 7, "ENG", 60761041});
        state.upcoming.add_delayed(3, {"ep_prank.1", EventWindowType::Country, 8, "GER", 1});
        state.upcoming.set_focus(7, {"ENG_rearm", "ENG", 42});
        state.upcoming.set_focus(8, {"GER_rhineland", "GER", 43});
        state.upcoming.set_focus(8, {"GER_anschluss", "GER", 44});
    }
    const auto pending = response(client.Get("/api/upcoming"), 200);
    check(pending["delayed_events"].size() == 2, "pending feed must skip prank events");
    const auto first = pending["delayed_events"][0];
    check(first["event_id"] == "germany.4" && first["window_type"] == "country" &&
          first["actor_tag"] == 8 && first["country_tag"] == "GER" &&
          first["fire_hour"] == 60761040 && first["fire_date"] == "1936.03.12" && first["is_local_player"] == true,
          "pending feed must be sorted by earliest fire hour and retain event identity");
    check(pending["delayed_events"][1]["window_type"] == "news" &&
          pending["delayed_events"][1]["is_local_player"] == false, "remote news data lost");
    check(pending["active_focuses"].size() == 2 && pending["active_focuses"][1]["focus_id"] == "GER_anschluss" &&
          pending["active_focuses"][1]["country_tag"] == "GER" && pending["active_focuses"][1]["updated_ms"] == 44 &&
          pending["active_focuses"][1]["is_local_player"] == true, "latest focus for country was not retained");
    {
        std::lock_guard lock(state.mutex);
        state.local_actor_tag = 7;
        state.upcoming.remove_delayed(2);
        state.upcoming.set_focus(8, {});
    }
    const auto remaining = response(client.Get("/api/upcoming"), 200);
    check(remaining["delayed_events"].size() == 1 && remaining["delayed_events"][0]["event_id"] == "news.1" &&
          remaining["delayed_events"][0]["is_local_player"] == true, "removal or player country change was not reflected");
    check(remaining["active_focuses"].size() == 1 && remaining["active_focuses"][0]["focus_id"] == "ENG_rearm",
          "clearing the current focus must remove its prediction");
    {
        std::lock_guard lock(state.mutex);
        state.upcoming.remove_delayed(1);
        for (std::uintptr_t key = 4; key < 107; ++key)
            state.upcoming.add_delayed(key, {"news.2", EventWindowType::News, 7, "ENG", 17000000 + int(key)});
        state.upcoming.add_delayed(107, {"news.3", EventWindowType::News, 7, "ENG", 16800000});
    }
    const auto bounded = response(client.Get("/api/upcoming"), 200)["delayed_events"];
    check(bounded.size() == 100 && bounded[0]["event_id"] == "news.3" && bounded.back()["fire_hour"] == 17000102,
          "pending feed must cap at 100 and prioritize earlier events over farther ones");
    {
        std::lock_guard lock(state.mutex);
        state.upcoming.observe_session(1000);
        check(!state.upcoming.delayed().empty(), "a regular tick must not clear upcoming events");
        state.upcoming.observe_session(1001);
    }
    check(response(client.Get("/api/upcoming"), 200) == empty,
          "switching sessions must not retain old focuses or delayed events");

    const json slot = {{"title", "A"}, {"mode", "fire_native"}, {"window_type", "news"}, {"enabled", true}};
    post("/api/slots", {{"slots", json::array({slot})}}, 400);
    post("/api/slots", {{"slots", json::array({slot, json::object(), json::object()})}, {"presync", false}});
    auto status = response(client.Get("/api/status"), 200);
    check(status["slots"][0]["mode"] == "fire_native" && status["slots"][0]["window_type"] == "news" &&
          status["active_window_open"] == true, "status must round-trip native news slots");
    check(post("/api/fire_native", {{"slot_index", 0}, {"slot", slot}, {"type", "news"}})["queued_actions"] == 7,
          "must enqueue native news transaction");
    post("/api/sync_now", {{"slot_index", 3}, {"slot", slot}}, 400);
    post("/api/hot_patch", {{"edit_style", "patch"},
        {"patch_rules", json::array({{{"find", "Original"}, {"replace", "A"}}})}});
    post("/api/hot_patch", {{"title", "Busy"}}, 409);
    {
        std::lock_guard lock(state.mutex);
        check(state.hot_patch && state.hot_patch->window_seq == 1 && state.hot_patch->slot.edit_style == EditStyle::Patch,
              "hot patch must be handed off to the captured window, not applied inline");
        const auto actions = state.engine.take_sync_batch(30);
        check(actions.size() >= 7 && actions[6].opcode == SyncOpcode::FireNewsEvent, "news request emitted wrong fire opcode");
        check(actions.size() == 13 && actions[8].opcode == SyncOpcode::FieldTitle && actions[10].digit == 41,
              "hot patch must resolve the exact active capture even when a newer one has the same ID");
    }
    post("/api/sync_now", {{"slot_index", 0}, {"slot", {{"enabled", false}}}, {"arm_overlay", "country"}});
    {
        std::lock_guard lock(state.mutex);
        const auto actions = state.engine.take_sync_batch(30);
        check(!actions.empty() && actions.back().opcode == SyncOpcode::OverlayOff,
              "disabled slot must not arm Workshop overlay");
        while (state.engine.queue_action(SyncOpcode::OverlayOff)) {}
    }
    post("/api/advance", json::object(), 503);
    {
        std::lock_guard lock(state.mutex);
        check(state.engine.slots[0].title == "A", "full queue must not consume current slot");
        state.engine.discard_sync();
    }
    check(post("/api/advance", json::object())["slots"][0]["enabled"] == false, "advance must rotate slot one");
    post("/api/clear_all", json::object());
    server.stop();
    listener.join();
}
