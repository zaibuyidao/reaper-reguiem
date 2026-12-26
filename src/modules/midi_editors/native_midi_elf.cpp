#include "native_midi_posix.h"

#if defined(REQUIEM_NATIVE_MIDI_SUPPORTED) && defined(__linux__)

#include <cstdint>
#include <cstring>
#include <dlfcn.h>
#include <initializer_list>
#include <link.h>
#include <span>
#include <string_view>

namespace requiem::midi_editors {
namespace {

using namespace std::string_view_literals;

constexpr const char* kTimeNames[] = {
    "ProjectTimeToSourceTime", "SourceTimeToProjectTime", "GetSourcePositioningInfo", "GetSourceTransformInfo"
};

template <typename T>
T Value(const char* bytes)
{
    T value;
    std::memcpy(&value, bytes, sizeof(value));
    return value;
}

struct ElfImage {
    uintptr_t base = 0;
    std::span<const ElfW(Phdr)> headers;

    bool Contains(const void* address, size_t length, unsigned required, unsigned forbidden) const
    {
        const auto where = reinterpret_cast<uintptr_t>(address);
        for (const auto& header : headers) {
            const auto offset = where - (base + header.p_vaddr);
            if (header.p_type == PT_LOAD && (header.p_flags & required) == required
                && !(header.p_flags & forbidden) && offset < header.p_memsz && length <= header.p_memsz - offset) {
                return true;
            }
        }
        return false;
    }

