#pragma once
namespace media {
#ifdef _WIN32
inline constexpr char explorerSection[]="[reaper_explorer]";
#else
inline constexpr char explorerSection[]="[reaper_sexplorer]";
#endif
}
