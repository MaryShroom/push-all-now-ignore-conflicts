# TODO: PANIC (Push All Now, Ignore Conflicts)

Stack: C++20, Qt 6 Widgets, CMake + Ninja, git CLI behind a `GitBackend` interface.
Target: Linux (X11 / XWayland), CPU-rendered, zero idle CPU.

## Stage 1: Shell
- [x] CMake + Ninja project, C++20, Qt 6 Widgets, builds and runs an empty window
- [x] Main window layout: file tree (left), tabbed editor (center), panel area (right/bottom)
- [x] File tree for an opened folder (`QFileSystemModel`, lazy loading)
- [x] Editor tabs: open, close, switch, modified indicator
- [x] Open and save files (UTF-8, preserve line endings)
- [x] Basic editor widget (line numbers); decided on no QScintilla, first a `QPlainTextEdit` subclass, since replaced by the custom widget
- [x] `GitBackend` interface (no implementation yet): `src/git/`, synchronous, cancellable with `std::stop_token`
- [x] Background job runner: git calls off the UI thread, cancellable (`GitJobRunner`: one worker, FIFO, results back on the UI thread)
- [x] Event-driven only, no polling timers; check idle CPU is 0% (`tools/idle-cpu.sh`; caret blink disabled)

## Stage 1.5: Custom editor engine (optional)
Optional track, not decided yet. Does not block Stages 2 to 6. Weigh it against: performance, learning, features, and avoiding the QScintilla dependency and license. (Done: the custom widget replaced the plain `QPlainTextEdit` editor.)
- [x] Decide whether it is worth it (and why)
- [x] Editor interface (text, modified flag, cursor) so `MainWindow` stops using Qt's document API directly (`Editor`, `ViewEditor`)
- [x] `TextBuffer` library with no Qt: persistent rope (`src/text/`), line index in the tree, UTF-8 and UTF-16 positions, undo/redo with typing coalescing and groups
- [x] Fuzz tests: buffer against a simple reference model (`tests/tst_Rope.cpp`, `tests/tst_TextBuffer.cpp`)
- [x] Custom read-only view: paint visible lines only, gutter, line coloring (can double as the Stage 3 diff viewer)
- [x] Editing: cursor, selections ready for multi-cursor, undo/redo, clipboard
- [x] IME (preedit) support
- [x] Incremental highlighting (tree-sitter), parsed off the UI thread (C, C++, CMake, Markdown, Python and JSON; more languages are a grammar and a query file each, see `cmake/TreeSitter.cmake` and `src/highlight/`). Markdown runs its inline grammar inside each paragraph (not for paragraphs over 128 KB). Not done: code inside Markdown fences, Markdown tables and front matter are only dimmed
- [x] Git change marks in the gutter (added, modified, removed lines against HEAD; computed off the UI thread)
- [x] Folding: arrows in the gutter, "…" label, C/C++ by syntax, other text by indentation (Ctrl+Shift+[ and ])
- [x] Soft wrap (View > Word Wrap, Alt+Z; remembered; words stay whole; Up/Down and clicks work by row; off above 16 MB)
- [x] Huge files, very long lines (files to 128 MB; lines of tens of MB; colors/folds up to 16 MB, change marks up to 32 MB; wrap up to 256 MB and 2M-cell lines)
- [x] Later polish: Home/End go to the ends of the visual row on a wrapped line (the first row keeps the first-non-blank toggle; End on a row that goes on stops before its last character, since a caret cannot tell the end of one row from the start of the next). Wrapped rows are indented like their line (up to half a row), and a long word right after the indentation no longer leaves the blanks alone on a row. The scroll width of a line over 64 KB is the byte count right after an edit and becomes exact on a background thread once typing pauses (it can shrink again)
- [x] Swap the old `QPlainTextEdit` editor for the custom widget (`ViewEditor`), and delete the old one (`CodeEditor`, `PlainTextEditor`)
- [x] Right-click menu in the editor: Undo, Redo, Cut, Copy, Paste, Delete, Select All (also from the menu key). A right-click outside the selection moves the caret first. Not done: Paste Selection, and a Copy / Select All menu in the diff and conflict views

