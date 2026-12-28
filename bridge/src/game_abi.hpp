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

    // Only for const inputs that are never mutated or destroyed by the game.
    // For non-SSO strings the caller must keep the original bytes alive.
    static GameString borrow(std::string_view value) {
        GameString result;
        result.size = value.size();
        if (value.size() > 15) {
            result.ptr = const_cast<char*>(value.data());
            result.capacity = value.size();
        } else if (!value.empty()) {
            std::memcpy(result.buffer, value.data(), value.size());
        }
        return result;
    }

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

struct EmptyTempVars {
    void* data = nullptr;
    std::int32_t capacity = 0;
    std::int32_t size = 0;
    void* allocator = nullptr;
};
static_assert(sizeof(EmptyTempVars) == 24 && offsetof(EmptyTempVars, size) == 12);

} // namespace ep::bridge
