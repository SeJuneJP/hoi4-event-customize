#include "event_graph.hpp"

#include <algorithm>
#include <fstream>
#include <future>
#include <string_view>

namespace fs = std::filesystem;

namespace prank {
namespace {
using View = std::string_view;
using IDs = std::vector<std::string>;

View event_type(View key) {
    if (key == "country_event") return "country";
    if (key == "news_event") return "news";
    return {};
}

enum class Block { other, definition, effect, option, reference, title, description, name };
struct Scope {
    Block block;
    View type;
};

struct Definition {
    View id;
    IDs children;
    EventTextKeys keys;
    bool hidden = false;
};

void parse_script(View text, bool focuses, EventGraph& graph) {
    // All views refer to the current file. Only copy fields retained in the graph.
    Definition current;
    std::vector<Scope> stack{{Block::other, {}}};
    auto add_child = [&](View id, View type) {
        if (id.empty() || id.find('.') == View::npos) return;
        auto& children = current.children;
        if (std::find(children.begin(), children.end(), id) != children.end()) return;
        children.emplace_back(id);
        graph.window_types.try_emplace(children.back(), type);
    };
    auto finish = [&](View type) {
        if (current.id.empty()) return;
        const std::string id(current.id);
        auto& links = focuses ? graph.focus_events : graph.follow_ups;
        if (current.children.empty()) links.erase(id);
        else links[id] = std::move(current.children);
        if (!focuses) {
            if (current.hidden) graph.hidden_events.insert(id);
            else graph.hidden_events.erase(id);
            graph.window_types[id] = type;
            graph.text_keys[id] = std::move(current.keys);
        }
    };

    View key;
    bool assigned = false;
    if (text.substr(0, 3) == "\xef\xbb\xbf") text.remove_prefix(3);
    const char* p = text.data();
    const char* end = p + text.size();
    while (p < end) {
        const char c = *p++;
        if (static_cast<unsigned char>(c) <= ' ') continue;
        if (c == '#') {
            while (p < end && *p != '\n') ++p;
            continue;
        }
        if (c == '=') { assigned = true; continue; }
        const auto scope = stack.back();
        if (c == '{') {
            Scope next{Block::other, {}};
            if (!assigned) key = {};
            if (scope.block == Block::other) {
                if (focuses ? (key == "focus" || key == "shared_focus")
                            : (stack.size() == 1 && !event_type(key).empty())) {
                    current = {};
                    next = {Block::definition, event_type(key)};
                }
            } else if (scope.block == Block::definition) {
                if (focuses) {
                    if (key == "completion_reward") next.block = Block::effect;
                } else if (key == "immediate") next.block = Block::effect;
                else if (key == "option") {
                    next.block = Block::option;
                    current.keys.options.emplace_back();
                }
                else if (key == "title") next.block = Block::title;
                else if (key == "desc") next.block = Block::description;
            } else if (scope.block == Block::effect || scope.block == Block::option) {
                if (const auto type = event_type(key); !type.empty()) next = {Block::reference, type};
                else if (scope.block == Block::option && key == "name") next.block = Block::name;
                else if (key != "effect_tooltip") next.block = Block::effect;
            }
            stack.push_back(next);
            assigned = false;
            continue;
        }
        if (c == '}') {
            if (scope.block == Block::definition) finish(scope.type);
            if (stack.size() > 1) stack.pop_back();
            assigned = false;
            continue;
        }
        View token;
        if (c == '"') {
            const auto start = p;
            while (p < end && *p != '"') {
                if (*p == '\\' && p + 1 < end) ++p;
                ++p;
            }
            token = View(start, p - start);
            if (p < end) ++p;
        } else {
            const auto start = p - 1;
            while (p < end && static_cast<unsigned char>(*p) > ' ' && *p != '=' &&
                   *p != '{' && *p != '}' && *p != '#' && *p != '"') ++p;
            token = View(start, p - start);
        }
        if (!assigned) { key = token; continue; }
        assigned = false;
        if (scope.block == Block::definition) {
            if (key == "id") current.id = token;
            else if (!focuses && key == "hidden") current.hidden = token == "yes";
            else if (!focuses && key == "title") current.keys.titles.emplace_back(token);
            else if (!focuses && key == "desc") current.keys.descriptions.emplace_back(token);
        } else if (scope.block == Block::reference && key == "id") add_child(token, scope.type);
        else if (scope.block == Block::effect || scope.block == Block::option) {
            if (const auto type = event_type(key); !type.empty()) add_child(token, type);
            else if (scope.block == Block::option && key == "name") current.keys.options.back() = token;
        } else if (key == "text") {
            if (scope.block == Block::title) current.keys.titles.emplace_back(token);
            else if (scope.block == Block::description) current.keys.descriptions.emplace_back(token);
            else if (scope.block == Block::name && current.keys.options.back().empty())
                current.keys.options.back() = token;
        }
    }
}

std::vector<fs::path> paths(const fs::path& directory, bool folders) {
    std::vector<fs::path> result;
    std::error_code ec;
    for (fs::directory_iterator it(directory, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->is_symlink(ec)) continue;
        if (folders ? it->is_directory(ec) : it->path().extension() == ".txt" && it->is_regular_file(ec))
            result.push_back(it->path());
    }
    std::sort(result.begin(), result.end());
    return result;
}

EventGraph scan_scripts(const std::vector<fs::path>& roots, bool focuses) {
    EventGraph graph;
    std::string buffer;
    for (const auto& root : roots) {
        for (const auto& file : paths(root / (focuses ? "common/national_focus" : "events"), false)) {
            std::ifstream input(file, std::ios::binary | std::ios::ate);
            const auto size = input.tellg();
            if (size <= 0) continue;
            buffer.resize(static_cast<std::size_t>(size));
            if (input.seekg(0).read(buffer.data(), size)) parse_script(buffer, focuses, graph);
        }
    }
    return graph;
}
}

EventGraph scan_event_graph(const fs::path& game, const fs::path& mods) {
    auto roots = mods.empty() ? std::vector<fs::path>{} : paths(mods, true);
    if (!game.empty()) roots.insert(roots.begin(), game);
    if (roots.empty()) return {};
    // Keep mod precedence deterministic within each pass. Definitions override inferred types.
    auto focuses = std::async([&roots] { return scan_scripts(roots, true); });
    auto graph = scan_scripts(roots, false);
    auto focus_graph = focuses.get();
    graph.focus_events = std::move(focus_graph.focus_events);
    graph.window_types.merge(focus_graph.window_types);
    return graph;
}
}
