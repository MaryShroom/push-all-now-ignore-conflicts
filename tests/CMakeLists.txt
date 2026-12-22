# One executable per test file. Run them with: ctest --test-dir build --output-on-failure
function(panic_add_test name)
    add_executable(${name} ${name}.cpp)
    target_link_libraries(${name} PRIVATE panic_git Qt6::Test)
    target_compile_definitions(${name} PRIVATE PANIC_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data")
    if(NOT MSVC)
        target_compile_options(${name} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME ${name} COMMAND ${name})
endfunction()

panic_add_test(tst_StatusParser)
panic_add_test(tst_GitCli)
panic_add_test(tst_RepoSession)
