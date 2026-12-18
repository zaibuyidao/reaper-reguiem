#pragma once
#include "client.hpp"
#include <map>

namespace eleven {
// Only reproducible audio settings belong here. Never serialize a Request or credentials.
struct Recording {
    std::string text,original,model,voice,cast,batch;
    int line=1,version=1,percent=30;
    double seconds=-1,speed=1;
    bool loop{},polish{},favorite{},removed{},picked{};
    void apply(Request&)const;
};
struct Row {
    std::vector<fs::path> versions;
    fs::path selected;
};
struct Journal {
    std::map<fs::path,Recording> records;
    std::string draft;
    fs::path last;
    bool autoplay{};
    int count=1;
    const Recording& get(const fs::path&)const;
    bool sameCue(const fs::path&,const fs::path&)const;
    int nextVersion(const fs::path&)const;
    void pick(const fs::path&);
    std::vector<Row> rows(const std::vector<fs::path>&,bool voice,bool favorites=false)const;
    bool load(const fs::path&);
    bool save()const;
private:
    fs::path storage;
};
}
