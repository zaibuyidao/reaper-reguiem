#pragma once
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace media::search_tags {
// A pathname is one literal scope. Leave the rest of REAPER's expression
// intact, including quotes, operators, punctuation and internal whitespace.
struct Filter {
    std::wstring path,search;
    std::vector<std::wstring> previous{};
    struct UcsScope {
        std::wstring label,expression,compact;
    } ucs{};
    struct MetadataScope {
        std::wstring label,expression;
        int searchField{};
        bool leadingPath{};
    } metadata{};
    std::wstring prefix() const {
        std::wstring s;
        for(const auto& term:previous)s+=term+L" OR ";
        return s;
    }
    bool grouped() const {return !path.empty() && !previous.empty();}
    std::wstring query() const {
        auto words=prefix()+search;
        std::wstring scope;
        if(!path.empty())scope=L"\""+path+L"\"";
        if(!ucs.expression.empty()){
            if(!scope.empty())scope+=L' ';
            // Leave space for the keyword group, the path and the terminator.
            auto size=scope.size()+ucs.expression.size()+(metadata.expression.empty()?0:metadata.expression.size()+1)+
                      (words.empty()?0:words.size()+5);
            scope+=size>=512 && !ucs.compact.empty()?ucs.compact:ucs.expression;
        }
        if(!metadata.expression.empty()){
            if(!scope.empty())scope+=L' ';
            scope+=metadata.expression;
        }
        if(scope.empty())return words;
        if(words.empty())return scope;
        // Spaces inside parentheses are significant to REAPER. Both scopes
        // must apply to every alternative, including a manually typed OR.
        if(grouped() || !ucs.expression.empty() || !metadata.expression.empty())return scope+L" ( "+words+L" )";
        return scope+L" "+words;
    }
    void remove(size_t index){
        if(!path.empty()){
            if(!index){path.clear();return;}
            --index;
        }
        if(!ucs.expression.empty()){
            if(!index){ucs={};return;}
            --index;
        }
        if(!metadata.label.empty()){
            if(!index){metadata={};return;}
            --index;
        }
        if(index<previous.size())previous.erase(previous.begin()+index);
        else if(!previous.empty()){
            search=std::move(previous.back());
            previous.pop_back();
        }else search.clear();
    }
    // REAPER reports edits as well as completed searches. Editing the last
    // term of our expression must not create a chip per character.
    Filter accumulate(Filter input,bool fresh) const {
        auto result=*this;
        if(!input.path.empty())result.path=input.path;
        auto& words=input.search;
        if(words.empty())return result;
        auto prior=prefix();
        if(grouped() && words.compare(0,2,L"( ")==0){
            // Some native combo boxes put the caret after the closing
            // parenthesis on a programmatic update. Continue the last term.
            auto original=L"( "+prior+search+L" )";
            if(words.compare(0,original.size(),original)==0)
                words=prior+search+words.substr(original.size());
            else if(words.size()>=4 && words.compare(words.size()-2,2,L" )")==0)
                words=words.substr(2,words.size()-4);
            else if(original.compare(0,words.size(),words)==0)return result;
        }
        if(!prior.empty() && words.compare(0,prior.size(),prior)==0){
            words.erase(0,prior.size());
        }else if(!prior.empty() && !fresh && words+L" "==prior){
            return result;
        }else if(!search.empty()){
            if(words==search)return result;
            if(fresh || !prior.empty() || (words.find(search)!=0 && search.find(words)!=0))
                result.previous.push_back(search);
        }
        if(!words.empty())result.search=std::move(words);
        return result;
    }
};
inline bool absolutePath(std::wstring_view s){
    if(s.empty())return false;
    if(s.front()==L'/' || s.substr(0,2)==L"\\\\")return true;
    return s.size()>=3 && s[1]==L':' && (s[2]==L'\\' || s[2]==L'/') &&
        ((s[0]>=L'a' && s[0]<=L'z') || (s[0]>=L'A' && s[0]<=L'Z'));
}
// Shorten only the painted label. The filter always retains its complete
// value. The supplied measure uses the current search box font.
constexpr int pathTagWidth=300;
template<class Measure>
std::wstring pathLabel(const std::wstring& label,int width,Measure measure){
    if(measure(label)<=width)return label;
    std::wstring prefix=L"Pathname: ...";
    if(measure(prefix)>width-40)prefix=L"...";
    size_t lo=std::wstring_view(L"Pathname: ").size(),hi=label.size();
    while(lo<hi){
        size_t mid=lo+(hi-lo)/2;
        if(measure(prefix+label.substr(mid))<=width)hi=mid;
        else lo=mid+1;
    }
    if(lo<label.size() && label[lo]>=0xdc00 && label[lo]<=0xdfff)++lo;
    return prefix+label.substr(lo);
}
inline Filter parse(std::wstring_view text){
    constexpr auto spaces=L" \t\r\n";
    auto begin=text.find_first_not_of(spaces);
    if(begin==text.npos)return {};
    text=text.substr(begin,text.find_last_not_of(spaces)-begin+1);
    if(absolutePath(text)){
        // An unquoted path can itself contain spaces.
        auto last=text.find_last_of(L"/\\");
        auto word=text.find_first_not_of(spaces,last+1);
        if(word!=text.npos && word>last+1)
            return {std::wstring(text.substr(0,last+1)),std::wstring(text.substr(word))};
        return {std::wstring(text),{}};
    }
    for(auto i=text.find(L'"');i!=text.npos;){
        auto end=text.find(L'"',i+1);
        if(end==text.npos)break;
        auto value=text.substr(i+1,end-i-1);
        if(absolutePath(value) && (!i || text[i-1]==L' ' || text[i-1]==L'\t')){
            auto left=text.substr(0,i);
            left=left.substr(0,left.find_last_not_of(spaces)+1);
            auto right=text.find_first_not_of(spaces,end+1);
            std::wstring words(left);
            if(right!=text.npos){
                if(!words.empty())words+=L' ';
                words+=text.substr(right);
            }
            return {std::wstring(value),words};
        }
        i=text.find(L'"',end+1);
    }
    return {{},std::wstring(text)};
}
}
