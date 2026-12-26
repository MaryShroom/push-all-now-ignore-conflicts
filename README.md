# Push All Now, Ignore Conflicts

Push All Now, Ignore Conflicts, or PANIC for short, is a small, CPU-light IDE with a graphical git UI. C++20, Qt 6, Linux.

See [TODO.md](TODO.md) for the plan.

# Development Tools

Ubuntu 24.04
``` bash
sudo apt update
sudo apt install build-essential libgl1-mesa-dev qt6-base-dev
```

Arch
``` bash
sudo pacman -Syu base-devel cmake qt6-base
```

# Build

``` bash
cmake -S . -B build -G Ninja
cmake --build build
./build/panic
``` 

### Syntax highlighting

Highlighting uses tree-sitter. Its sources and the grammars are downloaded from GitHub the first time CMake configures (needs `git` and a network; about 80 MB and a minute or two, once), at the versions pinned in `cmake/TreeSitter.cmake`. Offline, point `FETCHCONTENT_SOURCE_DIR_TREE_SITTER`, `..._TREE_SITTER_C` and `..._TREE_SITTER_CPP` at checkouts, or configure with `-DPANIC_TREE_SITTER=OFF` to build without highlighting.

## Tests

``` bash
ctest --test-dir build --output-on-failure
```

The git tests run the real `git` in temporary repositories.

## Idle CPU check

`tools/idle-cpu.sh -p "$(pidof panic)" -s 10` reports CPU and wakeups while PANIC sits idle.
