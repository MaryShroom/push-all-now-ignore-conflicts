# tree-sitter, for syntax highlighting. The library and the grammars are fetched
# from GitHub when CMake configures (pinned tags), so nothing big lives in this
# repository. To build offline, point FETCHCONTENT_SOURCE_DIR_TREE_SITTER,
# FETCHCONTENT_SOURCE_DIR_TREE_SITTER_C, ..._TREE_SITTER_CPP, ..._TREE_SITTER_CMAKE,
# ..._TREE_SITTER_MARKDOWN, ..._TREE_SITTER_PYTHON and ..._TREE_SITTER_JSON at checkouts, or configure with -DPANIC_TREE_SITTER=OFF (no highlighting).
option(PANIC_TREE_SITTER "Syntax highlighting with tree-sitter" ON)

if(NOT PANIC_TREE_SITTER)
    return()
endif()

include(FetchContent)

# SOURCE_SUBDIR names a directory that does not exist, so the sources are only
# downloaded and we build the few files we need ourselves.
foreach(dep IN ITEMS
        "tree_sitter|https://github.com/tree-sitter/tree-sitter.git|v0.25.10"
        "tree_sitter_c|https://github.com/tree-sitter/tree-sitter-c.git|v0.24.1"
        "tree_sitter_cpp|https://github.com/tree-sitter/tree-sitter-cpp.git|v0.23.4"
        "tree_sitter_cmake|https://github.com/uyha/tree-sitter-cmake.git|v0.7.6"
        "tree_sitter_markdown|https://github.com/tree-sitter-grammars/tree-sitter-markdown.git|v0.5.4"
        "tree_sitter_python|https://github.com/tree-sitter/tree-sitter-python.git|v0.25.0"
        "tree_sitter_json|https://github.com/tree-sitter/tree-sitter-json.git|v0.24.8")
    string(REPLACE "|" ";" dep "${dep}")
    list(GET dep 0 dep_name)
    list(GET dep 1 dep_url)
    list(GET dep 2 dep_tag)
    FetchContent_Declare(${dep_name}
        GIT_REPOSITORY ${dep_url}
        GIT_TAG ${dep_tag}
        GIT_SHALLOW TRUE
        SOURCE_SUBDIR not-a-cmake-project)
endforeach()
FetchContent_MakeAvailable(tree_sitter tree_sitter_c tree_sitter_cpp tree_sitter_cmake tree_sitter_markdown tree_sitter_python tree_sitter_json)

# Plain C, built quietly: this is not our code.
function(panic_c_library name)
    add_library(${name} STATIC ${ARGN})
    set_target_properties(${name} PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON POSITION_INDEPENDENT_CODE ON)
    target_compile_options(${name} PRIVATE -w)
endfunction()

panic_c_library(panic_ts_runtime ${tree_sitter_SOURCE_DIR}/lib/src/lib.c)
target_include_directories(panic_ts_runtime
    PUBLIC ${tree_sitter_SOURCE_DIR}/lib/include
    PRIVATE ${tree_sitter_SOURCE_DIR}/lib/src)
target_compile_definitions(panic_ts_runtime PRIVATE _POSIX_C_SOURCE=200112L _DEFAULT_SOURCE)

panic_c_library(panic_ts_c ${tree_sitter_c_SOURCE_DIR}/src/parser.c)
target_include_directories(panic_ts_c PRIVATE ${tree_sitter_c_SOURCE_DIR}/src)

panic_c_library(panic_ts_cpp
    ${tree_sitter_cpp_SOURCE_DIR}/src/parser.c
    ${tree_sitter_cpp_SOURCE_DIR}/src/scanner.c)
target_include_directories(panic_ts_cpp PRIVATE ${tree_sitter_cpp_SOURCE_DIR}/src)

panic_c_library(panic_ts_cmake
    ${tree_sitter_cmake_SOURCE_DIR}/src/parser.c
    ${tree_sitter_cmake_SOURCE_DIR}/src/scanner.c)
target_include_directories(panic_ts_cmake PRIVATE ${tree_sitter_cmake_SOURCE_DIR}/src)

panic_c_library(panic_ts_python
    ${tree_sitter_python_SOURCE_DIR}/src/parser.c
    ${tree_sitter_python_SOURCE_DIR}/src/scanner.c)
target_include_directories(panic_ts_python PRIVATE ${tree_sitter_python_SOURCE_DIR}/src)

panic_c_library(panic_ts_json ${tree_sitter_json_SOURCE_DIR}/src/parser.c)
target_include_directories(panic_ts_json PRIVATE ${tree_sitter_json_SOURCE_DIR}/src)

# Markdown is two grammars: one for the blocks (headings, lists, fences) and one
# for the text inside them (emphasis, code spans, links).
panic_c_library(panic_ts_markdown
    ${tree_sitter_markdown_SOURCE_DIR}/tree-sitter-markdown/src/parser.c
    ${tree_sitter_markdown_SOURCE_DIR}/tree-sitter-markdown/src/scanner.c
    ${tree_sitter_markdown_SOURCE_DIR}/tree-sitter-markdown-inline/src/parser.c
    ${tree_sitter_markdown_SOURCE_DIR}/tree-sitter-markdown-inline/src/scanner.c)
target_include_directories(panic_ts_markdown PRIVATE
    ${tree_sitter_markdown_SOURCE_DIR}/tree-sitter-markdown/src
    ${tree_sitter_markdown_SOURCE_DIR}/tree-sitter-markdown-inline/src)

# Turns a query file into a C++ string, so it needs no file at run time.
function(panic_embed_text out symbol file)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${file})
    file(READ ${file} content)
    file(WRITE ${out} "// Generated from ${file}. Do not edit.\n#include <string_view>\nnamespace panic_queries {\nextern const std::string_view ${symbol};\nconst std::string_view ${symbol} = R\"panicscm(" "${content}" ")panicscm\";\n}\n")
endfunction()
