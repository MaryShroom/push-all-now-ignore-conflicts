cmake_minimum_required(VERSION 3.18)
project(PANIC VERSION 0.1.0 LANGUAGES C CXX)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)

find_package(Qt6 6.4 REQUIRED COMPONENTS Widgets Network)
find_package(Qt6 6.4 QUIET OPTIONAL_COMPONENTS Test)

# The text buffer: a rope with undo and change notifications. No Qt at all.
add_library(panic_text STATIC
    src/text/CellLayout.cpp
    src/text/CellLayout.h
    src/text/EditSession.cpp
    src/text/EditSession.h
    src/text/FoldMap.cpp
    src/text/FoldMap.h
    src/text/LatestWorker.h
    src/text/LineDiff.cpp
    src/text/LineDiff.h
    src/text/UnifiedDiff.cpp
    src/text/UnifiedDiff.h
    src/text/WrapLine.cpp
    src/text/WrapLine.h
    src/text/RowIndex.cpp
    src/text/RowIndex.h
    src/text/Rope.cpp
    src/text/RopeCells.cpp
    src/text/RopeCells.h
    src/text/Rope.h
    src/text/SelectionSet.cpp
    src/text/SelectionSet.h
    src/text/TextBuffer.cpp
    src/text/TextBuffer.h
)
target_include_directories(panic_text PUBLIC src/text)

# Syntax highlighting: tree-sitter parsing on a thread of its own, and the colors
# it produces. Without tree-sitter (-DPANIC_TREE_SITTER=OFF) only the parts that
# do not need it are built and no file gets highlighted.
include(cmake/TreeSitter.cmake)
add_library(panic_highlight STATIC
    src/highlight/HighlightMap.cpp
    src/highlight/HighlightMap.h
    src/highlight/Languages.cpp
    src/highlight/Languages.h
    src/highlight/Token.cpp
    src/highlight/Token.h
)
target_include_directories(panic_highlight PUBLIC src/highlight)
target_link_libraries(panic_highlight PUBLIC panic_text)
if(PANIC_TREE_SITTER)
    set(panic_generated ${CMAKE_CURRENT_BINARY_DIR}/generated)
    file(MAKE_DIRECTORY ${panic_generated})
    panic_embed_text(${panic_generated}/query_c_common.cpp c_common ${CMAKE_CURRENT_SOURCE_DIR}/src/highlight/queries/c_common.scm)
    panic_embed_text(${panic_generated}/query_c_only.cpp c_only ${CMAKE_CURRENT_SOURCE_DIR}/src/highlight/queries/c_only.scm)
    panic_embed_text(${panic_generated}/query_cpp_extra.cpp cpp_extra ${CMAKE_CURRENT_SOURCE_DIR}/src/highlight/queries/cpp_extra.scm)
    panic_embed_text(${panic_generated}/query_cmake.cpp cmake_highlights ${CMAKE_CURRENT_SOURCE_DIR}/src/highlight/queries/cmake.scm)
    panic_embed_text(${panic_generated}/query_python.cpp python_highlights ${CMAKE_CURRENT_SOURCE_DIR}/src/highlight/queries/python.scm)
    panic_embed_text(${panic_generated}/query_json.cpp json_highlights ${CMAKE_CURRENT_SOURCE_DIR}/src/highlight/queries/json.scm)
    panic_embed_text(${panic_generated}/query_markdown_blocks.cpp markdown_blocks ${CMAKE_CURRENT_SOURCE_DIR}/src/highlight/queries/markdown_blocks.scm)
    panic_embed_text(${panic_generated}/query_markdown_inline.cpp markdown_inline ${CMAKE_CURRENT_SOURCE_DIR}/src/highlight/queries/markdown_inline.scm)
    target_sources(panic_highlight PRIVATE
        src/highlight/SyntaxHighlighter.cpp
        src/highlight/SyntaxHighlighter.h
        ${panic_generated}/query_c_common.cpp
        ${panic_generated}/query_c_only.cpp
        ${panic_generated}/query_cpp_extra.cpp
        ${panic_generated}/query_cmake.cpp
        ${panic_generated}/query_python.cpp
        ${panic_generated}/query_json.cpp
        ${panic_generated}/query_markdown_blocks.cpp
        ${panic_generated}/query_markdown_inline.cpp
    )
    target_link_libraries(panic_highlight PUBLIC panic_ts_runtime panic_ts_c panic_ts_cpp panic_ts_cmake panic_ts_markdown panic_ts_python panic_ts_json)
    target_compile_definitions(panic_highlight PUBLIC PANIC_HAVE_TREE_SITTER)
