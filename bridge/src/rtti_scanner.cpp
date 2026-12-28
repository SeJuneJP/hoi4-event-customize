#include "rtti_scanner.hpp"
#include "bridge_state.hpp"

#include <windows.h>

#include <cstring>

namespace ep::bridge {
namespace {

using Addr = std::uintptr_t;
using Rva = std::uint32_t;
using G = GameImage;
using namespace std::string_view_literals;

struct Range {
    Rva start{}, end{};
    bool has(Rva pos, std::size_t count = 1) const {
        return pos >= start && pos < end && count <= end - pos;
    }
};

struct Image {
    const unsigned char* base;
    Addr preferred;
    Range code{}, constants{}, data{};

    template <typename T>
    T read(Rva pos) const {
        T value;
        std::memcpy(&value, base + pos, sizeof(value));
        return value;
    }

    Rva pointer(Rva pos) const {
        if (!constants.has(pos, sizeof(Addr))) return 0;
        const auto raw = read<Addr>(pos);
        for (auto image : {reinterpret_cast<Addr>(base), preferred})
            if (raw >= image && raw - image <= data.end) return static_cast<Rva>(raw - image);
        return 0;
    }

    Rva relative(Rva end) const { return end + read<std::int32_t>(end - 4); }

    bool bytes(Rva pos, std::string_view expected) const {
        return code.has(pos, expected.size()) && !std::memcmp(base + pos, expected.data(), expected.size());
    }

    Rva call_target(Rva pos) const {
        if (!code.has(pos, 5) || base[pos] != 0xe8) return 0;
        const auto target = relative(pos + 5);
        return code.has(target) ? target : 0;
    }

    Rva unique(Range range, std::string_view pattern) const {
        Rva result = 0;
        for (auto pos = range.start; range.has(pos, pattern.size()); ++pos) {
            if (base[pos] != static_cast<unsigned char>(pattern[0]) ||
                std::memcmp(base + pos, pattern.data(), pattern.size())) continue;
            if (result) return 0;
            result = pos;
        }
        return result;
    }

    Rva vtable(std::string_view type) const {
        const auto name = unique(data, type);
        if (!name || name < data.start + 16) return 0;
        // MSVC x64 CompleteObjectLocator: primary base, type descriptor and self RVAs.
        for (Rva col = constants.start; constants.has(col, 24); col += 4) {
            if (read<Rva>(col) != 1 || read<Rva>(col + 4) || read<Rva>(col + 12) != name - 16 ||
                read<Rva>(col + 20) != col) continue;
            for (Rva ref = constants.start; constants.has(ref, 16); ref += 8)
                if (pointer(ref) == col && code.has(pointer(ref + 8))) return ref + 8;
        }
        return 0;
    }

