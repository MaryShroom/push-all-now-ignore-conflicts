# TODO: PANIC (Push All Now, Ignore Conflicts)

Stack: C++20, Qt 6 Widgets, CMake + Ninja, git CLI behind a `GitBackend` interface.
Target: Linux (X11 / XWayland), CPU-rendered, zero idle CPU.

## Stage 1: Shell
- [x] CMake + Ninja project, C++20, Qt 6 Widgets, builds and runs an empty window
- [x] Main window layout: file tree (left), tabbed editor (center), panel area (right/bottom)
- [x] File tree for an opened folder (`QFileSystemModel`, lazy loading)
- [x] Editor tabs: open, close, switch, modified indicator
- [x] Open and save files (UTF-8, preserve line endings)
- [x] Basic editor widget (`QPlainTextEdit`, line numbers); decide QScintilla vs plain (plain, `CodeEditor` subclass)
- [ ] `GitBackend` interface (no implementation yet)
- [ ] Background job runner: git calls off the UI thread, cancellable
- [ ] Event-driven only, no polling timers; check idle CPU is 0%

## Stage 2: Repo status
- [ ] Detect a git repo from the opened folder
- [ ] `GitCli` backend: run `git` with `LC_ALL=C`, capture stdout and stderr separately
- [ ] Parse `git status --porcelain=v2 -z --branch`
- [ ] Status panel: staged, unstaged, untracked lists
- [ ] Refresh on file changes (inotify), debounced
- [ ] Use `GIT_OPTIONAL_LOCKS=0` for background refreshes
- [ ] Parser tests against captured git output

## Stage 3: Diff viewer
- [ ] Click a file in the status panel to show its diff
- [ ] Unstaged (`git diff`) and staged (`git diff --cached`) views
- [ ] Parse unified diff into hunks
- [ ] Read-only view with add/remove coloring and line-number gutter
- [ ] Handle binary files, renames, and very large diffs (cap or lazy load)
- [ ] First usable milestone: read-only git viewer

## Stage 4: Stage / unstage
- [ ] File-level stage and unstage (`git add`, `git restore --staged`)
- [ ] Hunk-level staging via generated patch + `git apply --cached`
- [ ] Line-level staging (optional, after hunks work)
- [ ] Discard changes with confirmation
- [ ] Tests for patch generation

## Stage 5: Commit
- [ ] Commit message box
- [ ] Commit via `git commit -F -`
- [ ] Amend last commit
- [ ] Show hook output and errors clearly
- [ ] Handle missing `user.name` / `user.email`

## Stage 6: Branches
- [ ] Show current branch (and detached HEAD)
- [ ] List local branches
- [ ] Checkout a branch, with warning on dirty tree
- [ ] Create a branch

## Later
- [ ] Commit graph (lazy-loaded pages, custom-painted lanes; consider libgit2 or `git cat-file --batch`)
- [ ] Rebase
- [ ] Conflict resolution
- [ ] Syntax highlighting (tree-sitter)
- [ ] Native Wayland (`qt6-wayland`)
