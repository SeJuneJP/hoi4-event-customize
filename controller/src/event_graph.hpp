#pragma once

#include <filesystem>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace prank {

struct EventTextKeys {
    std::vector<std::string> titles;
    std::vector<std::string> descriptions;
    std::vector<std::string> options;
};

struct EventGraph {
    std::unordered_map<std::string, std::vector<std::string>> focus_events;
    std::unordered_map<std::string, std::vector<std::string>> follow_ups;
    std::unordered_map<std::string, std::string> window_types;
    std::unordered_map<std::string, std::string> focus_names; // Populated by scan_game_localisation.
    std::unordered_map<std::string, EventTextKeys> text_keys;
    std::unordered_set<std::string> hidden_events;
};

EventGraph scan_event_graph(const std::filesystem::path& game, const std::filesystem::path& mods = {});

}
