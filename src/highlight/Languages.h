#pragma once

#include <string>
#include <string_view>
#include <vector>

struct TSLanguage;

namespace highlight {

// A language we can highlight: its tree-sitter grammar and its query.
struct Language {
    std::string name; // "c", "cpp", "cmake", "markdown", "python", "json"
    const TSLanguage *(*grammar)();
    std::string query;
    // Markdown: the text of its paragraphs is a second language, parsed on its
    // own inside each `inline` node of the first. Null for every other language.
    const TSLanguage *(*inlineGrammar)() = nullptr;
    std::string inlineQuery;
};

// By file name (not path): "main.cpp", "util.h", "CMakeLists.txt" (a few
// names count as a whole, the rest go by extension). Null when
// there is no highlighting for it, which is also the answer in a build
// without tree-sitter.
const Language *languageForFileName(std::string_view fileName);
const Language *languageByName(std::string_view name);
// Every language there is highlighting for, in a fixed order; empty without tree-sitter.
std::vector<std::string> languageNames();

} // namespace highlight
