#pragma once
#include "state.hpp"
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
std::shared_ptr<const Result> capture(std::wstring& location,std::wstring& address);
void suspend();
bool restore(const std::shared_ptr<const Result>& result,const std::wstring& location,const std::wstring& address);
void finishSwitch();
void releaseTabs();
}