    std::string_view Function(const void* pointer, bool exact = true) const
    {
        for (const auto& header : headers) {
            if (header.p_type != PT_GNU_EH_FRAME) continue;
            const auto* start = reinterpret_cast<const char*>(base + header.p_vaddr);
            if (header.p_memsz < 12 || !Contains(start, header.p_memsz, PF_R, PF_W)) return {};
            // GNU .eh_frame_hdr v1: PC-relative sdata4 frame location,
            // udata4 count and data-relative sdata4 search rows.
            if (std::string_view(start, 4) != "\x01\x1b\x03\x3b"sv) return {};
            const auto count = Value<uint32_t>(start + 8);
            if (count > (header.p_memsz - 12) / 8) return {};
            const auto start_address = reinterpret_cast<uintptr_t>(start);
            const auto address = reinterpret_cast<uintptr_t>(pointer);
            size_t first = 0, last = count;
            while (first < last) {
                const auto middle = first + (last - first) / 2;
                if (start_address + Value<int32_t>(start + 12 + middle * 8) <= address) first = middle + 1;
                else last = middle;
            }
            if (!first) return {};
            const auto* row = start + 12 + (first - 1) * 8;
            const auto entry = start_address + Value<int32_t>(row);
            if (exact && entry != address) return {};
            // GCC encodes the FDE start and length as PC-relative sdata4 and sdata4.
            const auto* frame = reinterpret_cast<const char*>(start_address + Value<int32_t>(row + 4));
            if (!Contains(frame, 16, PF_R, PF_W) || Value<uint32_t>(frame) < 12
                || Value<uint32_t>(frame) == UINT32_MAX || !Value<uint32_t>(frame + 4)
                || reinterpret_cast<uintptr_t>(frame + 8) + Value<int32_t>(frame + 8) != entry) return {};
            const auto length = Value<int32_t>(frame + 12);
            const auto* code = reinterpret_cast<const char*>(entry);
            if (length <= 0 || address - entry >= static_cast<uint32_t>(length)
                || !Contains(code, static_cast<size_t>(length), PF_R | PF_X, PF_W)) return {};
            return {code, static_cast<size_t>(length)};
        }
        return {};
    }
};

struct Images { ElfImage host, midi; uintptr_t midi_base; };

int CollectImages(dl_phdr_info* image, size_t, void* user)
{
    auto& images = *static_cast<Images*>(user);
    const ElfImage result{image->dlpi_addr, {image->dlpi_phdr, image->dlpi_phnum}};
    if (!*image->dlpi_name) images.host = result;
    else if (image->dlpi_addr == images.midi_base) images.midi = result;
    return !images.host.headers.empty() && !images.midi.headers.empty();
}

void** Slot(const ElfImage& image, const void* address)
{
    if (reinterpret_cast<uintptr_t>(address) % alignof(void*)
        || !image.Contains(address, sizeof(void*), PF_R | PF_W, PF_X)) return nullptr;
    return reinterpret_cast<void**>(const_cast<void*>(address));
}

#if defined(__x86_64__)
const void* Relative32(const char* operand)
{
    return reinterpret_cast<const void*>(reinterpret_cast<uintptr_t>(operand + 4) + Value<int32_t>(operand));
}

bool VerifyTimeFunction(std::string_view code, TimeCallback callback)
{
    if (callback == SourcePositioning) {
        return code.find("\x4c\x8b\x73\x18\x4c\x39\xf5"sv) != code.npos
            && code.find("\x49\x8b\x06\x4c\x89\xf7\xff\x50\x40"sv) != code.npos
            && code.find("\x48\x8b\x4c\x24\x58\x88\x01"sv) != code.npos;
    }
    constexpr std::string_view outputs[] = {
        "\xf2\x41\x0f\x10\x4c\x24\x30\xf2\x0f\x58\xc8"sv,
        "\x49\x89\xce\x41\x55\x49\x89\xf5"sv,
        {},
        "\xf2\x41\x0f\x10\x44\x24\x78\xf2\x41\x0f\x11\x07"sv,
    };
    return code.find("\x48\x8b\x5a\x18\x48\x39\xdf"sv) != code.npos
        && code.find("\x48\x8b\x03\x48\x89\xdf\xff\x50\x40"sv) != code.npos
        && code.find(outputs[callback]) != code.npos;
}

NativeSlot FindTimeSlot(const Images& images, std::string_view registration, const char* name, void* target)
{
    // GCC SysV pipelines stores: lea RDI,[name]; store preceding API;
    // call GetFunc; lea RDI,[next name]; store this API's return value.
    constexpr auto load_name = "\x48\x8d\x3d"sv;
    constexpr auto store_api = "\x48\x89\x05"sv;
    constexpr auto call_api = "\x41\xff\x57\x18"sv;
    NativeSlot found;
    for (size_t i = registration.find(load_name); i != registration.npos && i + 32 <= registration.size();
        i = registration.find(load_name, i + 1)) {
        const auto instruction = registration.substr(i, 32);
        if (instruction.substr(7, 3) != store_api || instruction.substr(14, 4) != call_api
            || instruction.substr(18, 3) != load_name || instruction.substr(25, 3) != store_api) continue;
        const auto* label = Relative32(instruction.data() + 3);
        const size_t label_size = std::strlen(name) + 1;
        if (!images.midi.Contains(label, label_size, PF_R, PF_W) || std::memcmp(label, name, label_size)) continue;
        auto** slot = Slot(images.midi, Relative32(instruction.data() + 28));
        if (found.address || !slot || *slot != target) return {};
        found = {slot, target};
    }
    return found;
}

bool VerifyDuplicate(const ElfImage& image, std::string_view code, const int* options)
{
    constexpr auto pool = "\x48\x8b\xbb\xd0\x01\0\0\x48\x85\xff\x74"sv;
    const auto index = code.find(pool);
    if (index == code.npos || code.size() - index < 27 || code.substr(index + 12, 3) != "\x48\x8b\x15"sv
        || code.substr(index + 19, 4) != "\x48\x85\xd2\x74"sv
        || code.substr(index + 24, 3) != "\xf6\x02\x02"sv
        || code.find("\x48\x89\x85\xd0\x01\0\0"sv) == code.npos
        || code.find("\x83\x7f\x5c\x0f"sv) == code.npos) return false;
    auto** slot = Slot(image, Relative32(code.data() + index + 15));
    return slot && *slot == options;
}

void* FindTrim(const ElfImage& image, std::string_view dispatcher)
{
    constexpr auto trim_dispatch = "\x81\xfe\x03\0\x09\0\x0f\x84"sv;
    constexpr auto trim_fields = "\x80\xbb\x08\x02\0\0\0"sv;
    constexpr auto trim_inputs = "\x89\xea\x89\xee\x48\x89\xdf\xf2\x41\x0f\x10\x5c\x24\x18"
        "\x81\xe2\x80\0\0\0\xf2\x41\x0f\x10\x54\x24\x10\x83\xe6\x03"
        "\xf2\x41\x0f\x10\x4c\x24\x08\xf2\x41\x0f\x10\x04\x24\xe8"sv;
    const auto selected = dispatcher.find(trim_dispatch);
    if (selected == dispatcher.npos || dispatcher.find(trim_dispatch, selected + 1) != dispatcher.npos
        || dispatcher.size() - selected < 12 || dispatcher.find("\x81\xfe\x01\0\x01\0"sv) == dispatcher.npos
        || dispatcher.find("\x81\xfe\x31\0\x09\0"sv) == dispatcher.npos) return nullptr;
    const auto address = reinterpret_cast<uintptr_t>(Relative32(dispatcher.data() + selected + 8));
    const auto offset = address - reinterpret_cast<uintptr_t>(dispatcher.data());
    if (offset >= dispatcher.size()) return nullptr;
    const auto branch = dispatcher.substr(offset);
    if (branch.size() < 43 + trim_inputs.size() || !branch.starts_with(trim_fields)
        || branch.substr(13, 7) != "\x48\x8b\x83\xd0\x01\0\0"sv
        || branch.substr(29, 4) != "\x83\x78\x5c\x0f"sv || branch.substr(39, trim_inputs.size()) != trim_inputs) return nullptr;
    const auto* trim = Relative32(branch.data() + 39 + trim_inputs.size());
    const auto body = image.Function(trim);
    if (!body.starts_with("\x8b\x8f\x20\x02\0\0\x85\xc9"sv)
        || body.find("\x48\x83\xbf\xd0\x01\0\0\0"sv) == body.npos
        || body.find("\xf2\x0f\x5e\xd3"sv) == body.npos) return nullptr;
    return const_cast<void*>(trim);
}

const void* FindSplitCopy(const ElfImage& image, const int* options)
{
    // The stock split sets this option around a single Take-copy call. Both
    // RIP references must resolve to the SDK configuration address. A pooled
    // paste can set the same bit, but has a different return site.
    constexpr auto before = "\x80\x7c\x24\x28\0\x74\x07\x83\x0d"sv;
    constexpr auto args = "\x8b\x54\x24\x48\x48\x8b\x7c\x24\x10\x4c\x89\xe6\x4c\x8d\x7c\x24\x70\xe8"sv;
    constexpr auto after = "\x80\x7c\x24\x28\0\x48\x89\x44\x24\x18\x74\x07\x83\x25"sv;
    const void* found = nullptr;
    const auto option = reinterpret_cast<uintptr_t>(options);
    for (const auto& segment : image.headers) {
        if (segment.p_type != PT_LOAD || !(segment.p_flags & PF_X) || (segment.p_flags & PF_W)) continue;
        const std::string_view text(reinterpret_cast<const char*>(image.base + segment.p_vaddr), segment.p_filesz);
        for (auto pos = text.find(before); pos != text.npos && pos + 55 <= text.size(); pos = text.find(before, pos + 1)) {
            const auto bytes = text.substr(pos, 55);
            const auto* at = bytes.data();
            if (bytes[13] != 2 || bytes.substr(14, args.size()) != args || bytes.substr(36, after.size()) != after
                || static_cast<unsigned char>(bytes[54]) != 0xfd
                || reinterpret_cast<uintptr_t>(Relative32(at + 9)) + 1 != option
                || reinterpret_cast<uintptr_t>(Relative32(at + 50)) + 1 != option) continue;
            const auto copy = image.Function(Relative32(at + 32));
            const auto split = image.Function(at, false);
            if (found || split.empty() || split.size() - (at - split.data()) < bytes.size()
                || copy.find("\x48\x8b\x7b\x18"sv) == copy.npos
                || copy.find("\x48\x8b\x07\xff\x50\x10"sv) == copy.npos) return nullptr;
            found = at + 36;
        }
    }
    return found;
}

bool BindItemContext(std::string_view dispatcher, NativeMidiLayout& layout)
{
    const auto branch = [dispatcher](std::string_view compare) -> std::string_view {
        const auto pos = dispatcher.find(compare);
        if (pos == dispatcher.npos || dispatcher.find(compare, pos + 1) != dispatcher.npos
            || dispatcher.size() - pos < 12) return {};
        const auto* target = Relative32(dispatcher.data() + pos + 8);
        const auto index = reinterpret_cast<uintptr_t>(target) - reinterpret_cast<uintptr_t>(dispatcher.data());
        return index < dispatcher.size() ? dispatcher.substr(index) : std::string_view{};
    };
    const auto get = branch("\x81\xfe\x10\0\x01\0\x0f\x84"sv);
    const auto set = branch("\x81\xfe\x04\0\x01\0\x0f\x84"sv);
    if (!get.starts_with("\x45\x84\xf6\x74\x0b\x48\x8b\x83\xf8\x04\0\0\x48\x89\x45\0"
            "\x4d\x85\xe4\x74\x0b\x48\x8b\x83\xf0\x04\0\0\x49\x89\x04\x24"sv)
        || !set.starts_with("\x48\x89\xdf\xe8"sv) || set.size() < 25
        || set.substr(8, 17) != "\x48\x89\xab\xf8\x04\0\0\x4c\x89\xa3\xf0\x04\0\0\x48\x89\xdf"sv) return false;
    layout.item_offset = Value<uint32_t>(get.data() + 8);
    layout.take_offset = Value<uint32_t>(get.data() + 24);
    return true;
}
#elif defined(__aarch64__)

constexpr int32_t SignedBits(uint32_t value, unsigned width)
{
    return static_cast<int32_t>(value << (32 - width)) >> (32 - width);
}

uintptr_t Adrp(const char* instruction, uint32_t word)
{
    const auto pc = reinterpret_cast<uintptr_t>(instruction);
    const auto imm = ((word >> 5) & 0x7ffff) << 2 | ((word >> 29) & 3);
    return (pc & ~uintptr_t{0xfff}) + int64_t(SignedBits(imm, 21)) * 4096;
}

bool HasWords(std::string_view code, std::initializer_list<uint32_t> words)
{
    const auto size = words.size() * sizeof(uint32_t);
    for (size_t i = 0; i + size <= code.size(); i += 4) {
        if (std::memcmp(code.data() + i, words.begin(), size) == 0) return true;
    }
    return false;
}

const void* FindSplitCopy(const ElfImage& image, const int* options)
{
    constexpr uint32_t before[] = {
        0xb94083a0, 0x34000080, 0xb9400380, 0x321f0000, 0xb9000380,
        0x3941e3a2, 0xaa1703e1, 0xaa1b03e0, 0x9102e3b8
    };
    constexpr uint32_t after[] = {
        0xf9004fa0, 0xb94083a0, 0x34000080, 0xb9400380, 0x121e7800, 0xb9000380
    };
    constexpr size_t size = sizeof(before) + sizeof(uint32_t) + sizeof(after);
    const auto* pattern = reinterpret_cast<const char*>(before);
    const auto wanted = reinterpret_cast<uintptr_t>(options);
    const void* result = nullptr;
    for (const auto& segment : image.headers) {
        if (segment.p_type != PT_LOAD || (segment.p_flags & (PF_R | PF_X | PF_W)) != (PF_R | PF_X)) continue;
        const std::string_view text(reinterpret_cast<const char*>(image.base + segment.p_vaddr), segment.p_filesz);
        for (size_t i = text.find({pattern, sizeof(before)}); i != text.npos && i + size <= text.size();
            i = text.find({pattern, sizeof(before)}, i + 4)) {
            if (i % 4) continue;
            const auto* site = text.data() + i;
            const auto* call_at = site + sizeof(before);
            const auto call = Value<uint32_t>(call_at);
            if ((call & 0xfc000000) != 0x94000000 || std::memcmp(call_at + 4, after, sizeof(after))) continue;
            const auto split = image.Function(site, false);
            if (split.empty() || split.size() - (site - split.data()) < size) continue;
            bool matches_options = false;
            for (const auto* p = split.data(); p + 12 <= site; p += 4) {
                const auto page = Value<uint32_t>(p), add = Value<uint32_t>(p + 12);
                if ((page & 0x9f00001f) == 0x90000000 && Value<uint32_t>(p + 4) == 0xd2800019
                    && Value<uint32_t>(p + 8) == 0x2f210420 && (add & 0xffc003ff) == 0x9100001c
                    && Adrp(p, page) + ((add >> 10) & 0xfff) == wanted) {
                    matches_options = true;
                    break;
                }
            }
            if (!matches_options) continue;
            const auto target = reinterpret_cast<uintptr_t>(call_at) + SignedBits(call & 0x3ffffff, 26) * 4;
            const auto copy = image.Function(reinterpret_cast<const void*>(target));
            if (result || !HasWords(copy, {0xf9400e80, 0xb900daa1, 0xb4000100, 0xf9400001, 0xf9400821, 0xd63f0020})) {
                return nullptr;
            }
            result = call_at + 4;
        }
    }
    return result;
}

bool VerifyTimeFunction(std::string_view code, TimeCallback callback)
{
    if (callback == SourcePositioning) {
        // All eight integer argument registers, the Take's source field and
        // the virtual GetSource call on wrapped sources.
        return HasWords(code, {0xaa0303f7, 0xaa0403f9, 0xaa0503fa, 0xaa0603fb, 0xaa0703f8})
            && HasWords(code, {0xf9400e93}) && HasWords(code, {0xf9402021, 0xd63f0020});
    }
    if (!HasWords(code, {0xf9400c53, 0xeb13001f}) || !HasWords(code, {0xaa1303e0})) return false;
    switch (callback) {
        case ProjectToSource:
            return HasWords(code, {0xaa0403f8, 0xaa0303f9, 0xaa0003f4, 0xaa0203f5})
                && HasWords(code, {0xf9402025, 0xd63f00a0});
        case SourceToProject:
            return HasWords(code, {0xaa0303f6, 0xaa0203f5, 0xaa0003f4, 0xaa0103f7})
                && HasWords(code, {0xf9402084, 0xd63f0080});
        case SourceTransform:
            return HasWords(code, {0xaa0403f7, 0xaa0303f8, 0xaa0203f5, 0xaa0003f4})
                && HasWords(code, {0xf9403ea0, 0xf9000300});
        default: return false;
    }
}

NativeSlot FindTimeSlot(const Images& images, std::string_view registration, const char* name, void* target)
{
    if (registration.size() < 36) return {};
    // The initializer sets X20 from an ADRP/ADD, then calls the SDK's
    // GetFunc member and stores each function through this base register.
    const auto* entry = registration.data();
    const auto page = Value<uint32_t>(entry + 20);
    const auto add = Value<uint32_t>(entry + 32);
    if ((page & 0x9f00001f) != 0x90000015 || (add & 0xffc003ff) != 0x910002b4) return {};
    const auto data = Adrp(entry + 20, page) + ((add >> 10) & 0xfff);

    NativeSlot found;
    for (size_t i = 0; i + 20 <= registration.size(); i += 4) {
        const auto* at = entry + i;
        const auto label_page = Value<uint32_t>(at);
        const auto label_add = Value<uint32_t>(at + 8);
        const auto store = Value<uint32_t>(at + 16);
        if ((label_page & 0x9f00001f) != 0x90000002 || Value<uint32_t>(at + 4) != 0xf9400e61
            || (label_add & 0xffc003ff) != 0x91000040 || Value<uint32_t>(at + 12) != 0xd63f0020
            || (store & 0xffc003ff) != 0xf9000280) continue;
        const auto* label = reinterpret_cast<const void*>(Adrp(at, label_page) + ((label_add >> 10) & 0xfff));
        const auto length = std::strlen(name) + 1;
        if (!images.midi.Contains(label, length, PF_R, PF_W) || std::memcmp(label, name, length)) continue;
        auto** slot = Slot(images.midi, reinterpret_cast<const void*>(data + ((store >> 10) & 0xfff) * 8));
        if (found.address || !slot || *slot != target) return {};
        found = {slot, target};
    }
    return found;
}

bool VerifyDuplicate(const ElfImage& image, std::string_view code, const int* options)
{
    if (!HasWords(code, {0xf900ea80}) || !HasWords(code, {0xb9405c01, 0x71003c3f})) return false;
    for (size_t i = 0; i + 24 <= code.size(); i += 4) {
        const auto* at = code.data() + i;
        const auto page = Value<uint32_t>(at + 8);
        const auto load = Value<uint32_t>(at + 12);
        if (Value<uint32_t>(at) != 0xf940ea60 || (Value<uint32_t>(at + 4) & 0xff00001f) != 0xb4000000
            || (page & 0x9f00001f) != 0x90000001 || (load & 0xffc003ff) != 0xf9400021
            || (Value<uint32_t>(at + 16) & 0xff00001f) != 0xb4000001
            || Value<uint32_t>(at + 20) != 0xb9400021) continue;
        if (i + 28 > code.size() || (Value<uint32_t>(at + 24) & 0xfff8001f) != 0x36080001) return false;
        const auto address = Adrp(at + 8, page) + ((load >> 10) & 0xfff) * 8;
        auto** config = Slot(image, reinterpret_cast<const void*>(address));
        return config && *config == options;
    }
    return false;
}

const char* FindArmDispatch(std::string_view code, unsigned operation)
{
    const char* found = nullptr;
    const uint32_t lo = 0x52800000 | ((operation & 0xffff) << 5);
    const uint32_t hi = 0x72a00000 | ((operation >> 16) << 5);
    for (size_t i = 0; i + 16 <= code.size(); i += 4) {
        const auto* at = code.data() + i;
        const auto branch = Value<uint32_t>(at + 12);
        if (Value<uint32_t>(at) != lo || Value<uint32_t>(at + 4) != hi || Value<uint32_t>(at + 8) != 0x6b00003f
            || (branch & 0xff00001f) != 0x54000000) continue;
        const auto delta = SignedBits((branch >> 5) & 0x7ffff, 19) * 4;
        const auto offset = i + 12 + delta;
        if (offset >= code.size() || found) return nullptr;
        found = code.data() + offset;
    }
    return found;
}

bool BindItemContext(std::string_view dispatcher, NativeMidiLayout& layout)
{
    const auto* get = FindArmDispatch(dispatcher, PCM_SOURCE_EXT_GETITEMCONTEXT);
    const auto* set = FindArmDispatch(dispatcher, PCM_SOURCE_EXT_SETITEMCONTEXT);
    const auto end = dispatcher.data() + dispatcher.size();
    if (!get || end - get < 24 || !set || end - set < 24) return false;
    constexpr uint32_t getter[] = {0x34000076, 0xf9428260, 0xf90002a0, 0xb4000074, 0xf9427e60, 0xf9000280};
    constexpr uint32_t setter[] = {0xf9028275, 0xaa1303e0, 0xf9027e74};
    if (std::memcmp(get, getter, sizeof(getter)) || Value<uint32_t>(set) != 0xaa1303e0
        || std::memcmp(set + 8, setter, sizeof(setter))) return false;
    layout.item_offset = ((getter[1] >> 10) & 0xfff) * sizeof(void*);
    layout.take_offset = ((getter[4] >> 10) & 0xfff) * sizeof(void*);
    return true;
}

void* FindTrim(const ElfImage& image, std::string_view dispatcher)
{
    const auto* branch = FindArmDispatch(dispatcher, PCM_SOURCE_EXT_TRIMITEM);
    if (!branch || !HasWords(dispatcher, {0x320083e0, 0x6b00003f}) // OPENEDITOR
        || !HasWords(dispatcher, {0x52800622, 0x72a00120, 0x72a00122, 0x6b00003f, 0x1a9f17e0, 0x6b02003f})) return nullptr;
    const auto remaining = dispatcher.size() - (branch - dispatcher.data());
    if (remaining < 60 || Value<uint32_t>(branch) != 0x39484260 || Value<uint32_t>(branch + 8) != 0xf940ea60
        || Value<uint32_t>(branch + 16) != 0xb9405c00 || Value<uint32_t>(branch + 20) != 0x71003c1f) return nullptr;
    // X0 is PCM_source, W1/W2 carry the trim flags, D0-D3 the four bounds.
    constexpr uint32_t args[]{0xfd400e83, 0x121902a2, 0xfd400a82, 0x120006a1, 0xfd400681, 0xaa1303e0, 0xfd400280};
    if (std::memcmp(branch + 28, args, sizeof(args))) return nullptr;
    const auto* at = branch + 56;
    const auto call = Value<uint32_t>(at);
    if ((call & 0xfc000000) != 0x94000000) return nullptr;
    const auto delta = SignedBits(call & 0x3ffffff, 26) * 4;
    auto* trim = reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(at) + delta);
    const auto body = image.Function(trim);
    if (!HasWords(body, {0xb9422801}) || !HasWords(body, {0x39484001})
        || !HasWords(body, {0xf940e801}) || !HasWords(body, {0x1e631840})) return nullptr;
    return trim;
}
#endif

} // namespace

