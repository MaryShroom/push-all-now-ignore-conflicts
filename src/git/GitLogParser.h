#pragma once

#include "GitTypes.h"

// The format string GitCli passes to `git log` and parseLog reads back: fields
// are separated by 0x1f, commits by NUL (log -z).
inline const char *const kGitLogFormat = "%H%x1f%P%x1f%an%x1f%ae%x1f%at%x1f%D%x1f%s";

// Parses `git log -z --decorate=full --format=<kGitLogFormat>`. A record that
// is not in that shape is an error, so a changed git is noticed, not hidden.
GitResult<QList<GitCommit>> parseLog(const QByteArray &output);

// Parses the %D text of one commit ("HEAD -> refs/heads/main, tag: refs/tags/v1,
// refs/remotes/origin/main") written with --decorate=full. origin/HEAD and
// other refs that are not branches or tags are left out.
QList<GitRef> parseDecorations(const QByteArray &text);
