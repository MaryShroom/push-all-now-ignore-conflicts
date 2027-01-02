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

// Why `path` cannot go into the folder `dir` (moved or copied): it is gone, `dir`
// is not a folder, or `dir` is the folder itself or inside it. Empty when it can.
QString transferProblem(const QString &path, const QString &dir);

// Moves the file or folder at `path` into the folder `dir`. Never replaces
// anything: a name already there is an error. Moving into the folder it is
// already in does nothing (and is not an error). A folder that cannot be
// renamed across drives is copied and then removed, but only once the copy is
// whole. `path` in the result is the new path.
Result moveInto(const QString &path, const QString &dir);

// Copies the file or folder (with what is inside it) into `dir`. Never replaces
// anything: a name already there is an error, except in the folder the item
// already lives in, where the copy gets a new name ("a copy.txt").
Result copyInto(const QString &path, const QString &dir);

// "a.txt" becomes "a copy.txt", then "a copy 2.txt", ... the first that is free in `dir`.
QString copyName(const QString &dir, const QString &name);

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
