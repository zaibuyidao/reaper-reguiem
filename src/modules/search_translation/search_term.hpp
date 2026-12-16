#pragma once
#include <string>

namespace translation {
// Model output must be a literal library phrase, never a path or an expression.
inline bool literalTerm(const std::string& term){
    if(term.empty() || term.find_first_of("\"()|^$*?<>:/\\")!=term.npos || term.front()=='-')return false;
    for(unsigned char c:term)if(c<32 || c==127)return false;
    auto words=" "+term+" ";
    for(auto token:{" OR "," AND "," NOT "," -"})
        if(words.find(token)!=words.npos)return false;
    return true;
}
}
