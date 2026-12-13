#include "ucs_reader.hpp"
#include <algorithm>
#include <fstream>
#include <string_view>
#include <unordered_set>
#include <utility>

namespace media::ucs {
namespace {
using Row=std::vector<std::string>;

// A quoted field can include commas, line breaks and doubled quotes.
bool nextRow(std::string_view& data,Row& row){
    row.clear();
    for(;;){
        if(row.size()>=512)return false;
        auto& value=row.emplace_back();
        if(!data.empty() && data.front()=='"'){
            data.remove_prefix(1);
            for(;;){
                auto end=data.find('"');
                if(end==data.npos)return false;
                value.append(data.data(),end);
                data.remove_prefix(end+1);
                if(data.empty() || data.front()!='"')break;
                value.push_back('"');
                data.remove_prefix(1);
            }
        }else{
            auto end=data.find_first_of(",\r\n\"");
            value=data.substr(0,end);
            data.remove_prefix(value.size());
        }
        if(data.empty())return true;
        char separator=data.front();
        data.remove_prefix(1);
        if(separator=='\r' && !data.empty() && data.front()=='\n')data.remove_prefix(1);
        if(separator!=',')return separator=='\r' || separator=='\n';
    }
}
}

Catalog read(const std::filesystem::path& file){
    std::ifstream input(file,std::ios::binary|std::ios::ate);
    auto bytes=input.tellg();
    if(bytes<=0 || bytes>16*1024*1024)return {};
    std::string buffer(static_cast<size_t>(bytes),'\0');
    if(!input.seekg(0).read(buffer.data(),std::streamsize(buffer.size())))return {};
    std::string_view data=buffer;
    if(data.substr(0,3)=="\xef\xbb\xbf")data.remove_prefix(3);
    if(data.find('\0')!=data.npos)return {};

    Row header,row;
    if(!nextRow(data,header) || header.size()<3 ||
       header[0]!="Category" || header[1]!="SubCategory" || header[2]!="CatID")return {};
    auto index=[&](const std::string& key){
        return size_t(std::find(header.begin(),header.end(),key)-header.begin());
    };
    std::array<std::pair<size_t,size_t>,languageCount-1> columns{};
    for(size_t i=1;i<languageCount;++i){
        std::string suffix=languages[i].code;
        columns[i-1]={index("Category_"+suffix),index("SubCategory_"+suffix)};
    }

    Catalog catalog;
    std::unordered_set<std::string> ids;
    while(!data.empty()){
        if(!nextRow(data,row))return {};
        if(row.size()==1 && row.front().empty())continue;
        if(row.size()!=header.size())return {};
        auto& name=row[0];
        auto& child=row[1];
        auto& id=row[2];
        if(name.empty() || child.empty() || id.empty() || !ids.insert(id).second)return {};
        // Only literal UCS identifiers can be embedded in REAPER expressions.
        if(id.size()>64 || id.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789")!=id.npos)
            return {};
        if(name.size()>256 || child.size()>256 || catalog.size()>512)return {};
        if(catalog.empty() || catalog.back().name!=name)catalog.emplace_back().name=std::move(name);
        auto& parent=catalog.back();
        auto& sub=parent.children.emplace_back();
        sub.name=std::move(child);
        sub.catId=std::move(id);
        for(size_t i=0;i<columns.size();++i){
            auto [a,b]=columns[i];
            if(a<row.size() && parent.translations[i].empty())parent.translations[i]=row[a];
            if(b<row.size())sub.translations[i]=std::move(row[b]);
        }
    }
    // Large categories can exceed Media Explorer's query buffer. Only use
    // a shorter prefix if it covers exactly this category in the workbook.
    for(auto& category:catalog){
        auto prefix=category.children.front().catId;
        for(const auto& sub:category.children){
            while(!prefix.empty() && sub.catId.compare(0,prefix.size(),prefix)!=0)prefix.pop_back();
        }
        if(prefix.size()<3 || category.children.size()<2)continue;
        auto upper=[](char c){return c>='a' && c<='z'?char(c-'a'+'A'):c;};
        bool shared=false;
        for(const auto& other:catalog){
            if(&other==&category)continue;
            for(const auto& sub:other.children){
                if(sub.catId.size()>=prefix.size() &&
                   std::equal(prefix.begin(),prefix.end(),sub.catId.begin(),
                              [&](char a,char b){return upper(a)==upper(b);})){
                    shared=true;
                    break;
                }
            }
            if(shared)break;
        }
        if(!shared)category.uniquePrefix=std::move(prefix);
    }
    return catalog;
}

std::vector<Match> filter(const Catalog& catalog,std::string query,size_t language){
    auto upper=[](char c){return c>='a' && c<='z'?char(c-'a'+'A'):c;};
    std::transform(query.begin(),query.end(),query.begin(),upper);
    auto matches=[&](const std::string& name){
        return std::search(name.begin(),name.end(),query.begin(),query.end(),
                           [&](char a,char b){return upper(a)==b;})!=name.end();
    };
    auto includes=[&](const Label& label){
        return matches(label.name) || (language && matches(label.text(language)));
    };
    std::vector<Match> result;
    for(size_t i=0;i<catalog.size();++i){
        const auto& category=catalog[i];
        bool all=includes(category);
        Match group{i,{}};
        for(size_t j=0;j<category.children.size();++j)
            if(all || includes(category.children[j]))group.children.push_back(j);
        if(!group.children.empty())result.push_back(std::move(group));
    }
    return result;
}
}

