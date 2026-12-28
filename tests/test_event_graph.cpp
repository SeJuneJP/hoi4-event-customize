#include "event_graph.hpp"
#include "loc_scanner.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>

namespace fs = std::filesystem;
using namespace prank;
using Clock = std::chrono::steady_clock;
using IDs = std::vector<std::string>;

static void check(bool ok, const char* message) {
    if (!ok) {
        std::cerr << message << '\n';
        std::exit(1);
    }
}

static void write(const fs::path& path, const char* data) {
    fs::create_directories(path.parent_path());
    std::ofstream file(path, std::ios::binary);
    check(static_cast<bool>(file << data), "write test fixture");
}

static void fixtures() {
    const auto root = fs::temp_directory_path() / ("prank-graph-" + std::to_string(Clock::now().time_since_epoch().count()));
    check(fs::create_directory(root), "create temporary directory");
    const auto game = root / "game", mods = root / "mods";
    write(game / "common/national_focus/fixture.txt", R"(
        focus_tree = {
            focus = {
                id = FOO_start
                select_effect = { country_event = nope.1 }
                completion_reward = {
                    # country_event = ignored.3 }
                    log = "escaped \" } # country_event = ignored.4"
                    if = { limit = { always = yes } GER = { country_event={days=1 id="foo.1"} } }
                    news_event = foo.2
                    country_event=foo.1
                }
            }
            focus = { id = FOO_empty }
        }
        shared_focus = { completion_reward = { country_event = foo.3 } id = shared }
    )");
    write(game / "events/fixture.txt", "\xef\xbb\xbf" R"(
        country_event={
            id=foo.1
            title = custom_title
            desc = { trigger = { always = yes } text = foo.1.desc }
            trigger = { country_event = nope.2 }
            immediate = { hidden_effect = { news_event = { id = foo.2 days = 8 } } }
            option = { name = shared_ok if = { country_event = foo.3 } }
            option = { name = foo.1.a news_event = foo.2 }
            after = { country_event = nope.3 }
        }
        news_event = { id = foo.2 }
        country_event = { id = foo.3 title = custom_title
            option = { name = missing_key }
            option = { name = shared_ok }
        }
    )");
    write(mods / "local/events/mod.txt", "news_event={id=foo.1 option={country_event=mod.1}}");
    write(mods / "local/common/national_focus/mod.txt", "focus={id=FOO_start completion_reward={news_event=mod.2}}");
    auto graph = scan_event_graph(game);
    check(graph.focus_events.count("FOO_start") && graph.focus_events.at("FOO_start") == IDs{"foo.1", "foo.2"},
          "only completion rewards, in order, no comments, strings or duplicate IDs");
    check(graph.focus_events.at("shared") == IDs{"foo.3"}, "shared focus with trailing ID");
    check(graph.follow_ups.at("foo.1") == IDs{"foo.2", "foo.3"}, "only immediate and option effects");
    check(graph.window_types.at("foo.1") == "country" && graph.window_types.at("foo.2") == "news" &&
          graph.window_types.at("foo.3") == "country", "types from definitions and references");
    auto modified = scan_event_graph(game, mods);
    check(modified.follow_ups.at("foo.1") == IDs{"mod.1"} && modified.window_types.at("foo.1") == "news" &&
          modified.focus_events.at("FOO_start") == IDs{"mod.2"}, "local mods override base definitions when enabled");
    write(game / "localisation/simp_chinese/misc.yml", R"(l_simp_chinese:
        FOO_start: "Start"
        custom_title: "Official name"
        foo.1.desc:0 "Description"
        shared_ok: "Accept"
        foo.1.a: "Decline"
        foo.1.b: "Unused translation"
        non_event.desc: "An unrelated tooltip"
    )");
    const auto library = scan_game_localisation(game, {}, &graph);
    check(graph.focus_names.at("FOO_start") == "Start", "look up focus names in non-event files");
    const auto& entry = library.at("foo.1");
    check(entry.title == "Official name" && entry.description == "Description", "script-specific title and text keys");
    check(entry.options.size() == 2 && entry.options.front().text == "Accept" &&
          entry.options.back().text == "Decline", "script button order and generic keys, no unused buttons");
    check(!library.count("non_event"), "non-event tooltip must not become searchable");
    const auto& partial = library.at("foo.3").options;
    check(partial.size() == 2 && partial[0].text.empty() && partial[1].text == "Accept",
          "untranslated options must not shift later button indices");
    write(mods / "local/localisation/simp_chinese/mod.yml", "FOO_start: \"Mod start\"\ncustom_title: \"Updated\"\n");
    const auto mod_library = scan_game_localisation(game, mods, &graph);
    check(graph.focus_names.at("FOO_start") == "Mod start" && mod_library.at("foo.1").title == "Updated",
          "mod localisation keys override both focus and event labels");
    fs::remove_all(root);
}

static void reference(const fs::path& game) {
    const auto start = Clock::now();
    auto graph = scan_event_graph(game);
    const auto scanned = Clock::now();
    const auto library = scan_game_localisation(game, {}, &graph);
    const auto finished = Clock::now();
    std::cout << graph.focus_events.size() << " focuses with events, " << graph.follow_ups.size()
              << " chains, " << graph.window_types.size() << " types; graph "
              << std::chrono::duration<double, std::milli>(scanned - start).count() << " ms, localisation "
              << std::chrono::duration<double, std::milli>(finished - scanned).count() << " ms\n";
    const auto& events = graph.focus_events.at("GER_anschluss");
    check(std::find(events.begin(), events.end(), "germany.28") != events.end() &&
          std::find(events.begin(), events.end(), "AUS_political_events.77") == events.end(),
          "Anschluss completion versus select effects");
    check(graph.follow_ups.at("mtg_germany.1") == IDs{"mtg_germany.2", "mtg_germany.3"}, "real event chain");
    check(graph.focus_names.at("GER_anschluss") == u8"\u5fb7\u5965\u5408\u5e76", "real focus name");
    check(!library.at("germany_mefo_bills.1").description.empty(), "real .desc key");
    check(library.at("mtg_germany.2").options.at(0).text == u8"\u597d\u6781\u4e86\u3002", "real shared option");
}

int main(int argc, char** argv) {
    fixtures();
    if (argc == 2) reference(fs::u8path(argv[1]));
}
