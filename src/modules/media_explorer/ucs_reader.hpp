#pragma once
#include "ucs_languages.hpp"
#include <array>
#include <filesystem>
#include <string>
#include <vector>

namespace media::ucs {
inline constexpr char filename[]="_categorylist.csv";
struct Label {
    std::string name;
    std::array<std::string,languageCount-1> translations{};
    const std::string& text(size_t language) const {
        if(language && language<languageCount && !translations[language-1].empty())
            return translations[language-1];
        return name;
    }
};
struct SubCategory : Label {
    std::string catId;
};
struct Category : Label {
    std::vector<SubCategory> children;
    std::string uniquePrefix{};
};
// Preserve workbook indices when the sidebar shows a subset of a category.
struct Match {
    size_t category;
    std::vector<size_t> children;
};
using Catalog=std::vector<Category>;
Catalog read(const std::filesystem::path& file);
std::vector<Match> filter(const Catalog& catalog,std::string query,size_t language);
}
