#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>

namespace ep::bridge {

struct GameString {
    union {
        char buffer[16]{};
        char* ptr;
    };
    std::size_t size = 0;
    std::size_t capacity = 15;

    std::string_view view() const {
        if (size > capacity || size > 1024 * 1024 || (capacity > 15 && !ptr)) return {};
        return {capacity <= 15 ? buffer : ptr, size};
    }

    bool assign(std::string_view value, void* (*allocate)(std::size_t)) {
        if (value.size() > 4094) return false;
        auto* dest = buffer;
        if (value.size() > 15) {
            dest = static_cast<char*>(allocate(value.size() + 1));
            if (!dest) return false;
            ptr = dest;
            capacity = value.size();
        }
        size = value.size();
        if (size) std::memcpy(dest, value.data(), size);
        dest[size] = '\0';
        return true;
    }
};
static_assert(sizeof(GameString) == 32 && offsetof(GameString, size) == 16);

struct ButtonCommand {
    std::uintptr_t vtable;
    std::uint32_t flag = 0;
    std::int32_t sender = -1;
    std::uint64_t reserved = 0;
    std::uint32_t player = 0xffff;
    std::uint32_t extra[3]{};
    std::uint32_t country = 0;
    std::uint32_t button = 0;
    std::uint32_t gui = 0;
    std::uint32_t padding = 0;
};
static_assert(sizeof(ButtonCommand) == 0x38 && offsetof(ButtonCommand, country) == 0x28 &&
              offsetof(ButtonCommand, button) == 0x2c && offsetof(ButtonCommand, gui) == 0x30);

} // namespace ep::bridge