bool ResolveNativeMidiLayout(NativeModule module, reaper_plugin_info_t& host, PCM_source& source,
    const int* options, NativeMidiLayout& result)
{
    link_map* mapping = nullptr;
    if (dlinfo(module, RTLD_DI_LINKMAP, &mapping) || !mapping) return false;
    Images images{{}, {}, static_cast<uintptr_t>(mapping->l_addr)};
    dl_iterate_phdr(CollectImages, &images);
    if (!images.host.Contains(options, sizeof(*options), PF_R | PF_W, PF_X)) return false;

    const auto* entry = dlsym(module, "ReaperPluginEntry");
    const auto function = images.midi.Function(entry);
    Dl_info symbol_info{};
    void* symbol_ptr = nullptr;
    if (function.empty() || !dladdr1(entry, &symbol_info, &symbol_ptr, RTLD_DL_SYMENT) || !symbol_ptr) return false;
    const auto symbol_size = static_cast<const ElfW(Sym)*>(symbol_ptr)->st_size;
    if (!symbol_size || symbol_size > function.size()) return false;
    const auto registration = function.substr(0, symbol_size);

    auto** table = MidiSourceVtable(source);
    if (!images.midi.Contains(table, (kPosixExtendedIndex + 1) * sizeof(void*), PF_R, PF_X)) return false;
    NativeMidiLayout layout;
    layout.duplicate = {table + kPosixDuplicateIndex, table[kPosixDuplicateIndex]};
    layout.extended = {table + kPosixExtendedIndex, table[kPosixExtendedIndex]};
    if (!VerifyDuplicate(images.midi, images.midi.Function(layout.duplicate.original), options)) return false;
    const auto dispatcher = images.midi.Function(layout.extended.original);
    layout.trim = FindTrim(images.midi, dispatcher);
    if (!layout.trim || !BindItemContext(dispatcher, layout)) return false;
    layout.split_copy_return = FindSplitCopy(images.host, options);
    if (!layout.split_copy_return) return false;
    for (size_t i = 0; i < layout.time.size(); ++i) {
        void* target = host.GetFunc(kTimeNames[i]);
        if (!target || !VerifyTimeFunction(images.host.Function(target), static_cast<TimeCallback>(i))) return false;
        layout.time[i] = FindTimeSlot(images, registration, kTimeNames[i], target);
        if (!layout.time[i].address) return false;
    }
    result = layout;
    return true;
}

} // namespace requiem::midi_editors

#endif