    Rva text_call(Range area, std::string_view key, Rva target) const {
        Rva result = 0;
        for (Rva pos = area.start; area.has(pos, 7); ++pos) {
            if ((base[pos] & 0xf8) != 0x48 || base[pos + 1] != 0x8d || (base[pos + 2] & 0xc7) != 5) continue;
            const auto literal = relative(pos + 7);
            if (!constants.has(literal, key.size() + 1) || base[literal + key.size()] ||
                std::memcmp(base + literal, key.data(), key.size())) continue;
            for (Rva call = pos + 7; call < pos + 160 && area.has(call, 5); ++call) {
                if (base[call] != 0xe8 || relative(call + 5) != target) continue;
                if (result && result != call + 5) return 0;
                result = call + 5;
                break;
            }
        }
        return result;
    }
};

constexpr std::array<Rva, G::Count> known{
    0x25aa6fc, 0x25aa738, 0x33ee490, 0x33ee488, 0x33ee030,
    0x22ce230, 0x2ad14f8, 0x15dd190, 0x12cf6f0, 0x12cd5a0, 0x2351d90, 0x21365b0,
    0x12cf9a1, 0x12d054c, 0x12cd8fd, 0x228e830,
    0x2a1fe30, 0x11d4c80, 0xb07de0, 0x33ede28, 0xb0ea80, 0xb0e960, 0x57d580, 0x583010, 0x57dc90,
    0x2870398, 0x1212e40, 0x7180b0, 0x2a1f3b8, 0x75adb0, 0x2f42f0,
};
constexpr std::array names{
    "operator new", "operator delete", "g_pGameApp", "g_pGameApp2",
    "player state", "PostCommand", "CExecuteButtonCommand vtable", "SelectOption", "Setup", "Destroy",
    "SetText", "PumpEvents", "Title", "Description", "Name", "ResolveDefinition",
    "CExecuteScriptedWindowEffect vtable", "ScriptedEffectCtor", "GetScriptedWindowDatabase",
    "g_pScriptedWindowDatabase", "FindScriptedWindowTemplate", "FindScriptedEffect",
    "ScopeCtor", "ScopeSetCountry", "ScopeDtor",
    "CDelayedEvent vtable", "DelayedEventCtor", "DelayedEventDtor",
    "CSetNationalFocusCommand vtable", "SetCurrentFocus", "AssignCurrentFocus",
};
static_assert(names.size() == G::Count);

constexpr auto setup_sig = "\x48\x8b\xc4\x55\x53\x56\x57\x41\x54\x41\x55\x41\x56\x41\x57\x48\x8d\xa8\x78\xfe\xff\xff"sv;
constexpr auto text_sig = "\x48\x89\x5c\x24\x08\x48\x89\x74\x24\x18\x48\x89\x54\x24\x10\x57\x48\x83\xec\x20\x48\x8b\xf2\x48\x8b\xf9\x48\x81\xc1\x10\x01\x00\x00"sv;
constexpr auto pump_sig = "\x48\x89\x5c\x24\x20\x55\x56\x57\x48\x83\xec\x60\xff\x15"sv;
constexpr auto session_sig = "\x48\x8b\x01\xff\x90\x88\x00\x00\x00\x48\x8b\xd8\xb9\x38\x00\x00\x00\xe8"sv;

bool scripted_ctor(const Image& image, Rva start, Rva vtable) {
    // The in-place constructor stores this vtable and copies both input strings
    // with the same helper. The allocating factory also references the vtable.
    return image.code.has(start, 0xb0) &&
        image.bytes(start, "\x48\x89\x5c\x24\x18\x48\x89\x4c\x24\x08\x55\x56\x57"sv) &&
        image.bytes(start + 0x47, "\x48\x8d\x05"sv) && image.relative(start + 0x4e) == vtable &&
        image.bytes(start + 0x4e, "\x48\x89\x01\x48\x8d\x59\x28"sv) &&
        image.bytes(start + 0x97, "\x49\x8d\x4d\x58\x48\x8b\xd7"sv) &&
        image.bytes(start + 0xa4, "\x49\x8d\x4d\x78\x48\x8b\xd6"sv) &&
        image.call_target(start + 0x9e) &&
        image.call_target(start + 0x9e) == image.call_target(start + 0xab);
}

bool delayed_ctor(const Image& image, Rva start, Rva vtable) {
    return image.code.has(start, 0x7b) &&
        image.bytes(start, "\x48\x89\x5c\x24\x10\x48\x89\x74\x24\x18"sv) &&
        image.bytes(start + 0x23, "\x48\x8d\x05"sv) && image.relative(start + 0x2a) == vtable &&
        image.bytes(start + 0x2a, "\x48\x89\x01\x48\x89\x51\x08\x49\x8b\xd1"sv) &&
        image.bytes(start + 0x3e, "\x8b\x07\x41\x89\x86\xc0\x00\x00\x00\x8b\x44\x24\x50"
                                  "\x41\x89\x86\xc4\x00\x00\x00"sv);
}

bool resolve_upcoming_calls(const Image& image, std::array<Rva, G::Count>& r) {
    const auto delayed = r[G::DelayedEventVtable];
    const auto command = r[G::SetNationalFocusCommandVtable];
    if (!image.constants.has(delayed, 0x18) || !image.constants.has(command, 0xb8)) return false;
    const auto dtor = image.pointer(delayed);
    if (!image.bytes(dtor, "\x48\x89\x5c\x24\x08\x57\x48\x83\xec\x20\x48\x8b\xf9\x8b\xda\x48\x83\xc1\x10"sv) ||
        image.call_target(dtor + 0x13) != r[G::ScopeDtor] ||
        !image.bytes(dtor + 0x18, "\xf6\xc3\x01\x74\x0d\xba\xc8\x00\x00\x00"sv) ||
        image.call_target(dtor + 0x25) != r[G::Release]) return false;
    r[G::DelayedEventDtor] = dtor;

    // Execute tail-jumps to CCountry::SetCurrentFocus. The command writer
    // serializes the same pointer's +0x18 string. The inner assignment also
    // handles completion/cancellation paths that bypass the command entirely.
    const auto execute = image.pointer(command + 0x50);
    const auto write = image.pointer(command + 0xb0);
    if (!image.code.has(execute, 0x23) || !image.bytes(execute + 9, "\x48\x83\xc1\x28\xe8"sv) ||
        !image.bytes(execute + 0x12, "\x48\x8b\x53\x30\x48\x8b\xc8\x48\x83\xc4\x20\x5b\xe9"sv) ||
        !image.bytes(write + 0x2c, "\x4c\x8b\x43\x30\x45\x33\xc9\x49\x83\xc0\x18"sv)) return false;
    const auto set = image.relative(execute + 0x23);
    if (!image.bytes(set, "\x4c\x8b\xdc\x49\x89\x5b\x18\x55\x56\x57"sv) ||
        !image.bytes(set + 0xd5, "\x48\x8b\xd6\x48\x8b\x8b\x80\x13\x00\x00"sv) ||
        !image.bytes(set + 0xed, "\x4c\x8d\x43\x08"sv)) return false;
    r[G::SetCurrentFocus] = set;
    const auto assign = image.call_target(set + 0xdf);
    if (!image.bytes(assign, "\x48\x89\x5c\x24\x18\x55\x56\x57"sv) ||
        !image.bytes(assign + 0x1c, "\x48\x8b\xf1\x48\x89\x51\x10"sv) ||
        !image.bytes(assign + 0x5d, "\x48\x8b\x4e\x08"sv)) return false;
    r[G::AssignCurrentFocus] = assign;
    return true;
}

bool resolve_scripted_calls(const Image& image, std::array<Rva, G::Count>& r) {
    // Execute is slot 10 on both commands. Check the argument setup before
    // following each call; the old button class is only a source of scope helpers.
    const auto execute = image.pointer(r[G::ScriptedEffectVtable] + 0x50);
    const auto button = image.pointer(r[G::ButtonVtable] + 0x50);
    if (!image.code.has(execute, 0x107) || !image.code.has(button, 0xab) ||
        !image.bytes(execute + 0x20, "\x49\x8d\x56\x78\x48\x8b\xc8"sv) ||
        !image.bytes(execute + 0xfb, "\x49\x8d\x56\x58\x49\x8b\xcf"sv) ||
        !image.bytes(button + 0x15, "\x48\x8d\x4c\x24\x20"sv) ||
        !image.bytes(button + 0x20, "\x41\xb0\x01\x48\x8d\x57\x28\x48\x8d\x4c\x24\x20"sv) ||
        !image.bytes(button + 0xa1, "\x48\x8d\x4c\x24\x20"sv)) return false;
    const auto db = image.call_target(execute + 0x1b);
    if (!image.code.has(db, 0x12) || !image.bytes(db, "\x48\x83\xec\x38\x80\x3d"sv) ||
        !image.bytes(db + 0xb, "\x48\x8b\x05"sv)) return false;
    r[G::GetScriptedWindowDatabase] = db;
    r[G::ScriptedWindowDatabase] = image.relative(db + 0x12);
    r[G::FindScriptedWindowTemplate] = image.call_target(execute + 0x27);
    r[G::FindScriptedEffect] = image.call_target(execute + 0x102);
    r[G::ScopeCtor] = image.call_target(button + 0x1a);
    r[G::ScopeSetCountry] = image.call_target(button + 0x2c);
    r[G::ScopeDtor] = image.call_target(button + 0xa6);
    return image.bytes(r[G::FindScriptedWindowTemplate], "\x48\x89\x5c\x24\x10\x48\x89\x6c\x24\x18"sv) &&
        image.bytes(r[G::FindScriptedEffect], "\x40\x53\x41\x57\x48\x83\xec\x28\x8b\x42\x10"sv) &&
        image.bytes(r[G::ScopeCtor], "\x33\xd2\x48\x8d\x05"sv) &&
        image.bytes(r[G::ScopeSetCountry], "\x48\x89\x5c\x24\x08\x57\x48\x83\xec\x20\x48\x8b\xfa"sv) &&
        image.bytes(r[G::ScopeDtor], "\x40\x53\x48\x83\xec\x20\x48\x8d\x05"sv) &&
        image.code.has(r[G::ScopeCtor], 9) && image.code.has(r[G::ScopeDtor], 13) &&
        image.relative(r[G::ScopeCtor] + 9) == image.relative(r[G::ScopeDtor] + 13);
}

bool valid(const Image& image, const std::array<Rva, G::Count>& r) {
    for (auto i : {G::ScriptedWindowDatabase, G::GameApp, G::PlayerApp, G::PlayerState})
        if (!image.data.has(r[i], 8)) return false;
    for (auto i : {G::ButtonVtable, G::ScriptedEffectVtable})
        if (!image.constants.has(r[i], 0x58) || !image.code.has(image.pointer(r[i]))) return false;
    auto linked = r;
    if (!resolve_scripted_calls(image, linked) || !resolve_upcoming_calls(image, linked) || linked != r ||
        !delayed_ctor(image, r[G::DelayedEventCtor], r[G::DelayedEventVtable]) ||
        !scripted_ctor(image, r[G::ScriptedEffectCtor], r[G::ScriptedEffectVtable])) return false;
    for (auto i : {G::TitleReturn, G::DescReturn, G::OptionReturn}) {
        if (!image.code.has(r[i] - 5, 5) || image.base[r[i] - 5] != 0xe8 || image.relative(r[i]) != r[G::SetText])
            return false;
    }
    return image.bytes(r[G::Setup], setup_sig) && image.bytes(r[G::SetText], text_sig) &&
        image.bytes(r[G::Pump], pump_sig) &&
        image.bytes(r[G::ResolveDefinition], "\x48\x83\xec\x28\x8b\x01\x3d"sv) &&
        image.code.has(r[G::SelectOption], 0x44) && image.base[r[G::SelectOption] + 0x3f] == 0xe8 &&
        image.relative(r[G::SelectOption] + 0x44) == r[G::ResolveDefinition] &&
        image.bytes(r[G::Allocate], "\x40\x53\x48\x83\xec\x20\x48\x8b\xd9\xeb\x0f"sv) &&
        image.bytes(r[G::Release], "\xe9"sv) &&
        image.bytes(r[G::PostCommand], "\x48\x89\x5c\x24\x08\x55\x56\x57\x48\x8d\xac\x24\x70\xff\xff\xff"sv) &&
        image.bytes(r[G::Destroy], "\x48\x89\x5c\x24\x08\x48\x89\x6c\x24\x10\x48\x89\x74\x24\x18\x57"sv) &&
        image.bytes(r[G::SelectOption], "\x40\x55\x53\x56\x57\x41\x54\x41\x56\x41\x57\x48\x8d\xac\x24\x20\xff\xff\xff"sv);
}

bool dynamic(const Image& image, std::array<Rva, G::Count>& r) {
    const auto window = image.vtable(".?AVCEventWindow@@\0"sv);
    const auto select = image.vtable(".?AVCSelectEventOptionCommand@@\0"sv);
    r[G::ButtonVtable] = image.vtable(".?AVCExecuteButtonCommand@@\0"sv);
    r[G::ScriptedEffectVtable] = image.vtable(".?AVCExecuteScriptedWindowEffect@@\0"sv);
    r[G::DelayedEventVtable] = image.vtable(".?AVCDelayedEvent@@\0"sv);
    r[G::SetNationalFocusCommandVtable] = image.vtable(".?AVCSetNationalFocusCommand@@\0"sv);
    if (!window || !select || !r[G::ButtonVtable] || !r[G::ScriptedEffectVtable] ||
        !r[G::DelayedEventVtable] || !r[G::SetNationalFocusCommandVtable] ||
        !resolve_scripted_calls(image, r)) return false;
    for (Rva ref = image.code.start + 0x47; image.code.has(ref, 7); ++ref) {
        if (image.base[ref] != 0x48 || !image.bytes(ref, "\x48\x8d\x05"sv)) continue;
        const auto vtable = image.relative(ref + 7);
        if (vtable == r[G::ScriptedEffectVtable] && scripted_ctor(image, ref - 0x47, vtable)) {
            if (r[G::ScriptedEffectCtor]) return false;
            r[G::ScriptedEffectCtor] = ref - 0x47;
        } else if (vtable == r[G::DelayedEventVtable] && delayed_ctor(image, ref - 0x23, vtable)) {
            if (r[G::DelayedEventCtor]) return false;
            r[G::DelayedEventCtor] = ref - 0x23;
        }
    }
    if (!r[G::ScriptedEffectCtor] || !r[G::DelayedEventCtor]) return false;
    r[G::Destroy] = image.pointer(window);
    r[G::SelectOption] = image.pointer(select + 0x50);
    if (!image.code.has(r[G::SelectOption], 0x44)) return false;
    r[G::ResolveDefinition] = image.relative(r[G::SelectOption] + 0x44);
    r[G::Setup] = image.unique(image.code, setup_sig);
    r[G::SetText] = image.unique(image.code, text_sig);
    r[G::Pump] = image.unique(image.code, pump_sig);
    if (!image.code.has(r[G::Setup], 0x3000) ||
        !image.code.has(r[G::Destroy], 0x1000) || !image.code.has(r[G::SetText], 0x90)) return false;
    const auto setup = Range{r[G::Setup], r[G::Setup] + 0x3000};
    r[G::TitleReturn] = image.text_call(setup, "Title", r[G::SetText]);
    r[G::DescReturn] = image.text_call(setup, "Description", r[G::SetText]);
    r[G::OptionReturn] = image.text_call({r[G::Destroy], r[G::Destroy] + 0x1000}, "Name", r[G::SetText]);

    const auto set = r[G::SetText];
    if (!image.bytes(set + 0x73, "\xe8"sv)) return false;
    r[G::Release] = image.relative(set + 0x78);
    if (!resolve_upcoming_calls(image, r)) return false;
    // Validate the allocation, command vtable and session post as one linked constructor sequence.
    for (Rva p = image.code.start + 0x80; image.code.has(p, 0x80); ++p) {
        if (image.base[p] != 0x48 || !image.bytes(p, session_sig) ||
            !image.bytes(p - 7, "\x48\x8b\x0d"sv) || !image.bytes(p + 0x42, "\x48\x8d\x05"sv) ||
            image.relative(p + 0x49) != r[G::ButtonVtable] || !image.bytes(p + 0x6c, "\xe8"sv) ||
            !image.bytes(p - 0x7a, "\x48\x8b\x05"sv)) continue;
        if (r[G::GameApp]) return false;
        r[G::GameApp] = image.relative(p);
        r[G::PlayerApp] = r[G::GameApp] - 8;
        r[G::PlayerState] = image.relative(p - 0x73);
        r[G::Allocate] = image.relative(p + 0x16);
        r[G::PostCommand] = image.relative(p + 0x71);
    }
    // Confirm an independent local-tag accessor uses this precise adjacent global.
    for (Rva p = image.code.start; image.code.has(p, 16); ++p)
        if (image.base[p] == 0x48 && image.bytes(p, "\x48\x8b\x0d"sv) &&
            image.relative(p + 7) == r[G::PlayerApp] && image.bytes(p + 7, "\x48\x8b\x01\xff\x90\xa0\x00\x00\x00"sv))
            return true;
    return false;
}

} // namespace

std::optional<GameImage> scan_game(const void* module, bool force_dynamic) {
    if (!module) return {};
    const auto* dos = static_cast<const IMAGE_DOS_HEADER*>(module);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < 0 || dos->e_lfanew > 0x1000) return {};
    const auto* base = static_cast<const unsigned char*>(module);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64 ||
        nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) return {};
    const auto size = nt->OptionalHeader.SizeOfImage;
    Image image{base, nt->OptionalHeader.ImageBase};
    auto* section = IMAGE_FIRST_SECTION(nt);
    for (unsigned i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++section) {
        if (section->VirtualAddress >= size || section->Misc.VirtualSize > size - section->VirtualAddress) return {};
        Range range{section->VirtualAddress, section->VirtualAddress + section->Misc.VirtualSize};
        const auto* name = reinterpret_cast<const char*>(section->Name);
        if (!std::strncmp(name, ".text", 8)) image.code = range;
        if (!std::strncmp(name, ".rdata", 8)) image.constants = range;
        if (!std::strncmp(name, ".data", 8)) image.data = range;
    }
    if (!image.code.start || !image.constants.start || !image.data.start) return {};
    auto rvas = known;
    GameImage result;
    result.exact_build = !force_dynamic && nt->FileHeader.TimeDateStamp == 0x6b201de4 &&
        size == 0x38b5000 && valid(image, rvas);
    if (!result.exact_build) {
        rvas = {};
        const bool resolved = dynamic(image, rvas);
        if (!resolved || !valid(image, rvas)) {
            for (std::size_t i = 0; i < rvas.size(); ++i) log("Unverified %s RVA=%#x", names[i], rvas[i]);
            return {};
        }
    }
    for (std::size_t i = 0; i < rvas.size(); ++i) {
        result.locations[i] = reinterpret_cast<Addr>(base) + rvas[i];
        log("%s %s RVA=%#x VA=%p", result.exact_build ? "exact" : "dynamic", names[i],
            rvas[i], static_cast<const void*>(base + rvas[i]));
    }
    return result;
}

} // namespace ep::bridge
