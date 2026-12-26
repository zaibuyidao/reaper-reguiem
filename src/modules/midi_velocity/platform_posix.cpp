#include "platform.hpp"
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <unistd.h>
#include <vector>

namespace requiem::midi_velocity {
namespace {
bool WriteAll(int file, const void* data, size_t size)
{
    if (!data && size > 0) return false;

    const auto* bytes = static_cast<const uint8_t*>(data);
    while (size > 0) {
        const ssize_t written = write(file, bytes, size);
        if (written < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (written == 0) return false;
        bytes += static_cast<size_t>(written);
        size -= static_cast<size_t>(written);
    }
    return true;
}
} // namespace

bool WriteFileAtomic(const std::filesystem::path& path, const std::string& contents)
{
    std::string temp_template = path.native() + ".tmp.XXXXXX";
    std::vector<char> temp_path(temp_template.begin(), temp_template.end());
    temp_path.push_back('\0');

    const int file = mkstemp(temp_path.data());
    if (file < 0) return false;

    const bool wrote_all = WriteAll(file, contents.data(), contents.size()) &&
        fsync(file) == 0;
    const bool closed = close(file) == 0;
    if (!wrote_all || !closed) {
        unlink(temp_path.data());
        return false;
    }

    if (rename(temp_path.data(), path.c_str()) != 0) {
        unlink(temp_path.data());
        return false;
    }
    return true;
}

bool TrySetMidiEditorDefaultVelocity(void*, int, int)
{
    // Only the public MIDIEditor_SetSetting_int path is available on macOS and Linux.
    return false;
}

} // namespace requiem::midi_velocity