## Stage 2: Repo status
- [x] Detect a git repo from the opened folder
- [x] `GitCli` backend: run `git` with `LC_ALL=C`, capture stdout and stderr separately (`posix_spawn` + `poll`, cancellable)
- [x] Parse `git status --porcelain=v2 -z --branch`
- [x] Status panel: staged, unstaged, untracked lists
- [x] Refresh on file changes (inotify), debounced (`RepoWatcher`; ignored folders are not watched)
- [x] Use `GIT_OPTIONAL_LOCKS=0` for background refreshes
- [x] Parser tests against captured git output

## Stage 3: Diff viewer
- [x] Click a file in the status panel to show its diff
- [x] Unstaged (`git diff`) and staged (`git diff --cached`) views
- [x] Parse unified diff into hunks
- [x] Read-only view with add/remove coloring and line-number gutter
- [x] Handle binary files, renames, and very large diffs (cut at 32 MB)
- [x] First usable milestone: read-only git viewer

## Stage 4: Stage / unstage
- [x] File-level stage and unstage (`git add`, `git restore --staged`)
- [x] Hunk-level staging via generated patch + `git apply --cached`
- [x] Line-level staging: select lines in the diff, then Stage / Unstage / Discard lines
- [x] Discard changes with confirmation
- [x] Tests for patch generation

## Stage 5: Commit
- [x] Commit message box
- [x] Commit via `git commit -F -`
- [x] Amend last commit
- [x] Show hook output and errors clearly
- [x] Handle missing `user.name` / `user.email`

## Stage 6: Branches and merge
- [x] Show current branch (and detached HEAD)
- [x] List local and remote branches (click the branch name)
- [x] Checkout a branch, with warning on dirty tree
- [x] Create a branch (from the selection, or track a remote one)
- [x] Delete a branch (safe delete, confirmed force for unmerged)
- [x] Merge into the current branch (fast-forward, merge commit, or ff-only)
- [x] Merge in progress banner, conflicts listed, abort, finish by committing with git's prepared message

