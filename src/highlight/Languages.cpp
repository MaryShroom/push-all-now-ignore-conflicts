#include "Languages.h"

#ifdef PANIC_HAVE_TREE_SITTER

#include <algorithm>
#include <cctype>
#include <vector>

extern "C" {
const TSLanguage *tree_sitter_c(void);
const TSLanguage *tree_sitter_cpp(void);
const TSLanguage *tree_sitter_cmake(void);
const TSLanguage *tree_sitter_python(void);
const TSLanguage *tree_sitter_json(void);
const TSLanguage *tree_sitter_markdown(void);
const TSLanguage *tree_sitter_markdown_inline(void);
}

namespace panic_queries {
extern const std::string_view c_common;
extern const std::string_view c_only;
extern const std::string_view cpp_extra;
extern const std::string_view cmake_highlights;
extern const std::string_view python_highlights;
extern const std::string_view json_highlights;
extern const std::string_view markdown_blocks;
extern const std::string_view markdown_inline;
}

namespace highlight {
namespace {

struct Entry {
    Language language;
    std::vector<std::string_view> extensions; // lower case, with the dot
    std::vector<std::string_view> fileNames;  // whole names, lower case
};

const std::vector<Entry> &entries()
{
    static const std::vector<Entry> all = [] {
        std::vector<Entry> list;
        list.push_back({Language{"c", &tree_sitter_c, std::string(panic_queries::c_common) + "\n" +
                                                          std::string(panic_queries::c_only), nullptr, {}},
                        {".c"}, {}});
        // .h is C++: most headers in a project that has C++ are, and the C++
        // grammar reads C headers fine.
        list.push_back({Language{"cpp", &tree_sitter_cpp, std::string(panic_queries::c_common) + "\n" +
                                                              std::string(panic_queries::cpp_extra), nullptr, {}},
                        {".cpp", ".cc", ".cxx", ".c++", ".h", ".hh", ".hpp", ".hxx", ".h++", ".ipp", ".inl", ".tpp"}, {}});
        list.push_back({Language{"cmake", &tree_sitter_cmake, std::string(panic_queries::cmake_highlights), nullptr, {}},
                        {".cmake"}, {"cmakelists.txt"}});
        list.push_back({Language{"python", &tree_sitter_python, std::string(panic_queries::python_highlights), nullptr, {}},
                        {".py", ".pyi", ".pyw"}, {}});
        // .jsonc and .code-workspace files may hold comments; the grammar reads them.
        list.push_back({Language{"json", &tree_sitter_json, std::string(panic_queries::json_highlights), nullptr, {}},
                        {".json", ".jsonc", ".geojson", ".webmanifest", ".code-workspace"}, {}});
        list.push_back({Language{"markdown", &tree_sitter_markdown, std::string(panic_queries::markdown_blocks),
                                 &tree_sitter_markdown_inline, std::string(panic_queries::markdown_inline)},
                        {".md", ".markdown", ".mdown", ".mkd"}, {}});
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

std::vector<std::string> languageNames()
{
    std::vector<std::string> names;
    for (const Entry &entry : entries())
        names.push_back(entry.language.name);
    return names;
}

const Language *languageForFileName(std::string_view fileName)
{
    auto lower = [](std::string_view text) {
        std::string out(text);
        std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        return out;
    };
    const std::string whole = lower(fileName);
    for (const Entry &entry : entries()) {
        if (std::find(entry.fileNames.begin(), entry.fileNames.end(), whole) != entry.fileNames.end())
            return &entry.language;
    }
    const size_t dot = fileName.rfind('.');
    if (dot == std::string_view::npos)
        return nullptr;
    const std::string extension = lower(fileName.substr(dot));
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
std::vector<std::string> languageNames() { return {}; }
} // namespace highlight

#endif