endif()
if(MSVC)
    target_compile_options(panic_highlight PRIVATE /W4)
else()
    target_compile_options(panic_highlight PRIVATE -Wall -Wextra -Wpedantic)
endif()

# Everything that talks to git. No widgets, so tests can use it too.
add_library(panic_term STATIC
    src/term/Screen.cpp
    src/term/Screen.h
    src/term/Pty.cpp
    src/term/Pty.h
    src/term/Shells.cpp
    src/term/Shells.h
)
target_include_directories(panic_term PUBLIC src/term)
target_link_libraries(panic_term PUBLIC Qt6::Core)

add_library(panic_search STATIC
    src/search/FileSearch.cpp
    src/search/FileSearch.h
    src/search/Search.cpp
    src/search/Search.h
)
target_include_directories(panic_search PUBLIC src/search)
target_link_libraries(panic_search PUBLIC panic_text Qt6::Core)

add_library(panic_files STATIC
    src/files/FileOps.cpp
    src/files/FileOps.h
)
target_include_directories(panic_files PUBLIC src/files)
target_link_libraries(panic_files PUBLIC Qt6::Core)

add_library(panic_git STATIC
    src/git/DiffParser.cpp
    src/git/DiffParser.h
    src/git/GitBackend.h
    src/git/GitCli.cpp
    src/git/GitCli.h
    src/git/GitJobRunner.cpp
    src/git/ConflictParser.cpp
    src/git/ConflictParser.h
    src/git/GitLogParser.cpp
    src/git/GitLogParser.h
    src/git/GitJobRunner.h
    src/git/GitStatusParser.cpp
    src/git/GraphLayout.cpp
    src/git/GraphLayout.h
    src/git/GitStatusParser.h
    src/git/GitTypes.h
    src/git/RepoSession.cpp
    src/git/RepoSession.h
    src/git/RepoWatcher.cpp
    src/git/RepoWatcher.h
)
target_include_directories(panic_git PUBLIC src/git)
target_link_libraries(panic_git PUBLIC Qt6::Core)

# The editor behind the Editor interface.
add_library(panic_editor STATIC
    src/Editor.cpp
    src/Editor.h
    src/EditView.cpp
    src/EditView.h
    src/ViewEditor.cpp
    src/ViewEditor.h
    src/TextView.cpp
    src/TextView.h
)
target_include_directories(panic_editor PUBLIC src)
target_link_libraries(panic_editor PUBLIC Qt6::Widgets panic_text panic_highlight panic_search)

# How git asks for passwords without a terminal: a server in the IDE, and the
# small program git runs to reach it.
add_library(panic_askpass STATIC
    src/Askpass.cpp
    src/Askpass.h
)
target_include_directories(panic_askpass PUBLIC src)
target_link_libraries(panic_askpass PUBLIC Qt6::Core Qt6::Network)

# One running PANIC that `panic file.txt` hands its files to.
add_library(panic_single STATIC
    src/SingleInstance.cpp
    src/SingleInstance.h
)
target_include_directories(panic_single PUBLIC src)
target_link_libraries(panic_single PUBLIC Qt6::Core Qt6::Network)

# Copies of unsaved text, so closing the window or a crash does not lose it.
add_library(panic_recovery STATIC
    src/Recovery.cpp
    src/Recovery.h
)
target_include_directories(panic_recovery PUBLIC src)
target_link_libraries(panic_recovery PUBLIC Qt6::Core)

add_executable(panic-askpass src/askpass_main.cpp)
target_link_libraries(panic-askpass PRIVATE panic_askpass)

