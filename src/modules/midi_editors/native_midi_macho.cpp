#include "native_midi_posix.h"

#if defined(REQUIEM_NATIVE_MIDI_SUPPORTED) && defined(__APPLE__)

#include <cstring>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <mach-o/nlist.h>
#include <span>
#include <string_view>
#include <vector>

namespace requiem::midi_editors {
namespace {

template <typename T>
T Read(const unsigned char* address)
{
    T result;
    std::memcpy(&result, address, sizeof(result));
    return result;
}

struct MachImage {
    intptr_t slide = 0;
    const segment_command_64* text = nullptr;
    const segment_command_64* linkedit = nullptr;
    const symtab_command* symbols = nullptr;
    const linkedit_data_command* starts = nullptr;
    std::vector<const segment_command_64*> segments;

    bool Load(const mach_header* image, intptr_t address_slide)
    {
        if (!image || image->magic != MH_MAGIC_64) return false;
        slide = address_slide;
        const auto* hdr = reinterpret_cast<const mach_header_64*>(image);
        const auto* position = reinterpret_cast<const unsigned char*>(hdr + 1);
        size_t left = hdr->sizeofcmds;
        for (uint32_t i = 0; i < hdr->ncmds; ++i) {
            if (left < sizeof(load_command)) return false;
            const auto* load = reinterpret_cast<const load_command*>(position);
            if (load->cmdsize < sizeof(*load) || load->cmdsize > left) return false;
            if (load->cmd == LC_SEGMENT_64 && load->cmdsize >= sizeof(segment_command_64)) {
                const auto* segment = reinterpret_cast<const segment_command_64*>(load);
                segments.push_back(segment);
                if (std::strncmp(segment->segname, SEG_TEXT, sizeof(segment->segname)) == 0) text = segment;
                if (std::strncmp(segment->segname, SEG_LINKEDIT, sizeof(segment->segname)) == 0) linkedit = segment;
            } else if (load->cmd == LC_SYMTAB && load->cmdsize >= sizeof(symtab_command)) {
                symbols = reinterpret_cast<const symtab_command*>(load);
            } else if (load->cmd == LC_FUNCTION_STARTS && load->cmdsize >= sizeof(linkedit_data_command)) {
                starts = reinterpret_cast<const linkedit_data_command*>(load);
            }
            left -= load->cmdsize;
            position += load->cmdsize;
        }
        return text && linkedit && symbols && starts;
    }

    bool Contains(const void* pointer, size_t length, int required, int forbidden) const
    {
        const auto address = reinterpret_cast<uintptr_t>(pointer);
        for (const auto* segment : segments) {
            const auto relative = address - (segment->vmaddr + slide);
            if ((segment->initprot & required) == required && !(segment->initprot & forbidden)
                && relative < segment->vmsize && length <= segment->vmsize - relative) return true;
        }
        return false;
    }

    const unsigned char* Linkedit(uint32_t offset, size_t count) const
    {
        if (offset < linkedit->fileoff) return nullptr;
        const auto relative = offset - linkedit->fileoff;
        if (relative > linkedit->filesize || count > linkedit->filesize - relative) return nullptr;
        const auto* pointer = reinterpret_cast<const unsigned char*>(linkedit->vmaddr + slide + relative);
        return Contains(pointer, count, PROT_READ, PROT_EXEC) ? pointer : nullptr;
    }

    void* Symbol(std::string_view name, std::string_view alternate = {}) const
    {
        const auto* entries = Linkedit(symbols->symoff, size_t(symbols->nsyms) * sizeof(nlist_64));
        const auto* buffer = Linkedit(symbols->stroff, symbols->strsize);
        if (!entries || !buffer) return nullptr;
        const auto* strings = reinterpret_cast<const char*>(buffer);
        void* result = nullptr;
        for (size_t i = 0; i < symbols->nsyms; ++i) {
            const auto entry = Read<nlist_64>(entries + i * sizeof(nlist_64));
            if ((entry.n_type & (N_STAB | N_TYPE)) != N_SECT || !entry.n_sect
                || entry.n_un.n_strx >= symbols->strsize) continue;
            const auto* start = strings + entry.n_un.n_strx;
            const auto* end = static_cast<const char*>(std::memchr(start, 0, symbols->strsize - entry.n_un.n_strx));
            if (!end || end == start) continue;
            const std::string_view symbol(start, static_cast<size_t>(end - start));
            if (symbol != name && symbol != alternate) continue;
            if (result) return nullptr;
            result = reinterpret_cast<void*>(entry.n_value + slide);
        }
        return result;
    }

