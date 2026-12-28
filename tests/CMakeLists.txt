# One executable per test file. Run them with: ctest --test-dir build --output-on-failure
function(panic_add_test name)
    add_executable(${name} ${name}.cpp)
    target_link_libraries(${name} PRIVATE panic_git panic_text Qt6::Test)
    target_compile_definitions(${name} PRIVATE PANIC_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data")
    if(NOT MSVC)
        target_compile_options(${name} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME ${name} COMMAND ${name})
endfunction()

panic_add_test(tst_StatusParser)
panic_add_test(tst_DiffParser)
panic_add_test(tst_Patch)
panic_add_test(tst_GitCli)
panic_add_test(tst_RepoSession)
panic_add_test(tst_Rope)
panic_add_test(tst_LineDiff)
panic_add_test(tst_FoldMap)
panic_add_test(tst_WrapLine)
panic_add_test(tst_GraphLayout)
panic_add_test(tst_GitLogParser)
panic_add_test(tst_ConflictParser)
panic_add_test(tst_ConflictView)
target_link_libraries(tst_ConflictView PRIVATE panic_gitui)
set_tests_properties(tst_ConflictView PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
panic_add_test(tst_RowIndex)
if(PANIC_TREE_SITTER)
    panic_add_test(tst_Highlight)
    target_link_libraries(tst_Highlight PRIVATE panic_highlight)
endif()
panic_add_test(tst_TextBuffer)

# Tests that need widgets. They run on any Qt platform plugin, e.g. QT_QPA_PLATFORM=offscreen.
panic_add_test(tst_Editor)
target_link_libraries(tst_Editor PRIVATE panic_editor)
set_tests_properties(tst_Editor PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
# The same tests against the old editor, which is still there as a fallback.
add_test(NAME tst_Editor_plain COMMAND tst_Editor)
set_tests_properties(tst_Editor_plain PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;PANIC_EDITOR=plain")

panic_add_test(tst_CellLayout)

panic_add_test(tst_TextView)
target_link_libraries(tst_TextView PRIVATE panic_editor)
set_tests_properties(tst_TextView PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

panic_add_test(tst_DiffView)
target_link_libraries(tst_DiffView PRIVATE panic_gitui)
set_tests_properties(tst_DiffView PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

panic_add_test(tst_History)
target_link_libraries(tst_History PRIVATE panic_gitui)
set_tests_properties(tst_History PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

panic_add_test(tst_GitPanel)
target_link_libraries(tst_GitPanel PRIVATE panic_gitui)
set_tests_properties(tst_GitPanel PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

panic_add_test(tst_CommitPanel)
target_link_libraries(tst_CommitPanel PRIVATE panic_gitui)
set_tests_properties(tst_CommitPanel PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

panic_add_test(tst_BranchDialog)
target_link_libraries(tst_BranchDialog PRIVATE panic_gitui)
set_tests_properties(tst_BranchDialog PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

panic_add_test(tst_Askpass)
target_link_libraries(tst_Askpass PRIVATE panic_askpass)
add_dependencies(tst_Askpass panic-askpass)
target_compile_definitions(tst_Askpass PRIVATE PANIC_ASKPASS_PATH="$<TARGET_FILE:panic-askpass>")

panic_add_test(tst_RemoteDialogs)
target_link_libraries(tst_RemoteDialogs PRIVATE panic_gitui)
set_tests_properties(tst_RemoteDialogs PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

panic_add_test(tst_SelectionSet)
panic_add_test(tst_EditSession)

panic_add_test(tst_EditView)
target_link_libraries(tst_EditView PRIVATE panic_editor)
set_tests_properties(tst_EditView PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
