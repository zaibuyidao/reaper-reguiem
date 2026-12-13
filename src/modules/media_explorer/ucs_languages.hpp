#pragma once
#include <iterator>

namespace media::ucs {
// Suffixes are the workbook's own identifiers (including tw, ua and kr).
struct Language { const char* code; const char* title; };
inline constexpr Language languages[]={
    {"en","English"}, {"fr","Français"}, {"pl","Polski"}, {"de","Deutsch"},
    {"pt","Português (Portugal)"}, {"pt-br","Português (Brasil)"},
    {"zh","简体中文"}, {"tw","繁體中文"}, {"es","Español"}, {"ja","日本語"},
    {"no","Norsk"}, {"da","Dansk"}, {"sv","Svenska"}, {"fi","Suomi"},
    {"ru","Русский"}, {"ua","Українська"}, {"it","Italiano"}, {"nl","Nederlands"},
    {"tr","Türkçe"}, {"kr","한국어"}, {"ar","العربية"}
};
inline constexpr auto languageCount=std::size(languages);
}
