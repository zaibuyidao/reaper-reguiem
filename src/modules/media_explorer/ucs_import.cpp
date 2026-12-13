#include "ucs_import.hpp"
#include "miniz.h"
#include "tinyxml2.h"
#include <algorithm>
#include <charconv>
#include <fstream>
#include <string_view>
#include <utility>

namespace media::ucs {
namespace {
using namespace tinyxml2;
struct Workbook {
    mz_zip_archive zip{};
    ~Workbook(){if(zip.m_pState)mz_zip_reader_end(&zip);}

    bool xml(const char* name,XMLDocument& doc){
        int index=mz_zip_reader_locate_file(&zip,name,nullptr,0);
        mz_zip_archive_file_stat info{};
        if(index<0 || !mz_zip_reader_file_stat(&zip,index,&info) ||
           !info.m_uncomp_size || info.m_uncomp_size>16*1024*1024)return false;
        std::string data(size_t(info.m_uncomp_size),'\0');
        return mz_zip_reader_extract_to_mem(&zip,index,data.data(),data.size(),0) &&
               doc.Parse(data.data(),data.size())==XML_SUCCESS && doc.RootElement();
    }
};
std::string text(const XMLElement* node){
    if(!node)return {};
    if(auto t=node->FirstChildElement("t"))return t->GetText()?t->GetText():"";
    std::string result;
    for(auto r=node->FirstChildElement("r");r;r=r->NextSiblingElement("r")){
        auto t=r->FirstChildElement("t");
        if(t && t->GetText())result+=t->GetText();
    }
    return result;
}
std::string cell(const XMLElement* c,const std::vector<std::string>& strings){
    if(c->Attribute("t","inlineStr"))return text(c->FirstChildElement("is"));
    auto value=c->FirstChildElement("v");
    if(!value || !value->GetText())return {};
    if(!c->Attribute("t","s"))return value->GetText();
    std::string_view s=value->GetText();
    size_t i{};
    auto end=s.data()+s.size();
    auto p=std::from_chars(s.data(),end,i);
    return p.ec==std::errc{} && p.ptr==end && i<strings.size()?strings[i]:std::string{};
}

// Excel column references continue after Z with AA, AB, ...
int column(const XMLElement* cell){
    auto p=cell->Attribute("r");
    if(!p)return 0;
    int n=0;
    while(*p>='A' && *p<='Z'){
        n=26*n+(*p++-'A'+1);
        if(n>16384)return 0;
    }
    return *p>='0' && *p<='9'?n:0;
}

void writeField(std::ostream& output,const std::string& value){
    if(value.find_first_of(",\"\r\n")==value.npos){
        output<<value;
        return;
    }
    output.put('"');
    for(char c:value){
        if(c=='"')output.put('"');
        output.put(c);
    }
    output.put('"');
}
}

Catalog convertWorkbook(const std::filesystem::path& file,const std::filesystem::path& csv){
    std::ifstream input(file,std::ios::binary|std::ios::ate);
    auto bytes=input.tellg();
    if(bytes<=0 || bytes>16*1024*1024)return {};
    std::vector<char> data(static_cast<size_t>(bytes));
    if(!input.seekg(0).read(data.data(),std::streamsize(data.size())))return {};
    Workbook book;
    if(!mz_zip_reader_init_mem(&book.zip,data.data(),data.size(),0))return {};

    std::vector<std::string> strings;
    XMLDocument doc;
    if(book.xml("xl/sharedStrings.xml",doc)){
        for(auto s=doc.RootElement()->FirstChildElement("si");s;s=s->NextSiblingElement("si"))
            strings.push_back(text(s));
    }
    if(!book.xml("xl/worksheets/sheet1.xml",doc))return {};
    auto sheet=doc.RootElement()->FirstChildElement("sheetData");
    if(!sheet)return {};

    std::ofstream output(csv,std::ios::binary);
    if(!output)return {};
    output<<"\xef\xbb\xbf";
    size_t width=0,count=0;
    for(auto row=sheet->FirstChildElement("row");row;row=row->NextSiblingElement("row")){
        std::vector<std::string> fields(width);
        for(auto c=row->FirstChildElement("c");c;c=c->NextSiblingElement("c")){
            auto value=cell(c,strings);
            if(value.empty())continue;
            auto col=column(c);
            if(col<=0 || col>512)return {};
            if(size_t(col)>fields.size())fields.resize(col);
            fields[col-1]=std::move(value);
        }
        if(!width){
            // The workbook has version notes above the header.
            if(fields.size()<3 || fields[0]!="Category" || fields[1]!="SubCategory" ||
               fields[2]!="CatID")continue;
            width=fields.size();
        }else{
            if(fields[0].empty() && fields[1].empty() && fields[2].empty())continue;
            if(fields.size()!=width)return {};
            ++count;
        }
        for(size_t i=0;i<width;++i){
            if(i)output.put(',');
            writeField(output,fields[i]);
        }
        output<<"\r\n";
        if(!output || output.tellp()>16*1024*1024)return {};
    }
    output.close();
    if(!output || !count)return {};

    // Reopen with the runtime reader before replacing a working list. Reject
    // partial downloads and single-language exports even if they parse.
    auto catalog=read(csv);
    std::array<bool,languageCount-1> translated{};
    size_t verified=0;
    for(auto& category:catalog){
        for(auto& sub:category.children){
            ++verified;
            for(size_t i=0;i<translated.size();++i)
                if(!category.translations[i].empty() && !sub.translations[i].empty())translated[i]=true;
        }
    }
    if(count!=verified || std::find(translated.begin(),translated.end(),false)!=translated.end())return {};
    return catalog;
}
}
