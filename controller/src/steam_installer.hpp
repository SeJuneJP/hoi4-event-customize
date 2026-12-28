#pragma once

#include <filesystem>
#include <string>

namespace prank {
struct InstallPaths {
    std::filesystem::path package;
    std::filesystem::path game;
    std::filesystem::path mods;
};

struct GameProcessInfo {
    bool running = false;
    unsigned long pid = 0;
};

GameProcessInfo detect_game_process();
std::filesystem::path detect_game();
std::filesystem::path detect_mod_directory();
bool is_game_directory(const std::filesystem::path& path);
bool bridge_installed(const InstallPaths& paths);
bool mod_installed(const InstallPaths& paths);
void install_bridge(const InstallPaths& paths);
void uninstall_bridge(const InstallPaths& paths);
void install_mod(const InstallPaths& paths);
void write_file_atomically(const std::filesystem::path& path, const std::string& contents);
}
