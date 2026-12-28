#pragma once

#include "event_graph.hpp"
#include "loc_scanner.hpp"

#include <json.hpp>

namespace prank {
struct EventIndex {
    EventGraph graph;
    EventLibrary library;

    EventIndex(const std::filesystem::path& game, const std::filesystem::path& mods);
    nlohmann::json content(const std::string& id) const;
    nlohmann::json upcoming(const nlohmann::json& activity, const nlohmann::json& captured) const;
};
}
