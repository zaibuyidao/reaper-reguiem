#pragma once
#ifdef _WIN32
#include <windows.h>
#endif
#include <map>
#include <string>

namespace requiem {
// Built on the index worker. Only paths with indexed files contribute
// nodes. A trailing separator keeps "Room A" distinct from "Room AB".
struct DatabaseFolder {
    struct Less {
        bool operator()(const std::wstring& a,const std::wstring& b) const {
#ifdef _WIN32
            return CompareStringOrdinal(a.c_str(),-1,b.c_str(),-1,TRUE)==CSTR_LESS_THAN;
#else
            return a<b;
#endif
        }
    };
    std::wstring path;
    std::map<std::wstring,DatabaseFolder,Less> children;
    bool files{};

    void add(const std::wstring& directory){
        if(directory.empty() || directory.find(L'"')!=directory.npos)return;
        const auto slash=directory.back();
        if(slash!=L'/' && slash!=L'\\')return;
        size_t start=0;
        auto node=this;
        // Treat a drive, POSIX root or UNC share as one component.
        size_t end=directory.find(slash);
        if(directory.compare(0,2,L"\\\\")==0){
            auto server=directory.find(slash,2);
            if(server==directory.npos)return;
            end=directory.find(slash,server+1);
        }
        while(end!=directory.npos){
            if(!start || end>start){
                auto label=directory.substr(start,end-start+(!start?1:0));
                auto [it,inserted]=node->children.try_emplace(std::move(label));
                node=&it->second;
                if(inserted)node->path=directory.substr(0,end+1);
            }
            start=end+1;
            end=directory.find(slash,start);
        }
        node->files=true;
    }

    // Skip the shared, unbranched prefix. Keep the common folder itself
    // selectable, including a database with files in just one directory.
    const DatabaseFolder& menuRoot() const {
        auto node=this;
        while(node->children.size()==1){
            auto& child=node->children.begin()->second;
            if(child.files || child.children.size()!=1)break;
            node=&child;
        }
        return *node;
    }
};
}
