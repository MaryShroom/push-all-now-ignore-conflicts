#pragma once

#include "GitTypes.h"

// Parses the output of `git status --porcelain=v2 -z --branch`.
// Paths are decoded as UTF-8. Ignored entries ("!") are skipped.
// Fails with GitErrorKind::InvalidOutput if the output is not in that format.
GitResult<GitStatus> parseStatusV2(const QByteArray &output);
