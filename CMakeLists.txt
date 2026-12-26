cmake_minimum_required(VERSION 3.16)
project(PANIC VERSION 0.0.1 LANGUAGES CXX)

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
    src/text/Rope.cpp
    src/text/Rope.h
    src/text/SelectionSet.cpp
    src/text/SelectionSet.h
    src/text/TextBuffer.cpp
    src/text/TextBuffer.h
)
target_include_directories(panic_text PUBLIC src/text)

# Everything that talks to git. No widgets, so tests can use it too.
add_library(panic_git STATIC
    src/git/DiffParser.cpp
    src/git/DiffParser.h
    src/git/GitBackend.h
    src/git/GitCli.cpp
    src/git/GitCli.h
    src/git/GitJobRunner.cpp
    src/git/GitJobRunner.h
    src/git/GitStatusParser.cpp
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
    src/CodeEditor.cpp
    src/CodeEditor.h
    src/Editor.cpp
    src/Editor.h
    src/EditView.cpp
    src/EditView.h
    src/PlainTextEditor.cpp
    src/PlainTextEditor.h
    src/ViewEditor.cpp
    src/ViewEditor.h
    src/TextView.cpp
    src/TextView.h
)
target_include_directories(panic_editor PUBLIC src)
target_link_libraries(panic_editor PUBLIC Qt6::Widgets panic_text)

# How git asks for passwords without a terminal: a server in the IDE, and the
# small program git runs to reach it.
add_library(panic_askpass STATIC
    src/Askpass.cpp
    src/Askpass.h
)
target_include_directories(panic_askpass PUBLIC src)
target_link_libraries(panic_askpass PUBLIC Qt6::Core Qt6::Network)

add_executable(panic-askpass src/askpass_main.cpp)
target_link_libraries(panic-askpass PRIVATE panic_askpass)

# The git panel and the diff view: widgets that show what git reports.
add_library(panic_gitui STATIC
    src/BranchDialog.cpp
    src/BranchDialog.h
    src/CommitPanel.cpp
    src/CommitPanel.h
    src/DiffView.cpp
    src/DiffView.h
    src/GitPanel.cpp
    src/GitPanel.h
    src/RemoteDialogs.cpp
    src/RemoteDialogs.h
)
target_include_directories(panic_gitui PUBLIC src)
target_link_libraries(panic_gitui PUBLIC panic_editor panic_git Qt6::Widgets)

add_executable(panic
    src/main.cpp
    src/MainWindow.cpp
    src/MainWindow.h
)

add_dependencies(panic panic-askpass)
target_link_libraries(panic PRIVATE
    panic_askpass
    panic_gitui
    panic_editor
    panic_git
    Qt6::Widgets
)

if(MSVC)
    target_compile_options(panic_editor PRIVATE /W4)
    target_compile_options(panic_text PRIVATE /W4)
    target_compile_options(panic_git PRIVATE /W4)
    target_compile_options(panic_gitui PRIVATE /W4)
    target_compile_options(panic PRIVATE /W4)
    target_compile_options(panic_askpass PRIVATE /W4)
else()
    target_compile_options(panic_editor PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(panic_text PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(panic_git PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(panic_gitui PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(panic PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(panic_askpass PRIVATE -Wall -Wextra -Wpedantic)
endif()

# Tests build with the app when Qt Test is installed. Run them with ctest.
if(Qt6Test_FOUND)
    enable_testing()
    add_subdirectory(tests)
endif()
