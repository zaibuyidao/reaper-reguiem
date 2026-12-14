#pragma once
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace silence {
struct Span {
    double begin, end; // Fractions on the original source, in forward order.
    bool atLeast(double seconds,int ms) const {
        // Tolerate sub-nanosecond rounding when normalizing exact sample indices.
        return (end-begin)*seconds+1e-9>=ms/1000.;
    }
};
struct FileStamp {
    uint64_t size, modified;
    bool operator==(const FileStamp& other) const { return size==other.size && modified==other.modified; }
};
struct Analysis {
    double seconds{};
    FileStamp stamp{};
    std::vector<Span> gaps;
};

using Result=std::shared_ptr<const Analysis>;
void init(void* (*getFunc)(const char*));
void shutdown();
void setThresholdDb(int db);
void setPreview(const std::wstring& path);
Result find(const std::wstring& path);
std::optional<Span> gapAt(const std::wstring& path,double fraction,int minimumMs);
std::optional<FileStamp> fileStamp(const std::wstring& path);
void invalidate(const std::wstring& path);
std::string utf8(const std::wstring& path);
}
