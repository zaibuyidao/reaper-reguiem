#include "native_midi_platform.h"

#if defined(_WIN32) && (defined(_M_X64) || defined(__x86_64__)) && !defined(_M_ARM64EC)

#include <cstdint>
#include <cstring>
#include <span>
#include <string_view>

namespace requiem::midi_editors {
namespace {

using namespace std::string_view_literals;
using Bytes = std::span<const unsigned char>;

enum class Access { Code, ReadOnly, Data };

bool ImageMemory(HMODULE image, const void* address, size_t size, Access access,
    MEMORY_BASIC_INFORMATION* memory = nullptr)
{
    MEMORY_BASIC_INFORMATION info{};
    if (!address || !VirtualQuery(address, &info, sizeof(info)) || info.AllocationBase != image
        || info.State != MEM_COMMIT || info.Type != MEM_IMAGE) return false;
    const auto offset = reinterpret_cast<uintptr_t>(address) - reinterpret_cast<uintptr_t>(info.BaseAddress);
    if (offset >= info.RegionSize || size > info.RegionSize - offset) return false;
    const bool allowed = access == Access::Code ? info.Protect == PAGE_EXECUTE_READ
        : access == Access::ReadOnly ? info.Protect == PAGE_READONLY
        : info.Protect == PAGE_READWRITE || info.Protect == PAGE_WRITECOPY;
    if (allowed && memory) *memory = info;
    return allowed;
}

Bytes Function(HMODULE image, const void* address)
{
    const auto entry = reinterpret_cast<uintptr_t>(address);
    if (!ImageMemory(image, address, 1, Access::Code)) return {};
    DWORD64 base = 0;
    const auto* unwind = RtlLookupFunctionEntry(entry, &base, nullptr);
    if (!unwind || base != reinterpret_cast<uintptr_t>(image)
        || entry != base + unwind->BeginAddress || unwind->EndAddress <= unwind->BeginAddress) return {};
    const auto size = unwind->EndAddress - unwind->BeginAddress;
    if (!ImageMemory(image, address, size, Access::Code)) return {};
    return {static_cast<const unsigned char*>(address), size};
}

// Bits mark only encoded branch and RIP-relative displacements. Field
// offsets, register operands, stack slots and SDK operation IDs stay exact.
struct Pattern {
    std::string_view bytes;
    uint64_t displacements = 0;
};

constexpr uint64_t Rel32(size_t offset) { return uint64_t{0xf} << offset; }
constexpr uint64_t Rel8(size_t offset) { return uint64_t{1} << offset; }

bool Matches(Bytes code, Pattern pattern)
{
    if (code.size() < pattern.bytes.size()) return false;
    for (size_t i = 0; i < pattern.bytes.size(); ++i) {
        const bool displacement = i < 64 && (pattern.displacements & Rel8(i));
        if (!displacement && code[i] != static_cast<unsigned char>(pattern.bytes[i])) {
            return false;
        }
    }
    return true;
}

template <typename Accept>
const unsigned char* FindUnique(Bytes code, Pattern pattern, Accept accept)
{
    const unsigned char* result = nullptr;
    for (size_t i = 0; i + pattern.bytes.size() <= code.size(); ++i) {
        if (!Matches(code.subspan(i), pattern) || !accept(code.data() + i)) continue;
        if (result) return nullptr;
        result = code.data() + i;
    }
    return result;
}

bool Contains(Bytes code, Pattern pattern)
{
    for (size_t i = 0; i + pattern.bytes.size() <= code.size(); ++i) {
        if (Matches(code.subspan(i), pattern)) return true;
    }
    return false;
}

const void* Relative32(const unsigned char* operand)
{
    int32_t displacement = 0;
    std::memcpy(&displacement, operand, sizeof(displacement));
    return reinterpret_cast<const void*>(reinterpret_cast<uintptr_t>(operand + sizeof(displacement)) + displacement);
}

bool InFunction(Bytes code, const void* address)
{
    return reinterpret_cast<uintptr_t>(address) - reinterpret_cast<uintptr_t>(code.data()) < code.size();
}

void** DataSlot(HMODULE image, const void* address)
{
    if (reinterpret_cast<uintptr_t>(address) % alignof(void*)
        || !ImageMemory(image, address, sizeof(void*), Access::Data)) return nullptr;
    return reinterpret_cast<void**>(const_cast<void*>(address));
}

bool ReferencesPositioningSlot(HMODULE image, Bytes executable, void** slot)
{
    // The store in ReaperPluginEntry identifies the import. Confirm that
    // code in a native function also calls through the same data slot.
    for (size_t i = 0; i + 6 <= executable.size(); ++i) {
        const auto* instruction = executable.data() + i;
        if (instruction[0] != 0xff || instruction[1] != 0x15 || Relative32(instruction + 2) != slot) continue;
        DWORD64 base = 0;
        const auto* unwind = RtlLookupFunctionEntry(reinterpret_cast<DWORD64>(instruction), &base, nullptr);
        if (unwind && base == reinterpret_cast<DWORD64>(image)
            && reinterpret_cast<DWORD64>(instruction + 6) <= base + unwind->EndAddress) return true;
    }
    return false;
}

struct TimeRule {
    const char* name;
    Pattern arguments;
    Pattern take_source;
    Pattern outputs;
};

bool VerifyTimeCaller(HMODULE midi, Bytes code, void** slot, TimeCallback callback)
{
    // This callback is registered but has no playback/editor call sites in
    // the observed DLLs. Its named registration and the host ABI still match.
    if (callback == ProjectToSource) return true;
    if (callback == SourcePositioning) return ReferencesPositioningSlot(midi, code, slot);

    constexpr Pattern time_from_source{"\x48\x8b\x05\0\0\0\0\x48\x85\xc0\x74\0"
        "\x48\x8b\x91\xf8\x04\0\0\x48\x85\xd2\x74\0\x4c\x8b\x81\xf0\x04\0\0"
        "\x4d\x85\xc0\x74\0\xff\xd0"sv, Rel32(3) | Rel8(11) | Rel8(23) | Rel8(35)};
    constexpr Pattern load_transform{"\x4c\x8b\x15\0\0\0\0\x4c\x8b\xa9\xf8\x04\0\0"
        "\x4c\x8b\xa1\xf0\x04\0\0"sv, Rel32(3)};
    constexpr Pattern call_transform{"\x4c\x89\xea\x4d\x89\xe0\x41\xff\xd2\x0f\xb6\xc0\x85\xc0"sv};
    const auto* caller = FindUnique(code, callback == SourceToProject ? time_from_source : load_transform,
        [&](const unsigned char* read) {
            if (Relative32(read + 3) != slot) return false;
            DWORD64 base = 0;
            const auto address = reinterpret_cast<DWORD64>(read);
            const auto* unwind = RtlLookupFunctionEntry(address, &base, nullptr);
            if (!unwind || base != reinterpret_cast<DWORD64>(midi)) return false;
            if (callback == SourceToProject) return address + time_from_source.bytes.size() <= base + unwind->EndAddress;
            const size_t remaining = base + unwind->EndAddress - address;
            return remaining >= 128 && ImageMemory(midi, read, 128, Access::Code)
                && Contains({read, 128}, call_transform);
        });
    return caller != nullptr;
}

// Windows x64 instruction shapes for the native time callbacks. Each
// callback must reproduce the source-chain check and its own argument and
// output handling. The relative address of the routine is never assumed.
constexpr std::array<TimeRule, TimeCallbackCount> time_rules{{
    {"ProjectTimeToSourceTime",
        {"\x4d\x89\xcd\x4d\x89\xc4\x49\x89\xd7\x48\x89\xcd"sv},
        {"\x4d\x8b\x74\x24\x18\x4c\x3b\xf5\x74\0\x49\x8b\x06\x4c\x89\xf1\xff\x50\x38"sv, Rel8(9)},
        {"\x48\x8b\x84\x24\x80\0\0\0\x88\x10\xf2\x45\x0f\x11\x6d\0"sv}},
    {"SourceTimeToProjectTime",
        {"\x4d\x89\xcf\x4d\x89\xc6\x49\x89\xd5\x49\x89\xcc"sv},
        {"\x49\x8b\x6e\x18\x49\x3b\xec\x74\0\x48\x8b\x45\0\x48\x89\xe9\xff\x50\x38"sv, Rel8(8)},
        {"\xf2\x41\x0f\x10\x0f\xf2\x41\x0f\x5c\x4e\x30\xf2\x0f\x5e\xc8\xb8\x01\0\0\0"
         "\xf2\x41\x0f\x58\x4d\x10\xf2\x41\x0f\x11\x0f"sv}},
    {"GetSourcePositioningInfo",
        {"\x4d\x89\xcc\x4c\x89\xc7\x48\x89\xd6\x48\x89\xcb\x48\x8b\xac\x24\xa0\0\0\0"
         "\x48\x85\xf6\x4c\x8b\x8c\x24\xa8\0\0\0\x4c\x8b\x84\x24\xb0\0\0\0\x48\x8b\x94\x24\xb8\0\0\0"sv},
        {"\x4c\x8b\x6f\x18\x4c\x3b\xeb\x0f\x84\0\0\0\0\x49\x8b\x45\0\x4c\x89\xe9\xff\x50\x38"sv, Rel32(9)},
        {"\x49\x89\0\x48\x85\xd2\x74\0\x0f\xb6\x86\xa8\x01\0\0\x88\x02"sv, Rel8(7)}},
    {"GetSourceTransformInfo",
        {"\x4d\x89\xcf\x4d\x89\xc6\x49\x89\xd5\x49\x89\xcc"sv},
        {"\x49\x8b\x6e\x18\x49\x3b\xec\x74\0\x48\x8b\x45\0\x48\x89\xe9\xff\x50\x38"sv, Rel8(8)},
        {"\x49\x8b\x46\x78\x49\x89\x07\x48\x8b\x44\x24\x70\x48\x85\xc0\x74\0\x48\x8b\x44\x24\x70"
         "\xf2\x41\x0f\x10\x46\x40\xf2\x41\x0f\x59\x45\x08\xf2\x0f\x11\0"sv, Rel8(16)}},
}};

NativeSlot ResolveTimeCallback(HMODULE midi, HMODULE executable, reaper_plugin_info_t& host,
    Bytes registration, Bytes midi_code, TimeCallback callback)
{
    const auto& rule = time_rules[callback];
    // lea rcx,[name]; call [plugin_info.GetFunc]; mov [slot],rax
    constexpr Pattern load_api{"\x48\x8d\x0d\0\0\0\0\xff\x55\x18\x48\x89\x05\0\0\0\0"sv,
        Rel32(3) | Rel32(13)};
    const size_t name_size = std::strlen(rule.name) + 1;
    const auto* entry = FindUnique(registration, load_api, [&](const unsigned char* instruction) {
        const auto* name = Relative32(instruction + 3);
        return ImageMemory(midi, name, name_size, Access::ReadOnly) && std::memcmp(name, rule.name, name_size) == 0;
    });
    if (!entry) return {};
    auto** slot = DataSlot(midi, Relative32(entry + 13));
    if (!slot) return {};
    void* original = *slot;
    if (const auto declared = host.GetFunc(rule.name); declared && declared != original) return {};
    if (const auto exported = GetProcAddress(executable, rule.name);
        exported && reinterpret_cast<void*>(exported) != original) return {};
    const auto body = Function(executable, original);
    if (!Contains(body, rule.arguments) || !Contains(body, rule.take_source)
        || !Contains(body, rule.outputs) || !VerifyTimeCaller(midi, midi_code, slot, callback)) return {};
    return {slot, original};
}

bool VerifyDuplicate(HMODULE midi, Bytes code, const int* duplication_options)
{
    // The shared-pool branch must read the same four-byte config returned by
    // the SDK and use the pool's refcount with the expected layout.
    constexpr Pattern pool_field{"\x49\x8b\x97\xd0\x01\0\0\x48\x85\xd2"sv};
    constexpr Pattern option{"\x48\x8b\x05\0\0\0\0\x48\x85\xc0\x74\0\x8b\0\xa8\x02\x75\0"
        "\x8b\x42\x5c\xc1\xe8\x03\x83\xf8\x02"sv, Rel32(3) | Rel8(11) | Rel8(17)};
    constexpr Pattern assigned_pool{"\x49\x89\x86\xd0\x01\0\0"sv};
    const auto* read = FindUnique(code, option, [](const unsigned char*) { return true; });
    if (!read || !Contains(code, pool_field) || !Contains(code, assigned_pool)) return false;
    const auto* slot = DataSlot(midi, Relative32(read + 3));
    return slot && *slot == duplication_options;
}

// Both API and arrange-view splits call the same host routine. Identify it
// only when a unique direct callee references the SDK's MIDI split setting
// more than once (the host temporarily enables pooling around the copy).
Bytes FindSplitter(HMODULE image, reaper_plugin_info_t& host, const int* options)
{
    const auto api = Function(image, host.GetFunc("SplitMediaItem"));
    Bytes found;
    for (size_t i = 0; i + 5 <= api.size(); ++i) {
        if (api[i] != 0xe8) continue;
        const auto split = Function(image, Relative32(api.data() + i + 1));
        int references = 0;
        for (size_t j = 1; j + 4 <= split.size(); ++j) {
            // A RIP-relative access can end at the displacement or include
            // one trailing immediate byte for the flag operation.
            if ((split[j - 1] & 0xc7) != 0x05) continue;
            const auto ref = reinterpret_cast<uintptr_t>(Relative32(split.data() + j));
            if (reinterpret_cast<uintptr_t>(options) - ref <= 1) ++references;
        }
        if (references < 2) continue;
        if (!found.empty() && found.data() != split.data()) return {};
        found = split;
    }
    return found;
}

const unsigned char* DispatchCase(Bytes extended, int operation)
{
    static_assert(sizeof(operation) == 4);
    char compare[] = {char(0x81), char(0xfa), 0, 0, 0, 0, '\x0f', char(0x84), 0, 0, 0, 0};
    std::memcpy(compare + 2, &operation, sizeof(operation));
    const auto* branch = FindUnique(extended, {{compare, sizeof(compare)}, Rel32(8)},
        [&](const unsigned char* p) { return InFunction(extended, Relative32(p + 8)); });
    return branch ? static_cast<const unsigned char*>(Relative32(branch + 8)) : nullptr;
}

void* ResolveTrim(HMODULE midi, Bytes extended)
{
    const auto* trim_case = DispatchCase(extended, PCM_SOURCE_EXT_TRIMITEM);
    if (!trim_case || !DispatchCase(extended, PCM_SOURCE_EXT_OPENEDITOR)
        || !DispatchCase(extended, PCM_SOURCE_EXT_GETPOOLEDMIDIID2)) return nullptr;
    const auto trim_path = extended.subspan(trim_case - extended.data());
    constexpr Pattern unpooled_check{"\x41\x0f\xb6\x85\x08\x02\0\0\x85\xc0\x0f\x85\0\0\0\0"
        "\x49\x8b\x85\xd0\x01\0\0\x48\x85\xc0\x0f\x84\0\0\0\0\x8b\x40\x5c\xc1\xe8\x03\x83\xf8\x01"sv,
        Rel32(12) | Rel32(28)};
    // The dispatch passes the source in RCX, trim flags in EDX/R8D, the
    // first bound in XMM3 and the other three bounds in Win64 stack slots.
    constexpr Pattern trim_call{"\xf2\x41\x0f\x10\x1e\x49\x8b\x46\x08\x49\x8b\x76\x10\x4d\x8b\x76\x18"
        "\x48\x89\x44\x24\x20\x48\x89\x74\x24\x28\x89\xda\x83\xe2\x03\x4c\x89\x74\x24\x30"
        "\x81\xe3\x80\0\0\0\x4c\x89\xe9\x41\x89\xd8\xe8\0\0\0\0\x41\x89\xc5"sv, Rel32(50)};
    constexpr Pattern trim_args{"\x44\x0f\x28\xc3\x44\x89\xc7\x41\x89\xd5\x48\x89\xce"
        "\xf2\x0f\x10\x95\xa8\x01\0\0\x8b\x86\x20\x02\0\0"sv};
    constexpr Pattern trim_fields{"\x0f\xb6\x86\x08\x02\0\0\x85\xc0\x0f\x85\0\0\0\0"
        "\x48\x8b\x86\xd0\x01\0\0"sv, Rel32(11)};
    if (!Matches(trim_path, unpooled_check)) return nullptr;
    const auto* call = FindUnique(trim_path, trim_call, [](const unsigned char*) { return true; });
    if (!call || call - trim_case > 96) return nullptr;
    const auto* target = Relative32(call + 50);
    const auto body = Function(midi, target);
    if (!Contains(body, trim_args) || !Contains(body, trim_fields)) return nullptr;
    return const_cast<void*>(target);
}

} // namespace

NativeModule RetainNativeMidiModule(PCM_source&)
{
    HMODULE midi = nullptr;
    return GetModuleHandleExW(0, L"reaper_midi.dll", &midi) ? midi : nullptr;
}

void ReleaseNativeMidiModule(NativeModule midi)
{
    FreeLibrary(midi);
}

bool ExchangeFunctionSlot(void** slot, void* expected, void* replacement)
{
    DWORD protection = 0;
    if (!VirtualProtect(slot, sizeof(*slot), PAGE_READWRITE, &protection)) return false;
    const bool changed = InterlockedCompareExchangePointer(slot, replacement, expected) == expected;
    DWORD unused = 0;
    VirtualProtect(slot, sizeof(*slot), protection, &unused);
    return changed;
}

bool ResolveNativeMidiLayout(HMODULE midi, reaper_plugin_info_t& host, PCM_source& source,
    const int* duplication_options, NativeMidiLayout& result)
{
    const auto executable = GetModuleHandleW(nullptr);
    if (!ImageMemory(executable, duplication_options, sizeof(*duplication_options), Access::Data)) return false;
    const auto entry = reinterpret_cast<const void*>(GetProcAddress(midi, "ReaperPluginEntry"));
    const auto registration = Function(midi, entry);
    MEMORY_BASIC_INFORMATION code{};
    if (registration.empty() || !ImageMemory(midi, entry, 1, Access::Code, &code)) return false;

    // The SDK's Win64 PCM_source table starts with the deleting destructor.
    // Both method bodies must corroborate the SDK slots before using them.
    constexpr size_t duplicate_index = 1;
    constexpr size_t extended_index = 24;
    void** table = nullptr;
    std::memcpy(&table, &source, sizeof(table));
    const size_t table_size = (extended_index + 1) * sizeof(void*);
    if (reinterpret_cast<uintptr_t>(table) % alignof(void*)
        || (!ImageMemory(midi, table, table_size, Access::ReadOnly)
            && !ImageMemory(midi, table, table_size, Access::Data))) return false;

    NativeMidiLayout layout;
    layout.splitter = FindSplitter(executable, host, duplication_options);
    if (layout.splitter.empty()) return false;
    layout.duplicate = {table + duplicate_index, table[duplicate_index]};
    layout.extended = {table + extended_index, table[extended_index]};
    if (!VerifyDuplicate(midi, Function(midi, layout.duplicate.original), duplication_options)) return false;
    layout.trim = ResolveTrim(midi, Function(midi, layout.extended.original));
    if (!layout.trim) return false;

    const Bytes midi_code{static_cast<const unsigned char*>(code.BaseAddress), code.RegionSize};
    for (size_t i = 0; i < time_rules.size(); ++i) {
        layout.time[i] = ResolveTimeCallback(midi, executable, host, registration, midi_code, static_cast<TimeCallback>(i));
        if (!layout.time[i].address) return false;
        for (size_t previous = 0; previous < i; ++previous) {
            if (layout.time[previous].address == layout.time[i].address
                || layout.time[previous].original == layout.time[i].original) return false;
        }
    }
    result = layout;
    return true;
}

} // namespace requiem::midi_editors

#endif
