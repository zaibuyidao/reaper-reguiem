#include "platform.hpp"
#include <windows.h>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <limits>

namespace requiem::midi_velocity {
namespace {
#if defined(_WIN64)
// Verified with REAPER 7.78/x64. Keep this private REAPER layout detail in the
// Windows platform layer and guard every access with class/value/page checks.
constexpr std::uintptr_t kDefaultVelocityOffset = 0x770;
#endif

#if defined(_WIN64)
bool IsWritableMemory(const void* address, size_t size)
{
    MEMORY_BASIC_INFORMATION memory{};
    if (VirtualQuery(address, &memory, sizeof(memory)) != sizeof(memory)
        || memory.State != MEM_COMMIT) {
        return false;
    }

    const DWORD protection = memory.Protect & 0xFF;
    const bool writable = protection == PAGE_READWRITE
        || protection == PAGE_WRITECOPY
        || protection == PAGE_EXECUTE_READWRITE
        || protection == PAGE_EXECUTE_WRITECOPY;
    if (!writable || (memory.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0) {
        return false;
    }

    const auto begin = reinterpret_cast<std::uintptr_t>(memory.BaseAddress);
    const auto end = begin + memory.RegionSize;
    const auto target = reinterpret_cast<std::uintptr_t>(address);
    return end >= begin && target >= begin && target + size >= target
        && target + size <= end;
}
#endif

bool WriteAll(HANDLE file, const void* data, size_t size)
{
    const auto* bytes = static_cast<const uint8_t*>(data);
    while (size > 0) {
        const DWORD chunk = static_cast<DWORD>(
            std::min<size_t>(size, static_cast<size_t>(std::numeric_limits<DWORD>::max())));
        DWORD written = 0;
        if (!WriteFile(file, bytes, chunk, &written, nullptr) || written != chunk) return false;
        bytes += chunk;
        size -= chunk;
    }
    return true;
}
} // namespace

bool WriteFileAtomic(const std::filesystem::path& path, const std::string& contents)
{
    const auto out_dir = path.parent_path();
    wchar_t temp_path[MAX_PATH]{};
    if (!GetTempFileNameW(out_dir.c_str(), L"REQ", 0, temp_path)) return false;

    HANDLE file = CreateFileW(temp_path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        DeleteFileW(temp_path);
        return false;
    }

    const bool wrote_all = WriteAll(file, contents.data(), contents.size()) &&
        FlushFileBuffers(file);
    CloseHandle(file);
    if (!wrote_all) {
        DeleteFileW(temp_path);
        return false;
    }

    if (!MoveFileExW(temp_path, path.c_str(),
        MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(temp_path);
        return false;
    }
    return true;
}

bool TrySetMidiEditorDefaultVelocity(void* editor_handle,
    int expected_velocity, int requested_velocity)
{
#if defined(_WIN64)
    HWND editor = static_cast<HWND>(editor_handle);
    if (!editor) return false;

    char class_name[64]{};
    if (GetClassNameA(editor, class_name, static_cast<int>(sizeof(class_name))) <= 0
        || std::strcmp(class_name, "REAPERmidieditorwnd") != 0) {
        return false;
    }

    const auto editor_state = static_cast<std::uintptr_t>(
        GetWindowLongPtr(editor, GWLP_USERDATA));
    if (!editor_state || editor_state + kDefaultVelocityOffset < editor_state) {
        return false;
    }

    auto* velocity = reinterpret_cast<int*>(
        editor_state + kDefaultVelocityOffset);
    if (!IsWritableMemory(velocity, sizeof(*velocity))
        || *velocity != expected_velocity) {
        return false;
    }

    *velocity = requested_velocity;
    return true;
#else
    (void)editor_handle;
    (void)expected_velocity;
    (void)requested_velocity;
    return false;
#endif
}

} // namespace requiem::midi_velocity
