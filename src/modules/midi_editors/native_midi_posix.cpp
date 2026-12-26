#include "native_midi_posix.h"

#if defined(REQUIEM_NATIVE_MIDI_SUPPORTED) && !defined(_WIN32)

#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <unistd.h>

#ifdef __APPLE__
#include <mach/mach.h>
#include <mach/mach_vm.h>
#endif

namespace requiem::midi_editors {

void** MidiSourceVtable(PCM_source& source)
{
    void** table = nullptr;
    std::memcpy(&table, &source, sizeof(table));
    return table;
}

NativeModule RetainNativeMidiModule(PCM_source& source)
{
    auto** table = MidiSourceVtable(source);
    Dl_info info{};
    if (!table || !dladdr(table, &info) || !info.dli_fname) return nullptr;
    const auto* slash = std::strrchr(info.dli_fname, '/');
#ifdef __APPLE__
    constexpr char midi_name[] = "reaper_midi.dylib";
#else
    constexpr char midi_name[] = "reaper_midi.so";
#endif
    if (std::strcmp(slash ? slash + 1 : info.dli_fname, midi_name) != 0) return nullptr;
    return dlopen(info.dli_fname, RTLD_NOW | RTLD_NOLOAD);
}

void ReleaseNativeMidiModule(NativeModule midi)
{
    dlclose(midi);
}

int MidiMemoryProtection(const void* address, size_t size)
{
    const auto where = reinterpret_cast<uintptr_t>(address);
#ifdef __APPLE__
    mach_vm_address_t start = where;
    mach_vm_size_t length = 0;
    vm_region_basic_info_data_64_t info{};
    mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
    mach_port_t object = MACH_PORT_NULL;
    const auto result = mach_vm_region(mach_task_self(), &start, &length, VM_REGION_BASIC_INFO_64,
        reinterpret_cast<vm_region_info_t>(&info), &count, &object);
    if (object != MACH_PORT_NULL) mach_port_deallocate(mach_task_self(), object);
    if (result != KERN_SUCCESS || start > where || where - start >= length || size > length - (where - start)) return 0;
    return ((info.protection & VM_PROT_READ) ? PROT_READ : 0)
        | ((info.protection & VM_PROT_WRITE) ? PROT_WRITE : 0)
        | ((info.protection & VM_PROT_EXECUTE) ? PROT_EXEC : 0);
#else
    auto* maps = std::fopen("/proc/self/maps", "r");
    if (!maps) return 0;
    char line[512];
    int protection = 0;
    while (std::fgets(line, sizeof(line), maps)) {
        unsigned long long start = 0, end = 0;
        char access[5]{};
        if (std::sscanf(line, "%llx-%llx %4s", &start, &end, access) != 3
            || where < start || where >= end || size > end - where) continue;
        protection = (access[0] == 'r' ? PROT_READ : 0) | (access[1] == 'w' ? PROT_WRITE : 0)
            | (access[2] == 'x' ? PROT_EXEC : 0);
        break;
    }
    std::fclose(maps);
    return protection;
#endif
}

bool ExchangeFunctionSlot(void** slot, void* expected, void* replacement)
{
    const auto address = reinterpret_cast<uintptr_t>(slot);
    if (address % alignof(void*)) return false;
    const int protection = MidiMemoryProtection(slot, sizeof(*slot));
    if (!(protection & PROT_READ) || (protection & PROT_EXEC)) return false;
    const auto replace = [&] {
        return __atomic_compare_exchange_n(slot, &expected, replacement, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    };
    if (protection & PROT_WRITE) return replace();

    const auto page_size = sysconf(_SC_PAGESIZE);
    if (page_size <= 0) return false;
    auto* page = reinterpret_cast<void*>(address - address % static_cast<uintptr_t>(page_size));
    if (mprotect(page, page_size, protection | PROT_WRITE) != 0) return false;
    const bool changed = replace();
    mprotect(page, page_size, protection);
    return changed;
}

} // namespace requiem::midi_editors

#endif
