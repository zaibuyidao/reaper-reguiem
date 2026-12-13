#pragma once
#include "ucs_reader.hpp"

namespace media::ucs {
Catalog convertWorkbook(const std::filesystem::path& file,const std::filesystem::path& csv);
struct DownloadResult {
    Catalog catalog;
    const char* error{};
};
DownloadResult download(const std::filesystem::path& destination,bool replace);
}
