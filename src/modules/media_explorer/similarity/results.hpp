#pragma once
#include <filesystem>
namespace requiem { class RowResolver; }

namespace media::similarity::results {
void init(requiem::RowResolver&,const std::filesystem::path& resources,const std::filesystem::path& ini);
void shutdown();
bool active();
bool switching();
std::filesystem::path currentDatabase();
void display();
void update();
void close();
}
