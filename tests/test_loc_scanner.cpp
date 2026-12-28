#include "loc_scanner.hpp"

#include <cstdlib>
#include <iostream>
#include <sstream>

using namespace prank;

static void check(bool success, const char* message) {
    if (!success) {
        std::cerr << message << '\n';
        std::exit(1);
    }
}

int main(int argc, char** argv) {
    EventLibrary library;
    std::istringstream fixture(
        "\xef\xbb\xbf" "l_simp_chinese:\r\n"
        " DEMO.1.t: \"\xe5\xbe\xb7\xe5\xa5\xa5\xe5\x90\x88\xe5\xb9\xb6\" # comment\r\n"
        " DEMO.1.d:0 \"A \\\"quoted\\\" line\\nplain # text\"\n"
        " DEMO.1.a:1 \"First\"\n"
        " DEMO.1.e: \"Fifth\"\n"
        " DEMO.1.picture: \"Ignore this\"\n"
        " DEMO.3.t: \"\xd0\x9c\xd0\x9e\xd0\x94\"\n"
        " DEMO.2.d: \"DEMO.1 is a mention\"\n");
    parse_localisation(fixture, library);
    auto matches = search_localisation(library, "demo.1", 1);
    check(matches.size() == 1 && matches[0].id == "DEMO.1", "exact ID outranks mention");
    check(matches[0].description == "A \"quoted\" line\nplain # text", "quoted values");
    check(matches[0].options.size() == 2 && matches[0].options.back().suffix == "e" &&
              matches[0].options.back().text == "Fifth",
          "preserve option suffixes and exclude other keys");
    check(search_localisation(library, "FIRST", 2).size() == 1, "case insensitive option search");
    check(search_localisation(library, "\xd0\xbc\xd0\xbe\xd0\xb4", 2).size() == 1, "UTF-8 Cyrillic case folding");
    check(search_localisation(library, "missing", 2).empty(), "no matches");
    std::istringstream alternate(
        " DEMO.4.title:0 \"Story\"\n"
        " DEMO.4.desc: \"Full story\"\n"
        " DEMO.4.a: \"OK\"\n");
    parse_localisation(alternate, library);
    check(library.at("DEMO.4").title == "Story" && library.at("DEMO.4").description == "Full story",
          "long title and description suffixes");

    if (argc == 2) {
        library.clear();
        check(scan_localisation_file(std::filesystem::u8path(argv[1]), library), "real file readable");
        for (const auto& [query, id] : {
                 std::pair{"\xe5\xbe\xb7\xe5\xa5\xa5\xe5\x90\x88\xe5\xb9\xb6", "germany.4"},
                 std::pair{"\xe8\x8e\xab\xe6\xb4\x9b\xe6\x89\x98\xe5\xa4\xab", "germany.11"}}) {
            const auto rows = search_localisation(library, query, 30);
            bool found = false;
            for (const auto& row : rows) {
                if (row.id != id) continue;
                found = row.title.find(query) != std::string::npos &&
                        !row.description.empty() && !row.options.empty();
                std::cout << row.id << " " << row.title << ": " << row.description.size()
                          << " description bytes, " << row.options.size() << " options\n";
            }
            check(found, "expected real event title, description and options");
        }
    }
}
