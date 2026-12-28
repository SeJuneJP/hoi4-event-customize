#pragma once

#include "game_abi.hpp"

#include <windows.h>

#include <array>
#include <cstdio>
#include <limits>
#include <string>

namespace ep::bridge {

template <typename T>
T game_field(const void* object, std::size_t offset) {
    if (!object) return {};
    T result{};
    const auto address = reinterpret_cast<std::uintptr_t>(object) + offset;
    if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address),
                           &result, sizeof(result), nullptr)) return {};
    return result;
}

inline constexpr std::int32_t game_epoch_hour = 5000 * 365 * 24;

// CDelayedEvent counts down relative hours, while the session clock is a CDate.
inline std::int32_t fire_hour(std::int32_t now, std::int32_t delay) {
    if (now < game_epoch_hour || delay <= 0 || delay > (std::numeric_limits<std::int32_t>::max)() - now)
        return 0;
    return now + delay;
}

inline std::string fire_date(std::int32_t hour) {
    if (hour < game_epoch_hour) return {};
    const auto days = (hour - game_epoch_hour) / 24;
    auto day = days % 365;
    constexpr std::array month_lengths{31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    std::size_t month = 0;
    while (day >= month_lengths[month]) day -= month_lengths[month++];
    char value[24]{};
    std::snprintf(value, sizeof(value), "%04d.%02d.%02d", days / 365, int(month + 1), day + 1);
    return value;
}

inline std::string game_id(const void* object, std::size_t offset) {
    if (!object) return {};
    const auto raw = game_field<GameString>(object, offset);
    if (!raw.size || raw.size > 256 || raw.capacity < 15 || raw.capacity < raw.size ||
        (raw.capacity > 15 && !raw.ptr)) return {};
    if (raw.capacity == 15) return std::string(raw.view());
    std::string owned(raw.size, '\0');
    if (!ReadProcessMemory(GetCurrentProcess(), raw.ptr, owned.data(), raw.size, nullptr)) return {};
    return owned;
}

// The game's country-tag text accessor indexes this GameString array by raw tag ID.
inline std::string country_tag(const void* player_state, std::int32_t actor_tag) {
    if (!player_state || actor_tag <= 0 || actor_tag >= game_field<std::int32_t>(player_state, 0x364)) return {};
    const auto* table = game_field<const GameString*>(player_state, 0x358);
    if (!table) return {};
    const auto raw = game_field<GameString>(table, sizeof(GameString) * std::size_t(actor_tag));
    if (raw.size != 3 || raw.capacity != 15) return {};
    for (const char ch : raw.view()) {
        if (!(ch >= 'A' && ch <= 'Z') && !(ch >= '0' && ch <= '9')) return {};
    }
    return std::string(raw.view());
}

} // namespace ep::bridge
