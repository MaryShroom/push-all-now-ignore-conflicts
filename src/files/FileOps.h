#pragma once

#include <QString>

// File and folder operations behind the Files dock. No widgets here, so they
// can be tested without a window.
namespace fileops {

struct Result {
    QString path;  // the file or folder made, or its new path
    QString error; // empty on success
    bool ok() const { return error.isEmpty(); }
};

// Empty when `name` can be one entry of a folder; otherwise why not.
QString validateName(const QString &name);

// Makes an empty file / a folder called `name` inside `dir`. Never replaces
// anything that is already there.
Result createFile(const QString &dir, const QString &name);
Result createFolder(const QString &dir, const QString &name);

// Gives the file or folder at `path` a new name in the same folder.
Result rename(const QString &path, const QString &newName);

// Moves to the desktop trash; nothing is deleted for good.
Result moveToTrash(const QString &path);

// Where `path` ends up when the folder or file `from` is renamed to `to`.
// Returns `path` unchanged when it is not `from` or inside it.
QString retarget(const QString &path, const QString &from, const QString &to);

// True when `path` is `base` or lies inside it.
bool isInside(const QString &path, const QString &base);

// The top folder of the git repository that holds `path` (a file or a folder):
// the nearest folder up the tree with a `.git` entry (a folder, or a file in
// worktrees and submodules). Empty when there is none. Reads no git output.
QString findRepoRoot(const QString &path);

} // namespace fileops
