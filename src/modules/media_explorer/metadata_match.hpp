#pragma once
#include <algorithm>
#include <map>
#include <string>
#include <vector>

namespace media::right_sidebar {
// REAPER indexes text tags, but not values such as channel count or
// duration. Represent a match in the current results as file types with
// exceptions, or an explicit list of files, whichever is shorter.
class MetadataMatch {
    struct File {
        std::wstring name,token;
    };
    struct Set {
        bool overflow=false;
        std::vector<File> files;
        bool full() const {return overflow || files.size()==48;}
        void add(std::wstring name){
            if(full() || name.empty() || name.find(L'"')!=name.npos){
                overflow=true;
                return;
            }
            // Prefer a short ASCII folder + track prefix for non-ASCII
            // names. Only keep it if a second pass proves it unambiguous.
            auto start=name.find_last_of(L"\\/");
            std::wstring token;
            if(start!=name.npos && start>0){
                auto from=name.find_last_of(L"\\/",start-1);
                if(from!=name.npos){
                    auto end=start+1;
                    while(end<name.size() && name[end]>=L'0' && name[end]<=L'9')++end;
                    if(end>start+1 && end<name.size() && name[end]==L'.' &&
                       std::all_of(name.begin()+from,name.begin()+start,[](wchar_t c){return c<128;}))
                        token=name.substr(from,end-from+1);
                }
            }
            files.push_back({std::move(name),std::move(token)});
        }
    };
    struct Group {
        Set yes,no;
        bool exclude() const {return yes.overflow || (!no.overflow && no.files.size()<yes.files.size());}
        Set& terms(){return exclude()?no:yes;}
    };
    std::map<std::wstring,Group> groups;
public:
    template<class GetName>
    bool add(const std::wstring& type,bool match,GetName name){
        if(type.empty() || type.find_first_not_of(L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789")!=type.npos)
            return !match;
        auto& group=groups[type];
        auto& set=match?group.yes:group.no;
        if(set.full())set.overflow=true;
        else set.add(name());
        return groups.size()<=128 && !(group.yes.overflow && group.no.overflow);
    }
    bool needsCheck(){
        for(auto& pair:groups)
            for(auto& file:pair.second.terms().files)if(!file.token.empty())return true;
        return false;
    }
    void check(const std::wstring& type,const std::wstring& name){
        auto group=groups.find(type);
        if(group==groups.end())return;
        for(auto& file:group->second.terms().files){
            if(!file.token.empty() && name!=file.name && name.find(file.token)!=name.npos)
                file.token.clear();
        }
    }
    std::wstring expression(){
        std::wstring result;
        for(auto& [type,g]:groups){
            bool exclude=g.exclude();
            std::wstring terms;
            if(exclude)terms=L"\"."+type+L"$\"";
            for(auto& file:g.terms().files){
                if(!terms.empty())terms+=exclude?L" NOT ":L" OR ";
                terms+=L"\""+(file.token.empty()?file.name+L"$":file.token)+L"\"";
            }
            if(terms.empty())continue;
            if(!result.empty())result+=L" OR ";
            result+=L"( "+terms+L" )";
        }
        if(result.find(L" ) OR ( ")!=result.npos)result=L"( "+result+L" )";
        return result;
    }
};
}