## Stage 7: Remotes (fetch, pull, push)
- [x] Remotes list (`git remote`), shown when publishing; add a remote from the Publish dialog
- [x] Fetch (all remotes), with a busy label and Cancel (no percentage: git prints none without a terminal)
- [x] Pull: fast-forward only, and when branches diverged offer a merge; stops on conflicts (reuses the merge banner)
- [x] Push the current branch; Publish sets the upstream on first push
- [x] Push one branch to several remotes in one go (arrow next to Push: Push to remotes)
- [x] Remember which remotes were chosen (kept in the repo's config as `panic.pushRemotes`); one-click "Push to a, b" in the Push menu
- [x] Force push only as `--force-with-lease`, behind a confirmation (amended commits)
- [x] Credentials: SSH keys and credential helpers work; password, passphrase and host-key questions open a dialog (`panic-askpass`)
- [x] Ahead/behind on the Pull and Push buttons, refreshed after fetch
- [x] Tests against local bare repositories
- [x] Ahead/behind for every remote branch in the branch list
- [x] Remove or rename a remote; edit its address
- [x] Fetch and push of tags
- [x] Several push addresses per remote: list, add, change, remove; the push result says how each address went

## Later
- [x] Commit graph: History dock (View menu), lane graph painted on the CPU, pages of 400 loaded while scrolling, message pane, read-only commit diff tab (double click or Enter), branch/tag here. Reads only while the dock is shown. Paging uses `--skip`, which slows down in very large repositories; `git cat-file --batch` or libgit2 could replace it
- [x] Rebase: "Rebase onto this" in the branch dialog opens a plan (keep, drop, squash, fixup, reorder) or runs a plain rebase; a banner shows the step and has Continue / Skip / Abort; conflicts open in the resolve tab. Not done: reword and edit steps, `--rebase-merges`, autosquash, and rebasing from the History graph
- [x] Conflict resolution: a tab per conflicted file with Accept Current / Incoming / Both on each conflict, Next/Previous, Undo, Save and Mark Resolved; files deleted on one side, binary and huge files take one side whole; "Use Current" / "Use Incoming" in the context menu. Not done: a three-way (base / ours / theirs / result) layout, and resolving while the file is open and edited in a tab
- [x] Native Wayland (`qt6-wayland`): Qt picks it by itself in a Wayland session; sets the app id (`panic`), installs `panic.desktop` and an icon (`cmake --install`). Checked on a headless weston: starts, 0% idle CPU, 0 wakeups/s. Not checked on a real seat: clipboard, middle-click paste, input methods, focus. Qt 6.4 scales by whole numbers only on Wayland (fractional needs Qt 6.5). The Wayland plugin probes EGL once at start-up (prints driver warnings where there is no GPU); there is no switch to stop it without a different warning
- [x] Files dock as a small file manager: right-click (or F2 / Delete in the tree) for New File, New Folder, Rename and Move to Trash. A new entry goes in the clicked folder, in the folder of a clicked file, or in the opened folder when you click empty space. Rename moves open tabs with the file (and the language follows the new extension). Delete only moves to the trash, after a confirmation, and closes its tabs. File > New File (Ctrl+N) asks for a name and creates it in the folder of the current tab's file (or the selected folder when the Files dock has focus), then opens it. Names never replace an existing file. Not done: reveal in the system file manager, undo of a rename or trash

- [x] File > Open File... (Ctrl+Shift+O). A file outside the opened folder but inside a git repository opens that repository's top folder first (found by looking for `.git` up the tree), then the file in a tab; a file inside the opened folder just opens. A file in no repository opens as it is, and the opened folder stays. `panic <file>` on the command line does the same

## Candidates (not started)
- [ ] Copy / Select All context menu in the diff and conflict views
- [ ] Paste Selection (middle-click clipboard) in the editor context menu
- [ ] Rebase: reword and edit steps, `--rebase-merges`, autosquash, rebasing from the History graph
- [ ] Conflicts: three-way (base / ours / theirs / result) layout; resolve while the file is open and edited in a tab
- [x] Patch files: a `.patch` or `.diff` opens in the diff viewer (File > Open, the file tree, the command line) with its hunks and lines. Hunk and selected-line buttons "Apply" (to the files) and "Stage" (to the index); buttons above it for the whole patch: Check (`git apply --check`), Apply, Apply and Stage (`--index`) and Revert (`--reverse`); errors show git's message (which file and line did not fit). Open tabs on the changed files reload. "Edit as Text" opens the plain editor; find-in-files and terminal links to a line in a patch open it as text. Needs an opened folder. Mail patches (`git format-patch`) show their header and apply their diff; `git am` (apply as a commit) is not offered. Patches that need another `-p` level or 3-way apply are not supported. Patch viewer tabs are not restored with the session.
  - Not supported (patch viewer): `git am` (mail patches apply their diff only, not as a commit); another `-p` level; 3-way apply (`--3way`); patches over 32 MB (the view is cut and cannot be applied); patch tabs restored with the session; use without an opened folder.
- [x] Code editor: Tab inserts one indent level (or the text of the selected lines shifted) and Shift+Tab takes one off, several lines at once; Tab no longer moves focus out of the editor. Enter after `{`, `(` or `[` (and `:` in Python) indents one level deeper, Enter between `{` and `}` puts the closer on its own line, and typing `}`, `)` or `]` on a line of only indentation takes one level off. The unit is the file's own (tabs, or the smallest space indent of 2 to 8 found in it), 4 spaces for a new file. Only for file types that are code (by extension); other files keep the indentation only. Not done: indent by syntax tree, dedent for `else` / `case`, Python dedent after `return`
- [x] Commit no longer raises the window's minimum height by as much (the result box is capped, not fixed), so a short window is not grown and maximized by the window manager; the cause on a real screen is not confirmed
- [x] Terminal: the cursor is repainted when it moves without the text changing (backspace, cursor-left while holding an arrow key), and output repaints only the changed rows and the cursor cells instead of the whole screen
- [x] Language mode: a button in the status bar (left of "UTF-8 LF") shows the language of the current file and opens a menu: Auto Detect (by file name), Plain Text, C, C++, CMake, Markdown, Python, JSON. The choice colors the text with that grammar whatever the file is called (for example C++ in a `.txt`), and decides what Enter indents after. It is per file: remembered by path across sessions (`languages/byFile` in the PANIC settings, the newest 500 files), a renamed open file keeps it; choosing Auto Detect forgets it. Not done: moving the choice when a folder or an unopened file is renamed or moved, (there is no Save As yet). Only for files in the code editor (not diff or terminal tabs). Limits: no other languages yet (only those with a grammar), no guessing from the content
- [x] Editor: the bracket next to the caret (just before it, else just after it) and its partner get a box; a bracket with no partner is red. `()`, `[]`, `{}` in code files (the ones Enter indents for, or a language chosen by hand); brackets in strings and comments do not count when the syntax colors know them (before the first colors arrive they do). Looks at most 200 KB from the caret. Not done: `<>` in templates, matching on a selection, jump to the matching bracket, colored nesting levels
- [x] Editor: in C-like code (anything with `{` as an opener, Python too) an `else` typed at the start of a line lines up with the `if` (or `else if`) above it that has no braces; `case` / `default:` with the `case` before it (nested switches are skipped). Not done: `public:` / `private:`, `else` after a body of several nested statements (`if (a) for (;;) x(); else`), `break` dedent, Python `elif` / `except` / `finally`
- [x] Code editor: a file deleted or changed outside PANIC while it is open in a tab (another program, `git checkout`, a terminal). Checked when the window gets focus, when a tab comes to the front and when git reports its status (a few `stat` calls, no watcher, nothing runs while idle). A changed file always asks, whether the tab has unsaved edits or not (asked once per change, for the tab in front; the others ask when they come to the front): Use Disk Version (gives up the edits), Keep Mine (the tab stays, and counts as unsaved; saving still warns before it overwrites the newer file; the warning now also compares the size, not only the time). A deleted file keeps its tab, marked "(deleted)", and asks: Save As, Keep Open or Close Tab; Save on such a tab goes to Save As, it never re-creates the old file by itself, and closing it asks like a tab with edits. A file that comes back is compared again. Compare... shows the differences (disk lines "-", yours "+") in a window and then asks again. Not done: a side by side view of the two versions, a banner instead of a dialog, watching files while PANIC is in front (a change made while you type is found at the next tab switch or focus)
- [x] Tests for `MainWindow` (`tst_MainWindow`, 30 tests: docks and menus, terminals between the panel and the editor area, opening files from a terminal and from Find in Files, reloading replaced files, session). `MainWindow` is now the `panic_window` library; `panic` is only `main()`. Still untested: the git, branch, remote and file-tree actions, which need dialogs answered.
- [ ] Markdown: highlight fenced code blocks by their language, tables, front matter
- [ ] Markdown: emphasis inside a heading loses the heading colour
- [ ] Python: type hints such as `list[int]` are only partly coloured
- [ ] Fractional scaling on Wayland needs Qt 6.5 or later
- [ ] Check clipboard, input methods and focus on a real Wayland seat
- [ ] History graph: `--skip` paging is slow in huge repositories
- [x] Files dock: drag and drop, Copy / Cut / Paste. Drag rows (several with Ctrl/Shift-click) onto a folder, onto a file (its folder) or onto empty space (the opened folder): inside the tree a drop moves, with Ctrl held it copies; from another program it does what that program asks for, and copies when it does not say. Dragging out hands other programs file URLs (and the paths as text), so a file manager, a terminal or a mail window takes them. Copy / Cut / Paste (Ctrl+C / X / V in the tree, and in the right-click menu) use the clipboard of GNOME and KDE file managers, both ways; Paste goes to the selected folder (or the folder of the selected file, or the opened folder), and a Cut clears the clipboard once pasted. Hovering over a closed folder while dragging opens it after 0.7 s; the tree scrolls near its top and bottom edge. Names never replace anything: a clash is reported and skipped, except that a copy into its own folder becomes "name copy.ext". A folder cannot go into itself. Open tabs (and their language choice) follow a moved file or folder. A folder moved to another drive is copied and then removed, only once the copy is whole. Symbolic links are copied as links. Not done: undo of a move, a progress bar or cancel for big copies (they run in the window's thread, so a huge copy freezes it for a while), moving the files of an open folder onto the editor area to open them, dropping files from outside on the editor, keeping a moved file's git-status icon state, the drag image showing the real row icons
- [x] Files dropped on the editor area (or anywhere on the window that does not take them itself) open as tabs, wherever they come from: a file manager, or PANIC's own tree. The opened folder does not change, whether the file is inside it or not; a file that is already open is switched to. Folders in a drop are ignored (a drop of only folders is refused). Not done: a dropped folder opening as the project, dropping on a terminal (pasting the path), dropping a patch into the apply flow
- [x] One instance: `panic file.txt` (or several files, or the launcher's "Open With") hands the files to a PANIC that is already running and exits at once; the running window opens them as tabs (in the repository of the first one when it has no folder open yet, as they are otherwise) and comes to the front (or its taskbar entry lights up where the desktop does not let programs take the focus, as on some Wayland compositors). Only files are handed over: a folder on the command line, or no arguments at all, starts a window of its own as before, and `--new-instance` (`-n`) starts one anyway. The link is a socket in `$XDG_RUNTIME_DIR` (else the temp folder), `panic-<uid>.sock`, reachable by its user only, carrying a list of absolute paths and nothing else (at most 256 KB and 200 files, a client that does not finish within 2 s is dropped). A socket left by a crashed PANIC is replaced; a PANIC that does not answer is bypassed and the file opens in a new window. Nothing runs while idle. Not done: asking a running PANIC to open a folder, a setting to turn it off, choosing between several running windows (the first started one takes the files)
- [ ] Files dock: reveal in the system file manager
- [x] Unsaved text is never lost: a copy of every tab with unsaved edits (and of a deleted file's text, and of untitled buffers) is written to `~/.local/share/panic/recovery/` (`$XDG_DATA_HOME`; the folder and the files readable by you only, one file per tab with a JSON line and the text) three seconds after the first edit of a burst, so nothing runs while idle. Closing the window no longer asks: unsaved tabs are kept and come back, still marked modified, at the next start (File > Keep Unsaved Changes on Exit turns that off and brings the old Save / Discard / Cancel question back). A copy is removed when the tab is saved, closed with Discard or read again from disk. Restored edits are an undoable edit of the file as it is on disk, and if the file changed meanwhile you are asked before anything can overwrite it. A second PANIC (`--new-instance`) does not touch the folder while the first one owns it (lock file). Limits: 32 MB of text per tab (bigger ones are not kept, the status bar says so once); the copy is written on the UI thread; no caret or scroll position
- [x] Untitled buffers: File > New Untitled (Ctrl+Shift+N) opens "Untitled-1", "Untitled-2", ... with no file; Save (Ctrl+S) asks where (Save As), File > Save As (Ctrl+Shift+S) works on any tab (the tab then follows the new file, the language follows the new extension and a language chosen by hand is kept). Save As refuses a file that is open in another tab and a folder that does not exist, and keeps the line endings and BOM of the tab. An untitled buffer with text is kept like any unsaved tab; an empty one closes without a question
- [x] Window layout is remembered: position, size, maximised state, and the docks (floating or docked, hidden, sizes, sides), saved when the window closes (`window/geometry` and `window/state` in the PANIC settings; a layout version resets only the docks when they change). Not done: a settings dialog, saving while running (a crash loses the session's layout), and window position on Wayland (the compositor decides it)
- [x] First start with no saved settings: the window is 80% of the screen's usable area (never below 640x400 unless the screen is smaller), centred. A saved window that is off every screen (monitor unplugged) is centred and shrunk to fit; one bigger than its screen is shrunk
- [x] The session is remembered: the opened folder and the files that had a tab (in order, with the one in front) are saved when the window closes and reopened at the next start (`session/*` in the PANIC settings). Starting with a file or folder on the command line skips it. Folders and files that are gone are skipped. Paths only (unsaved text is kept separately, see the recovery copies below); diff / conflict tabs are not reopened. Not done: caret position and scroll per file, saving while running (a crash loses the session), a setting to turn it off
- [x] Terminal emulator inside the app: a "Terminal" dock (View > Terminal, Ctrl+`; View > New Terminal, Ctrl+Shift+T) with tabs, started in the opened folder. The "+" button opens the default shell; its menu lists the installed shells (/etc/shells and `$SHELL`) and picks the default (remembered). xterm-compatible: 16/256/truecolor, scroll regions, alternate screen, mouse reports, bracketed paste, scrollback, selection (copy, primary selection, middle-click paste), IME. Event-driven (no timers while idle).
  - Limits: no combining characters drawn, wide-character widths approximate, no reflow when resized, no sixel, no OSC 52 clipboard *read* (by design, so a program cannot read what you copied).
  - Links: OSC 8 hyperlinks, plain URLs (http/https/ftp/mailto) and existing files with `:line:col`, opened with Ctrl+click; detection runs only while Ctrl is held over the view.
  - OSC 52: programs can set the clipboard / selection (up to 1 MiB; context menu "Allow Programs to Set Clipboard" turns it off). The "?" query is ignored.
  - Cursor blink: on by default, stops after about 10 s without input so idle CPU stays 0 (context menu "Blinking Cursor" to turn it off).
  - Terminals can be moved to the editor area (tab context menu, View > New Terminal in Editor Area) and back.
- [x] Find and Find & Replace in the code editor: Edit > Find (Ctrl+F), Find Next / Previous (F3 / Shift+F3, also with the bar closed), Replace (Ctrl+H). A bar under the tabs; typing marks every match (yellow, the selected one orange) and selects the first from the caret, with a "3 of 12" count ("100000+" past the limit). Options: match case (Aa), whole word (W), regular expression (.*, with \1 / $1 groups, \n, \t in the replacement); they are remembered. Enter / Shift+Enter next / previous, Esc closes. Replace replaces the selected match and moves on; Replace All is one undo step. The search and Replace All run on a thread of their own, and the text is searched in windows of whole lines (about 256 KB), so a huge file stays responsive. Not done: a match that crosses a window edge is missed (needs a pattern over 256 KB of lines); empty regex matches are skipped; Next / Previous with a stale count searches on the UI thread (can pause on a 100 MB file); find in the diff and conflict views; Replace All over a selection only; multi-cursor from Find All
- [x] Find in Files: a "Search" dock (Edit > Find in Files, Ctrl+Shift+F; the editor selection seeds it) next to History. Searches the opened folder as you type (300 ms after the last key; Enter at once) on a thread of its own, so it can be cancelled by typing on. Inside a git repository it searches the tracked and the untracked-but-not-ignored files (`git ls-files`), elsewhere every file except `.git`; symbolic links are not followed. Match case, whole word, regular expression, and "files to include / exclude" globs (`*.cpp, src/`, `build/`, `src/**/*.h`; a bare name matches at any depth). Results are grouped by file with the line and the match highlighted; Enter or a click opens the file at the match, selects it and fills the find bar, so F3 carries on in that file. Files with unsaved changes are searched as they are in the editor. Replace All writes the checked matches (a checkbox per match and per file) after a confirmation, only into files that have not changed since the search (size and time), are valid UTF-8, are not binary and do not mix line endings; line endings, BOM and permissions are kept, writes are atomic, and open tabs without edits are reloaded. Files with unsaved edits are never written. Limits: 10 MB per file, 10000 matches (1000 per file); a match cannot span past the 256 KB search window; matches are plain rows (no context lines); no "replace in selection of files"; no undo (use git); results are not updated when files change after the search; not run under ThreadSanitizer (it aborts on a process started from a thread); the `MainWindow` glue (dock, opening a match, reloading tabs) is untested
