# Writes Version.h. Run at build time: cmake -DSRC= -DOUT= -DVERSION= -P
# Version text: "0.1.0+3b01ec" (commit, first 6 characters), "0.1.0+3b01ec-dirty"
# when tracked files have uncommitted changes, plain "0.1.0" without git.
set(PANIC_GIT_HASH "")
set(PANIC_GIT_DIRTY "")
find_program(_git git)
if(_git AND EXISTS "${SRC}/.git")
    execute_process(COMMAND ${_git} -C "${SRC}" rev-parse --short=6 HEAD
        OUTPUT_VARIABLE PANIC_GIT_HASH OUTPUT_STRIP_TRAILING_WHITESPACE
        RESULT_VARIABLE _rc ERROR_QUIET)
    if(NOT _rc EQUAL 0)
        set(PANIC_GIT_HASH "")
    else()
        execute_process(COMMAND ${_git} -C "${SRC}" status --porcelain --untracked-files=no
            OUTPUT_VARIABLE _changes OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
        if(_changes)
            set(PANIC_GIT_DIRTY "-dirty")
        endif()
    endif()
endif()

set(PANIC_VERSION "${VERSION}")
if(PANIC_GIT_HASH)
    set(PANIC_VERSION_FULL "${VERSION}+${PANIC_GIT_HASH}${PANIC_GIT_DIRTY}")
else()
    set(PANIC_VERSION_FULL "${VERSION}")
endif()

# configure_file leaves the file alone when the text has not changed.
file(WRITE "${OUT}.tmp" "#pragma once\n#define PANIC_VERSION \"${PANIC_VERSION}\"\n#define PANIC_VERSION_FULL \"${PANIC_VERSION_FULL}\"\n")
configure_file("${OUT}.tmp" "${OUT}" COPYONLY)
file(REMOVE "${OUT}.tmp")
