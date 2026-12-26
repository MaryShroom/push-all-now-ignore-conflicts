#pragma once

#include <string>
#include <string_view>

struct TSLanguage;

namespace highlight {

// A language we can highlight: its tree-sitter grammar and its query.
struct Language {
    std::string name; // "c", "cpp"
    const TSLanguage *(*grammar)();
    std::string query;
};

// By file name (not path): "main.cpp", "util.h", "CMakeLists.txt". Null when
// there is no highlighting for it, which is also the answer in a build
// without tree-sitter.
const Language *languageForFileName(std::string_view fileName);
const Language *languageByName(std::string_view name);

} // namespace highlight
