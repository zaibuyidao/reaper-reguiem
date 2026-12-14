#pragma once
#include "artwork_catalog.hpp"
#include "explorer_config.hpp"
#include <charconv>
#include <filesystem>
#include <fstream>
#include <map>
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
    std::map<std::filesystem::path,std::string> titles;

    std::string title(const std::filesystem::path& file) const {
        auto it=titles.find(file);
        return it!=titles.end()?it->second:"DB: "+file.stem().u8string();
    }

    bool unchanged() const {
        std::error_code ec;
        return std::filesystem::last_write_time(ini,ec)==modified && !ec &&
               std::filesystem::file_size(ini,ec)==bytes && !ec;
    }
    bool read(const std::filesystem::path& config,const std::filesystem::path& root){
        return parse(config,root,true);
    }
    // Indexing only needs positive matches. Never use a partial list as
    // evidence that another database was removed from Media Explorer.
    bool readForIndex(const std::filesystem::path& config,const std::filesystem::path& root){
        return parse(config,root,false);
    }
private:
    bool parse(const std::filesystem::path& config,const std::filesystem::path& root,bool strict){
        live.clear();
        databases.clear();
        titles.clear();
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
        std::map<int,std::string> slots,labels;
        auto trim=[](std::string_view text){
            auto start=text.find_first_not_of(" \t");
            if(start==text.npos)return std::string_view{};
            return text.substr(start,text.find_last_not_of(" \t")-start+1);
        };
        auto lower=[](std::string_view text){
            std::string result(text);
            for(auto& c:result)if(c>='A' && c<='Z')c+='a'-'A';
            return result;
        };
        auto number=[](std::string_view text){
            int n{};
            auto end=text.data()+text.size();
            auto result=std::from_chars(text.data(),end,n);
            return result.ec==std::errc{} && result.ptr==end && n>=0 ? n : -1;
        };
        for(std::string line;std::getline(file,line);){
            if(!line.empty() && line.back()=='\r')line.pop_back();
            if(line.compare(0,3,"\xef\xbb\xbf")==0)line.erase(0,3);
            auto text=trim(line);
            if(text.empty())continue;
            if(text.front()=='['){
                section=lower(text)==media::explorerSection;
                if(section && found && strict)return false;
                found|=section;
                continue;
            }
            if(!section)continue;
            auto eq=text.find('=');
            auto key=lower(trim(text.substr(0,eq)));
            auto value=eq==text.npos?std::string_view{}:trim(text.substr(eq+1));
            if(key=="nbshortcuts"){
                int n=value.empty()?-1:number(value);
                if(strict && (count!=-1 || n<0))return false;
                if(n>=0)count=n;
                continue;
            }
            if(key.compare(0,8,"shortcut")!=0 || key.size()<9)continue;
            // ShortcutT<n> is the sidebar caption for Shortcut<n>. These
            // records can be out of order and do not count as shortcuts.
            bool titleKey=key[8]=='t';
            if(titleKey && strict)continue;
            size_t first=titleKey?9:8;
            if(first>=key.size() || key[first]<'0' || key[first]>'9')continue;
            int index=number(std::string_view(key).substr(first));
            if(value.size()>=2 && value.front()=='"' && value.back()=='"')
                value=value.substr(1,value.size()-2);
            if(index<0 || value.empty() || value.find('\0')!=value.npos){
                if(strict)return false;
                continue;
            }
            if(titleKey)labels[index]=value;
            else if(!slots.emplace(index,value).second && strict)return false;
        }
        if(!file.eof() || file.bad() || !found || !unchanged())return false;
        if(strict && (count<0 || slots.size()!=size_t(count)))return false;
        // NbShortcuts may occur after the entries. Ignore stale slots past
        // its boundary even when they still refer to real database files.
        for(auto& [index,value]:slots){
            if(count>=0 && index>=count){
                if(strict)return false;
                break;
            }
            auto dot=value.rfind('.');
            if(dot==value.npos || lower(std::string_view(value).substr(dot))!=".reaperfilelist")continue;
            std::filesystem::path name;
            try{name=std::filesystem::u8path(value);}
            catch(const std::exception&){
                if(strict)return false;
                continue;
            }
            // Protect both relative database shortcuts and explicit file paths.
            live.insert(databaseScope(root/"MediaDB"/name.filename()));
            if(name.is_absolute())live.insert(databaseScope(name));
            if(name.is_absolute() || !name.has_parent_path()){
                databases.push_back(name.is_absolute()?name:root/"MediaDB"/name);
                auto label=labels.find(index);
                if(label!=labels.end())titles.emplace(databases.back(),label->second);
            }
        }
        return true;
    }
};
}