    std::span<const unsigned char> Function(const void* pointer) const
    {
        const auto* data = Linkedit(starts->dataoff, starts->datasize);
        if (!data || !Contains(pointer, 1, PROT_READ | PROT_EXEC, PROT_WRITE)) return {};
        const auto target = reinterpret_cast<uintptr_t>(pointer);
        uintptr_t address = text->vmaddr + slide;
        for (size_t i = 0; i < starts->datasize;) {
            uint64_t delta = 0;
            bool complete = false;
            for (unsigned shift = 0; shift < 63 && i < starts->datasize; shift += 7) {
                const auto byte = data[i++];
                delta |= uint64_t(byte & 0x7f) << shift;
                if (!(byte & 0x80)) { complete = true; break; }
            }
            if (!complete || !delta || address > UINTPTR_MAX - delta) break;
            if (address == target && Contains(pointer, delta, PROT_READ | PROT_EXEC, PROT_WRITE)) {
                return {static_cast<const unsigned char*>(pointer), static_cast<size_t>(delta)};
            }
            address += delta;
            if (address > target) break;
        }
        return {};
    }
};

bool References(std::span<const unsigned char> code, const void* what, bool call)
{
    const auto wanted = reinterpret_cast<uintptr_t>(what);
#if defined(__aarch64__)
    for (size_t i = 0; i + 4 <= code.size(); i += 4) {
        const auto* instruction = code.data() + i;
        const auto word = Read<uint32_t>(instruction);
        const auto pc = reinterpret_cast<uintptr_t>(instruction);
        if (call && ((word & 0x7c000000) == 0x14000000)) {
            const auto delta = static_cast<int32_t>(word << 6) >> 4;
            if (pc + delta == wanted) return true;
        }
        if (call || (word & 0x9f000000) != 0x90000000) continue; // ADRP
        const unsigned reg = word & 31;
        const uint32_t bits = (((word >> 5) & 0x7ffff) << 2) | ((word >> 29) & 3);
        const auto pages = (static_cast<int32_t>(bits << 11) >> 11);
        const auto page = (pc & ~uintptr_t{0xfff}) + int64_t(pages) * 4096;
        for (size_t distance = 4; distance <= 20 && i + distance + 4 <= code.size(); distance += 4) {
            const auto next = Read<uint32_t>(instruction + distance);
            if ((next & 0xffc00000) == 0xf9400000 && ((next >> 5) & 31) == reg // LDR Xt, [Xn, offset]
                && page + ((next >> 10) & 0xfff) * 8 == wanted) return true;
        }
    }
#else
    for (size_t i = 0; i + (call ? 5 : 7) <= code.size(); ++i) {
        const auto* instruction = code.data() + i;
        if (call) {
            if (instruction[0] != 0xe8 && instruction[0] != 0xe9) continue;
            if (reinterpret_cast<uintptr_t>(instruction + 5) + Read<int32_t>(instruction + 1) == wanted) return true;
        } else if ((instruction[0] & 0xf8) == 0x48 && instruction[1] == 0x8b && (instruction[2] & 0xc7) == 0x05) {
            if (reinterpret_cast<uintptr_t>(instruction + 7) + Read<int32_t>(instruction + 3) == wanted) return true;
        }
    }
#endif
    return false;
}

const void* FindSplitCopy(const MachImage& image, const int* options)
{
    const auto* split = image.Symbol(
        "__Z16SplitItemsAtTimeP10ReaProjectdiiiibbP9MediaItemPS2_P14WDL_AssocArrayIiiEdiP11WDL_PtrListIS1_E");
    const auto* duplicate = image.Symbol("__ZNK9MediaItem18DuplicateWithTakesEibb");
    const auto* duplicate_take = image.Symbol("__ZNK14MediaItem_Take9DuplicateEP9MediaItemb");
    const auto code = image.Function(split);
    const auto take_code = image.Function(duplicate_take);
    if (code.empty() || image.Function(duplicate).empty() || take_code.empty()
        || !References(image.Function(duplicate), duplicate_take, true)) return nullptr;

#if defined(__aarch64__)
    constexpr uint32_t source_duplicate[] = {0xf9400008, 0xf9400908, 0xd63f0100};
    bool calls_source = false;
    for (size_t i = 0; i + sizeof(source_duplicate) <= take_code.size(); i += 4) {
        if (std::memcmp(take_code.data() + i, source_duplicate, sizeof(source_duplicate)) == 0) {
            calls_source = true;
            break;
        }
    }
    if (!calls_source) return nullptr;
    const auto address_page = [](const unsigned char* at, uint32_t word) {
        const uint32_t bits = (((word >> 5) & 0x7ffff) << 2) | ((word >> 29) & 3);
        const auto pages = static_cast<int32_t>(bits << 11) >> 11;
        return (reinterpret_cast<uintptr_t>(at) & ~uintptr_t{0xfff}) + int64_t(pages) * 4096;
    };
    const unsigned char* result = nullptr;
    const auto wanted = reinterpret_cast<uintptr_t>(options);
    for (size_t i = 0; i + 64 <= code.size(); i += 4) {
        const auto* p = code.data() + i;
        const auto word = [p](size_t offset) { return Read<uint32_t>(p + offset); };
        const uint32_t page = word(0), add = word(4), call = word(36), restore = word(52), store = word(60);
        if ((page & 0x9f00001f) != 0x90000009 || (add & 0xffc003ff) != 0x91000129
            || word(8) != 0xb9400137 || word(12) != 0x321f02e8 || word(16) != 0xb9000128
            || word(20) != 0xaa1c03e0 || word(24) != 0x12800001
            || word(28) != 0xb94067e2 || word(32) != 0x52800003
            || (call & 0xfc000000) != 0x94000000 || !References({p + 36, 4}, duplicate, true)
            || (restore & 0x9f00001f) != 0x90000008 || word(56) != 0xd503201f
            || (store & 0xffc003ff) != 0xb9000117
            || address_page(p, page) + ((add >> 10) & 0xfff) != wanted
            || address_page(p + 52, restore) + ((store >> 10) & 0xfff) * 4 != wanted) continue;
        if (result) return nullptr;
        result = p + 40;
    }
#else
    constexpr unsigned char source_duplicate[] = {0x48, 0x8b, 0x07, 0xff, 0x50, 0x10};
    bool calls_source = false;
    for (size_t i = 0; i + sizeof(source_duplicate) <= take_code.size(); ++i) {
        if (std::memcmp(take_code.data() + i, source_duplicate, sizeof(source_duplicate)) == 0) {
            calls_source = true;
            break;
        }
    }
    if (!calls_source) return nullptr;
    constexpr unsigned char set_flag_and_args[] = {
        0x48, 0x89, 0xdf, 0x8b, 0x19, 0x89, 0xd8, 0x83, 0xc8, 0x02, 0x89, 0x01,
        0x0f, 0xb6, 0x55, 0x10, 0xbe, 0xff, 0xff, 0xff, 0xff, 0x31, 0xc9, 0xe8
    };
    const auto rip = [](const unsigned char* displacement) {
        return reinterpret_cast<const void*>(reinterpret_cast<uintptr_t>(displacement + 4)
            + Read<int32_t>(displacement));
    };
    const unsigned char* result = nullptr;
    for (size_t i = 0; i + 77 <= code.size(); ++i) {
        const auto* p = code.data() + i;
        if (p[0] != 0x48 || p[1] != 0x8d || p[2] != 0x0d || rip(p + 3) != options
            || std::memcmp(p + 7, set_flag_and_args, sizeof(set_flag_and_args)) != 0
            || rip(p + 31) != duplicate
            || p[68] != 0x48 || p[69] != 0x8d || p[70] != 0x05 || rip(p + 71) != options
            || p[75] != 0x89 || p[76] != 0x18) continue;
        if (result) return nullptr;
        result = p + 35;
    }
#endif
    return result;
}

struct TimeSymbol {
    const char* api;
    const char* slot;
    const char* exported;
    const char* local;
};

constexpr TimeSymbol kTimeSymbols[] = {
    {"ProjectTimeToSourceTime", "_ProjectTimeToSourceTime",
        "__Z23ProjectTimeToSourceTimeP10PCM_sourcePvS1_PdPb", "__ZL23ProjectTimeToSourceTimeP10PCM_sourcePvS1_PdPb"},
    {"SourceTimeToProjectTime", "_SourceTimeToProjectTime",
        "__Z23SourceTimeToProjectTimeP10PCM_sourcePvS1_Pd", "__ZL23SourceTimeToProjectTimeP10PCM_sourcePvS1_Pd"},
    {"GetSourcePositioningInfo", "_GetSourcePositioningInfo",
        "__Z24GetSourcePositioningInfoP10PCM_sourcePvS1_PdS2_S2_S2_Pb", "__ZL24GetSourcePositioningInfoP10PCM_sourcePvS1_PdS2_S2_S2_Pb"},
    {"GetSourceTransformInfo", "_GetSourceTransformInfo",
        "__Z22GetSourceTransformInfoP10PCM_sourcePvS1_PdS2_", "__ZL22GetSourceTransformInfoP10PCM_sourcePvS1_PdS2_"},
};

bool ReadableData(const MachImage& image, const void* address, size_t size)
{
    const int protection = MidiMemoryProtection(address, size);
    return address && image.Contains(address, size, PROT_READ, PROT_EXEC)
        && (protection & (PROT_READ | PROT_EXEC)) == PROT_READ;
}

} // namespace

bool ResolveNativeMidiLayout(NativeModule module, reaper_plugin_info_t& host, PCM_source& source,
    const int* options, NativeMidiLayout& result)
{
    const auto* entry = dlsym(module, "ReaperPluginEntry");
    Dl_info location{};
    if (!entry || !dladdr(entry, &location)) return false;
    MachImage executable, midi;
    if (!executable.Load(_dyld_get_image_header(0), _dyld_get_image_vmaddr_slide(0))) return false;
    for (uint32_t i = 1; i < _dyld_image_count(); ++i) {
        const auto* header = _dyld_get_image_header(i);
        if (header != location.dli_fbase) continue;
        if (!midi.Load(header, _dyld_get_image_vmaddr_slide(i))) return false;
        break;
    }
    if (!midi.text || midi.Function(entry).empty() || midi.Symbol("_ReaperPluginEntry") != entry
        || executable.Symbol("_g_config_trimmidionsplit") != options
        || !ReadableData(executable, options, sizeof(*options))) return false;

    auto** table = MidiSourceVtable(source);
    if (!ReadableData(midi, table, (kPosixExtendedIndex + 1) * sizeof(void*))) return false;
    NativeMidiLayout layout;
    layout.split_copy_return = FindSplitCopy(executable, options);
    if (!layout.split_copy_return) return false;
    layout.duplicate = {table + kPosixDuplicateIndex, table[kPosixDuplicateIndex]};
    layout.extended = {table + kPosixExtendedIndex, table[kPosixExtendedIndex]};
    if (layout.duplicate.original != midi.Symbol("__ZN19PCM_source_midifile9DuplicateEv")
        || layout.extended.original != midi.Symbol("__ZN19PCM_source_midifile8ExtendedEiPvS0_S0_")) return false;
    layout.trim = midi.Symbol("__ZN19PCM_source_midifile12TrimMaterialEiidddd");
    const auto* config = midi.Symbol("_g_config_trimmidionsplit");
    if (!ReadableData(midi, config, sizeof(void*)) || *static_cast<const void* const*>(config) != options
        || !References(midi.Function(layout.duplicate.original), config, false)
        || midi.Function(layout.trim).empty() || !References(midi.Function(layout.extended.original), layout.trim, true)) return false;

    for (size_t i = 0; i < layout.time.size(); ++i) {
        const auto& rule = kTimeSymbols[i];
        void* original = executable.Symbol(rule.exported, rule.local);
        auto** slot = static_cast<void**>(midi.Symbol(rule.slot));
        if (executable.Function(original).empty() || !ReadableData(midi, slot, sizeof(*slot)) || *slot != original) return false;
        if (void* declared = host.GetFunc(rule.api); declared && declared != original) return false;
        layout.time[i] = {slot, original};
    }
    result = layout;
    return true;
}

} // namespace requiem::midi_editors

#endif
