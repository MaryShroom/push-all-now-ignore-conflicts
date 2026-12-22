cmake_minimum_required(VERSION 3.16)
project(PANIC VERSION 0.0.1 LANGUAGES CXX)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)

find_package(Qt6 6.5 REQUIRED COMPONENTS Widgets)

set(PANIC_SOURCES
    src/CodeEditor.cpp
    src/CodeEditor.h
    src/git/GitBackend.h
    src/git/GitJobRunner.cpp
    src/git/GitJobRunner.h
    src/git/GitTypes.h
    src/main.cpp
    src/MainWindow.cpp
    src/MainWindow.h
)

add_executable(panic
    ${PANIC_SOURCES}
)

target_link_libraries(panic PRIVATE
    Qt6::Widgets
)

if(MSVC)
    target_compile_options(panic PRIVATE /W4)
else()
    target_compile_options(panic PRIVATE -Wall -Wextra -Wpedantic)
endif()
