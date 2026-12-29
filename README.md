# Push All Now, Ignore Conflicts

Push All Now, Ignore Conflicts, or PANIC for short, is a small, CPU-light IDE with a graphical git UI. C++20, Qt 6, Linux.

See [TODO.md](TODO.md) for the plan.

# Development Tools

Ubuntu 24.04
``` bash
sudo apt update
sudo apt install build-essential libgl1-mesa-dev qt6-base-dev qt6-wayland
```

Arch
``` bash
sudo pacman -Syu base-devel cmake qt6-base qt6-wayland
```

# Build

``` bash
cmake -S . -B build -G Ninja
cmake --build build
./build/panic
``` 

# Install

Install per-user

``` bash
cmake --install build --prefix ~/.local
```

Or install system-wide

``` bash
sudo cmake --install build
```

### Version

`panic --version` prints it, and Help > About shows it. It reads `0.1.0+3b01ec`: the version from `project()` in `CMakeLists.txt`, then the first 6 characters of the commit it was built from, with `-dirty` added when tracked files have uncommitted changes. Built without git, it is just `0.1.0`. Bump the number in `CMakeLists.txt` for a release.

### Wayland

PANIC runs natively on Wayland when Qt's Wayland plugin (`qt6-wayland`) is installed, and on X11/XWayland otherwise. Qt picks Wayland by itself inside a Wayland session. To force one: `QT_QPA_PLATFORM=wayland ./build/panic` or `QT_QPA_PLATFORM=xcb ./build/panic`. Qt 6.4 (Ubuntu 24.04) only scales by whole numbers on Wayland; fractional scaling needs Qt 6.5 or later.

`sudo cmake --install build` installs the binaries, `panic.desktop` and the icon. Wayland compositors need the desktop file to show the icon and group windows.

### Syntax highlighting

Highlighting uses tree-sitter, for C, C++, CMake (`CMakeLists.txt`, `*.cmake`), Markdown (`*.md`), Python (`*.py`) and JSON (`*.json`, `*.jsonc`). Its sources and the grammars are downloaded from GitHub the first time CMake configures (needs `git` and a network; about 100 MB and a minute or two, once), at the versions pinned in `cmake/TreeSitter.cmake`. Offline, point `FETCHCONTENT_SOURCE_DIR_TREE_SITTER`, `..._TREE_SITTER_C`, `..._TREE_SITTER_CPP`, `..._TREE_SITTER_CMAKE`, `..._TREE_SITTER_MARKDOWN`, `..._TREE_SITTER_PYTHON` and `..._TREE_SITTER_JSON` at checkouts, or configure with `-DPANIC_TREE_SITTER=OFF` to build without highlighting.

## Tests

``` bash
ctest --test-dir build --output-on-failure
```

The git tests run the real `git` in temporary repositories.

## Idle CPU check

`tools/idle-cpu.sh -p "$(pidof panic)" -s 10` reports CPU and wakeups while PANIC sits idle.