# The git panel and the diff view: widgets that show what git reports.
add_library(panic_gitui STATIC
    src/FileTreeView.cpp
    src/FileTreeView.h
    src/FindInFilesPanel.cpp
    src/FindInFilesPanel.h
    src/TerminalPanel.cpp
    src/TerminalPanel.h
    src/TerminalView.cpp
    src/TerminalView.h
    src/FindBar.cpp
    src/FindBar.h
    src/SessionState.cpp
    src/SessionState.h
    src/WindowLayout.cpp
    src/WindowLayout.h
    src/BranchDialog.cpp
    src/BranchDialog.h
    src/CommitPanel.cpp
    src/ConflictView.cpp
    src/ConflictView.h
    src/CommitPanel.h
    src/DiffView.cpp
    src/DiffView.h
    src/GitPanel.cpp
    src/GitPanel.h
    src/RebaseDialog.cpp
    src/RebaseDialog.h
    src/GraphView.cpp
    src/GraphView.h
    src/HistoryPanel.cpp
    src/HistoryPanel.h
    src/RemoteDialogs.cpp
    src/RemoteDialogs.h
)
target_include_directories(panic_gitui PUBLIC src)
target_link_libraries(panic_gitui PUBLIC panic_editor panic_git panic_files panic_term Qt6::Widgets)

# The main window, as a library so tests can build one; the executable is only main().
add_library(panic_window STATIC
    src/MainWindow.cpp
    src/MainWindow.h
)
target_include_directories(panic_window PUBLIC src PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated)
target_link_libraries(panic_window PUBLIC panic_gitui panic_askpass panic_editor panic_git panic_recovery Qt6::Widgets)

add_executable(panic
    src/main.cpp
)

# Version.h holds the version from project() above plus the commit it was built
# from. It is rewritten on every build but only touched when the text changes.
add_custom_target(panic_version
    COMMAND ${CMAKE_COMMAND}
        -DSRC=${CMAKE_CURRENT_SOURCE_DIR}
        -DOUT=${CMAKE_CURRENT_BINARY_DIR}/generated/Version.h
        -DVERSION=${PROJECT_VERSION}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/GenerateVersion.cmake
    BYPRODUCTS ${CMAKE_CURRENT_BINARY_DIR}/generated/Version.h
    COMMENT "Generating Version.h"
    VERBATIM)
target_include_directories(panic PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated)
add_dependencies(panic panic-askpass panic_version)
add_dependencies(panic_window panic_version)
target_link_libraries(panic PRIVATE
    panic_window
    panic_single
    panic_askpass
    panic_gitui
    panic_editor
    panic_git
    Qt6::Widgets
)

include(GNUInstallDirs)
install(TARGETS panic panic-askpass RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
# The launcher starts programs with the PATH of the desktop session, which often
# lacks ~/.local/bin, so the desktop file gets the full path of the installed
# binary. It is filled in at install time so `--prefix` and DESTDIR both work.
install(CODE "
    set(_exec \"\${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_BINDIR}/panic\")
    file(READ \"${CMAKE_CURRENT_SOURCE_DIR}/data/panic.desktop.in\" _desktop)
    string(REPLACE \"@PANIC_EXEC@\" \"\${_exec}\" _desktop \"\${_desktop}\")
    set(_dir \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_DATADIR}/applications\")
    file(MAKE_DIRECTORY \"\${_dir}\")
    file(WRITE \"\${_dir}/panic.desktop\" \"\${_desktop}\")
    message(STATUS \"Installing: \${_dir}/panic.desktop\")
")
install(FILES data/panic.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)

if(MSVC)
    target_compile_options(panic_editor PRIVATE /W4)
    target_compile_options(panic_text PRIVATE /W4)
    target_compile_options(panic_git PRIVATE /W4)
    target_compile_options(panic_gitui PRIVATE /W4)
    target_compile_options(panic_window PRIVATE /W4)
    target_compile_options(panic PRIVATE /W4)
    target_compile_options(panic_askpass PRIVATE /W4)
else()
    target_compile_options(panic_editor PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(panic_text PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(panic_git PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(panic_search PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(panic_term PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(panic_gitui PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(panic_window PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(panic PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(panic_askpass PRIVATE -Wall -Wextra -Wpedantic)
endif()

# `panic --version` must print the version and exit without opening a window.
if(Qt6Test_FOUND)
    enable_testing()
    add_test(NAME panic_version COMMAND panic --version)
    set_tests_properties(panic_version PROPERTIES
        PASS_REGULAR_EXPRESSION "^PANIC ${PROJECT_VERSION}[^\n]*\n$"
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()

# Tests build with the app when Qt Test is installed. Run them with ctest.
if(Qt6Test_FOUND)
    enable_testing()
    add_subdirectory(tests)
endif()
