#include "loc_scanner.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <fstream>
#include <utility>

namespace fs = std::filesystem;

namespace prank {
namespace {
std::string_view trimmed(std::string_view text) {
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == text.npos) return {};
    return text.substr(first, text.find_last_not_of(" \t\r\n") + 1 - first);
}

std::string folded(std::string_view text) {
    if (text.empty()) return {};
    if (std::all_of(text.begin(), text.end(), [](unsigned char c) { return c < 128; })) {
        std::string result(text);
        for (auto& c : result) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        return result;
    }
    std::wstring wide(text.size(), L'\0');
    const int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                                         static_cast<int>(text.size()), wide.data(), static_cast<int>(wide.size()));
    if (!size) return std::string(text);
    std::wstring lower(size * 2, L'\0');
    const int mapped = LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, wide.data(), size,
                                     lower.data(), static_cast<int>(lower.size()), nullptr, nullptr, 0);
    if (!mapped) return std::string(text);
    std::string result(mapped * 3, '\0');
    const int bytes = WideCharToMultiByte(CP_UTF8, 0, lower.data(), mapped, result.data(),
                                          static_cast<int>(result.size()), nullptr, nullptr);
    if (!bytes) return std::string(text);
    result.resize(bytes);
    return result;
}

int rank(const LocalEvent& event, std::string_view query) {
    if (query.empty()) return 0;
    const auto id = folded(event.id);
    const auto title = folded(event.title);
    if (id == query || title == query) return 0;
    if (title.find(query) != title.npos) return 1;
    if (id.find(query) != id.npos) return 2;
    for (const auto& option : event.options)
        if (folded(option.text).find(query) != std::string::npos) return 3;
    return folded(event.description).find(query) != std::string::npos ? 4 : -1;
}

void scan_tree(const fs::path& directory, EventLibrary& library, bool only_events) {
    std::error_code error;
    std::vector<fs::path> files;
    for (fs::recursive_directory_iterator it(directory, fs::directory_options::skip_permission_denied, error), end;
         !error && it != end; it.increment(error)) {
        const auto path = it->path();
        if (path.extension() == ".yml" && it->is_regular_file(error) &&
            (!only_events || folded(path.filename().u8string()).find("event") != std::string::npos))
            files.push_back(path);
        error.clear();
    }
    std::sort(files.begin(), files.end());
    for (const auto& file : files) scan_localisation_file(file, library);
}
}

void parse_localisation(std::istream& input, EventLibrary& library) {
    std::string buffer;
    bool first = true;
    while (std::getline(input, buffer)) {
        std::string_view line(buffer);
        if (first && line.substr(0, 3) == "\xef\xbb\xbf") line.remove_prefix(3);
        first = false;
        line = trimmed(line);
        if (line.empty() || line.front() == '#') continue;
        const auto colon = line.find(':');
        if (colon == line.npos) continue;
        const auto key = trimmed(line.substr(0, colon));
        const auto dot = key.rfind('.');
        if (dot == key.npos || dot == 0 || dot + 2 != key.size()) continue;
        const char suffix = key.back();
        if (suffix != 't' && (suffix < 'a' || suffix > 'z')) continue;

        auto rest = trimmed(line.substr(colon + 1));
        while (!rest.empty() && rest.front() >= '0' && rest.front() <= '9') rest.remove_prefix(1);
        rest = trimmed(rest);
        if (rest.empty() || rest.front() != '"') continue;
        std::string text;
        bool closed = false;
        for (std::size_t i = 1; i < rest.size(); ++i) {
            const auto c = rest[i];
            if (c == '"') { closed = true; break; }
            if (c != '\\' || i + 1 == rest.size()) { text += c; continue; }
            switch (rest[++i]) {
            case '\\': case '"': text += rest[i]; break;
            case 'n': text += '\n'; break;
            case 'r': text += '\r'; break;
            case 't': text += '\t'; break;
            default: text += '\\'; text += rest[i]; break;
            }
        }
        if (!closed) continue;
        const std::string id(key.substr(0, dot));
        auto& entry = library[id];
        entry.id = id;
        if (suffix == 't') entry.title = std::move(text);
        else if (suffix == 'd') entry.description = std::move(text);
        else {
            const std::string label(1, suffix);
            auto it = std::lower_bound(entry.options.begin(), entry.options.end(), label,
                                       [](const auto& item, const auto& value) { return item.suffix < value; });
            if (it != entry.options.end() && it->suffix == label) it->text = std::move(text);
            else entry.options.insert(it, EventOption{label, std::move(text)});
        }
    }
}

bool scan_localisation_file(const fs::path& path, EventLibrary& library) {
    std::ifstream input(path, std::ios::binary);
    if (!input) return false;
    parse_localisation(input, library);
    return !input.bad();
}

EventLibrary scan_game_localisation(const fs::path& game, const fs::path& mods) {
    EventLibrary library;
    if (!game.empty()) scan_tree(game / "localisation" / "simp_chinese", library, true);
    if (!mods.empty()) {
        std::error_code error;
        std::vector<fs::path> folders;
        for (fs::directory_iterator it(mods, error), end; !error && it != end; it.increment(error))
            if (it->is_directory() && !it->is_symlink()) folders.push_back(it->path());
        std::sort(folders.begin(), folders.end());
        for (const auto& mod : folders) scan_tree(mod / "localisation" / "simp_chinese", library, false);
    }
    return library;
}

std::vector<LocalEvent> search_localisation(const EventLibrary& library, std::string_view query,
                                             std::size_t limit) {
    const auto key = folded(trimmed(query));
    std::vector<std::pair<int, const LocalEvent*>> hits;
    for (const auto& [id, event] : library) {
        if (event.title.empty() && event.description.empty()) continue;
        const auto score = rank(event, key);
        if (score >= 0) hits.emplace_back(score, &event);
    }
    const auto n = std::min(hits.size(), limit);
    std::partial_sort(hits.begin(), hits.begin() + n, hits.end(), [](auto a, auto b) {
        if (a.first != b.first) return a.first < b.first;
        return a.second->id < b.second->id;
    });
    std::vector<LocalEvent> result;
    result.reserve(n);
    for (std::size_t i = 0; i < n; ++i) result.push_back(*hits[i].second);
    return result;
}
}
