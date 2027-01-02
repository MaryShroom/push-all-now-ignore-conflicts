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
panic_add_test(tst_UnifiedDiff)
panic_add_test(tst_FoldMap)
panic_add_test(tst_WrapLine)
panic_add_test(tst_GraphLayout)
panic_add_test(tst_GitLogParser)
panic_add_test(tst_ConflictParser)
panic_add_test(tst_RebaseDialog)
target_link_libraries(tst_RebaseDialog PRIVATE panic_gitui)
set_tests_properties(tst_RebaseDialog PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
panic_add_test(tst_ConflictView)
target_link_libraries(tst_ConflictView PRIVATE panic_gitui)
set_tests_properties(tst_ConflictView PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
panic_add_test(tst_RowIndex)
panic_add_test(tst_WindowLayout)
target_link_libraries(tst_WindowLayout PRIVATE panic_gitui)
set_tests_properties(tst_WindowLayout PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
panic_add_test(tst_Search)
target_link_libraries(tst_Search PRIVATE panic_search)
panic_add_test(tst_Find)
target_link_libraries(tst_Find PRIVATE panic_gitui)
set_tests_properties(tst_Find PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
panic_add_test(tst_FileOps)
target_link_libraries(tst_FileOps PRIVATE panic_files)

panic_add_test(tst_SingleInstance)
target_link_libraries(tst_SingleInstance PRIVATE panic_single)

panic_add_test(tst_FileTreeView)
target_link_libraries(tst_FileTreeView PRIVATE panic_gitui)
set_tests_properties(tst_FileTreeView PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
if(PANIC_TREE_SITTER)
    panic_add_test(tst_Highlight)
    target_link_libraries(tst_Highlight PRIVATE panic_highlight)
endif()
panic_add_test(tst_TextBuffer)

# Tests that need widgets. They run on any Qt platform plugin, e.g. QT_QPA_PLATFORM=offscreen.
panic_add_test(tst_Editor)
target_link_libraries(tst_Editor PRIVATE panic_editor)
set_tests_properties(tst_Editor PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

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

# Terminal emulator
panic_add_test(tst_TermScreen)
target_link_libraries(tst_TermScreen PRIVATE panic_term)

panic_add_test(tst_Pty)
target_link_libraries(tst_Pty PRIVATE panic_term)

panic_add_test(tst_Terminal)
target_link_libraries(tst_Terminal PRIVATE panic_gitui)
set_tests_properties(tst_Terminal PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

panic_add_test(tst_Recovery)
target_link_libraries(tst_Recovery PRIVATE panic_recovery)

panic_add_test(tst_Session)
target_link_libraries(tst_Session PRIVATE panic_gitui)

panic_add_test(tst_FileSearch)
target_link_libraries(tst_FileSearch PRIVATE panic_search)

panic_add_test(tst_FindInFiles)
target_link_libraries(tst_FindInFiles PRIVATE panic_gitui)
set_tests_properties(tst_FindInFiles PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

panic_add_test(tst_MainWindow)
target_link_libraries(tst_MainWindow PRIVATE panic_window)
set_tests_properties(tst_MainWindow PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
