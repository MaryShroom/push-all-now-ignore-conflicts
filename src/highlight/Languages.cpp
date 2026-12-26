#include "Languages.h"

#ifdef PANIC_HAVE_TREE_SITTER

#include <algorithm>
#include <cctype>
#include <vector>

extern "C" {
const TSLanguage *tree_sitter_c(void);
const TSLanguage *tree_sitter_cpp(void);
}

namespace panic_queries {
extern const std::string_view c_common;
extern const std::string_view c_only;
extern const std::string_view cpp_extra;
}

namespace highlight {
namespace {

struct Entry {
    Language language;
    std::vector<std::string_view> extensions; // lower case, with the dot
};

const std::vector<Entry> &entries()
{
    static const std::vector<Entry> all = [] {
        std::vector<Entry> list;
        list.push_back({Language{"c", &tree_sitter_c, std::string(panic_queries::c_common) + "\n" +
                                                          std::string(panic_queries::c_only)},
                        {".c"}});
        // .h is C++: most headers in a project that has C++ are, and the C++
        // grammar reads C headers fine.
        list.push_back({Language{"cpp", &tree_sitter_cpp, std::string(panic_queries::c_common) + "\n" +
                                                              std::string(panic_queries::cpp_extra)},
                        {".cpp", ".cc", ".cxx", ".c++", ".h", ".hh", ".hpp", ".hxx", ".h++", ".ipp", ".inl", ".tpp"}});
        return list;
    }();
    return all;
}

} // namespace

const Language *languageByName(std::string_view name)
{
    for (const Entry &entry : entries()) {
        if (entry.language.name == name)
            return &entry.language;
    }
    return nullptr;
}

const Language *languageForFileName(std::string_view fileName)
{
    const size_t dot = fileName.rfind('.');
    if (dot == std::string_view::npos)
        return nullptr;
    std::string extension(fileName.substr(dot));
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char c) { return char(std::tolower(c)); });
    for (const Entry &entry : entries()) {
        if (std::find(entry.extensions.begin(), entry.extensions.end(), extension) != entry.extensions.end())
            return &entry.language;
    }
    return nullptr;
}

} // namespace highlight

#else // no tree-sitter

namespace highlight {
const Language *languageForFileName(std::string_view) { return nullptr; }
const Language *languageByName(std::string_view) { return nullptr; }
} // namespace highlight

#endif
