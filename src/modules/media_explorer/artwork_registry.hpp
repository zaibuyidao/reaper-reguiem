#pragma once
#include "artwork_catalog.hpp"
#include "explorer_config.hpp"
#include <charconv>
#include <filesystem>
#include <fstream>
#include <unordered_set>

namespace covers {
inline Key databaseScope(const std::filesystem::path& file){
    return digest(file.u8string());
}

// Destructive cache maintenance needs a complete, stable shortcut list.
// A missing .ReaperFileList or disconnected drive says nothing about membership.
struct Registry {
    std::filesystem::path ini;
    std::filesystem::file_time_type modified{};
    std::uintmax_t bytes{};
    std::unordered_set<Key> live;
    std::vector<std::filesystem::path> databases;

    bool unchanged() const {
        std::error_code ec;
        return std::filesystem::last_write_time(ini,ec)==modified && !ec &&
               std::filesystem::file_size(ini,ec)==bytes && !ec;
    }
    bool read(const std::filesystem::path& config,const std::filesystem::path& root){
        if(config.empty() || root.empty())return false;
        ini=config;
        std::error_code ec;
        modified=std::filesystem::last_write_time(ini,ec);
        if(ec)return false;
        bytes=std::filesystem::file_size(ini,ec);
        if(ec || !bytes || bytes>32*1024*1024)return false;
        std::ifstream file(ini,std::ios::binary);
        bool section=false,found=false;
        int count=-1;
        std::unordered_set<int> slots;
        auto number=[](std::string_view text){
            int n{};
            auto end=text.data()+text.size();
            auto result=std::from_chars(text.data(),end,n);
            return result.ec==std::errc{} && result.ptr==end && n>=0 ? n : -1;
        };
        for(std::string line;std::getline(file,line);){
            if(!line.empty() && line.back()=='\r')line.pop_back();
            if(line.compare(0,3,"\xef\xbb\xbf")==0)line.erase(0,3);
            if(line.empty())continue;
            if(line.front()=='['){
                section=line==media::explorerSection;
                if(section && found)return false;
                found|=section;
                continue;
            }
            if(!section)continue;
            std::string_view text=line;
            if(text.substr(0,12)=="NbShortcuts="){
                if(count!=-1 || (count=number(text.substr(12)))<0)return false;
                continue;
            }
            if(text.substr(0,8)!="Shortcut" || text.size()<9 || text[8]<'0' || text[8]>'9')continue;
            auto eq=text.find('=');
            if(eq==text.npos || eq+1==text.size())return false;
            int index=number(text.substr(8,eq-8));
            if(index<0 || !slots.insert(index).second)return false;
            auto value=line.substr(eq+1);
            if(value.find('\0')!=value.npos)return false;
            auto name=std::filesystem::u8path(value);
            auto ext=name.extension().u8string();
            for(auto& c:ext)if(c>='A' && c<='Z')c+=32;
            if(ext!=".reaperfilelist")continue;
            // Protect both relative database shortcuts and explicit file paths.
            live.insert(databaseScope(root/"MediaDB"/name.filename()));
            if(name.is_absolute())live.insert(databaseScope(name));
            if(name.is_absolute() || !name.has_parent_path())
                databases.push_back(name.is_absolute()?name:root/"MediaDB"/name);
        }
        if(!file.eof() || file.bad() || count<0 || slots.size()!=size_t(count))return false;
        for(int i=0;i<count;++i)if(!slots.count(i))return false;
        return unchanged();
    }
};
}
