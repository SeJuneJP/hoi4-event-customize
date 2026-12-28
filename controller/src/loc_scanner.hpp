#pragma once

#include <filesystem>
#include <istream>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace prank {
struct EventOption {
    std::string suffix;
    std::string text;
};

struct LocalEvent {
    std::string id;
    std::string title;
    std::string description;
    std::vector<EventOption> options;
};

using EventLibrary = std::map<std::string, LocalEvent>;
struct EventGraph;

void parse_localisation(std::istream& input, EventLibrary& library);
bool scan_localisation_file(const std::filesystem::path& path, EventLibrary& library);
EventLibrary scan_game_localisation(const std::filesystem::path& game,
                                    const std::filesystem::path& mods = {}, EventGraph* graph = nullptr);
std::vector<LocalEvent> search_localisation(const EventLibrary& library, std::string_view query,
                                             std::size_t limit);
}
