#pragma once

namespace audition {
// Read-only locations in the host's loaded Media Explorer module. The
// macOS compiler stores the two doubles in separate sections.
struct PreviewRange {
    const void* begin{};
    const void* end{};
};
PreviewRange locatePreviewRange();
}
