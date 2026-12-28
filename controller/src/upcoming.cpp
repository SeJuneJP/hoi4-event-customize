#include "upcoming.hpp"

#include <algorithm>
#include <limits>
#include <set>

using nlohmann::json;

namespace prank {
namespace {
constexpr std::size_t feed_limit = 25;

std::string text(const json& row, const char* key) {
    const auto it = row.find(key);
    return it != row.end() && it->is_string() ? it->get<std::string>() : std::string{};
}

bool local(const json& row) {
    const auto it = row.find("is_local_player");
    return it != row.end() && *it == true;
}

std::int64_t hour(const json& row) {
    const auto it = row.find("fire_hour");
    if (it != row.end() && it->is_number_integer() && *it > 0) return it->get<std::int64_t>();
    return std::numeric_limits<std::int64_t>::max();
}

std::vector<const json*> ordered(const json& activity, const char* key) {
    std::vector<const json*> rows;
    const auto it = activity.find(key);
    if (it != activity.end() && it->is_array())
        for (const auto& row : *it) if (row.is_object()) rows.push_back(&row);
    std::stable_sort(rows.begin(), rows.end(), [](const auto* a, const auto* b) {
        if (local(*a) != local(*b)) return local(*a);
        return hour(*a) < hour(*b);
    });
    return rows;
}
}

EventIndex::EventIndex(const std::filesystem::path& game, const std::filesystem::path& mods)
    : graph(scan_event_graph(game, mods)), library(scan_game_localisation(game, mods, &graph)) {}

json EventIndex::content(const std::string& id) const {
    const auto type = graph.window_types.find(id);
    json result = {{"id", id}, {"title", ""}, {"desc", ""}, {"options", json::array()},
                   {"window_type", type == graph.window_types.end() ? "country" : type->second}};
    if (const auto it = library.find(id); it != library.end()) {
        result["title"] = it->second.title;
        result["desc"] = it->second.description;
        for (const auto& option : it->second.options) result["options"].push_back(option.text);
    }
    return result;
}

json EventIndex::upcoming(const json& activity, const json& captured) const {
    auto result = json::array();
    std::set<std::string> seen;
    auto add = [&](const std::string& id, const char* source, const std::string& label,
                   const json& origin, bool scheduled = false) {
        if (id.empty() || id.rfind("ep_prank.", 0) == 0 || graph.hidden_events.count(id) ||
            !seen.insert(id).second) return;
        auto item = content(id);
        item["source"] = source;
        item["source_label"] = label;
        item["country_tag"] = text(origin, "country_tag");
        item["is_local_player"] = local(origin);
        item["fire_date"] = scheduled ? text(origin, "fire_date") : "";
        if (scheduled) {
            const auto type = text(origin, "window_type");
            if (type == "country" || type == "news") item["window_type"] = type;
        }
        result.push_back(std::move(item));
    };
    for (const auto* event : ordered(activity, "delayed_events")) {
        const auto date = text(*event, "fire_date");
        auto id = text(*event, "event_id");
        if (id.empty()) id = text(*event, "id");
        add(id, "delayed", date.empty() ? "即将触发" : "即将触发 · " + date, *event, true);
        if (result.size() == feed_limit) return result;
    }
    for (const auto* focus : ordered(activity, "active_focuses")) {
        const auto id = text(*focus, "focus_id");
        const auto links = graph.focus_events.find(id);
        if (links == graph.focus_events.end()) continue;
        const auto name = graph.focus_names.find(id);
        const auto label = "国策预告 · " + (name == graph.focus_names.end() ? id : name->second);
        for (const auto& child : links->second) {
            add(child, "focus", label, *focus);
            if (result.size() == feed_limit) return result;
        }
    }
    for (std::size_t i = 0; i < std::min<std::size_t>(5, captured.size()); ++i) {
        const auto& parent = captured[captured.size() - i - 1];
        const auto id = text(parent, "event_id");
        const auto links = graph.follow_ups.find(id);
        if (links == graph.follow_ups.end()) continue;
        auto title = text(parent, "title");
        if (title.empty()) title = text(content(id), "title");
        for (const auto& child : links->second) {
            add(child, "chain", "后续连锁 · 接 " + (title.empty() ? id : title), parent);
            if (result.size() == feed_limit) return result;
        }
    }
    return result;
}
}
