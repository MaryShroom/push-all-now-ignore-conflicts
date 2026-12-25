#pragma once

#include "GitBackend.h"

#include <QList>

// Sending one branch to several remotes, one after the other: what you would
// do by hand with `git push origin main`, then `git push gitlab main`.

struct GitPushTarget {
    QString remote;
    QString branch; // the name on that remote
    bool setUpstream = false;
};

// Pushes `localBranch` to every target. A remote that refuses does not stop
// the others. When all succeed the result holds each remote's output under a
// heading. When any failed it is an error of the first failure's kind, and its
// text lists every remote with how it went.
inline GitResult<GitOutput> pushToRemotes(GitBackend &git, const QString &localBranch,
                                          const QList<GitPushTarget> &targets, bool forceWithLease,
                                          std::stop_token stop = {})
{
    QString report;
    bool failed = false;
    GitError firstFailure;
    for (const GitPushTarget &t : targets) {
        if (stop.stop_requested())
            return gitCancelledError();
        const GitResult<GitOutput> result =
            git.push(t.remote, localBranch, t.branch, t.setUpstream, forceWithLease, stop);
        if (!result && result.error().kind == GitErrorKind::Cancelled)
            return result.error();
        if (!report.isEmpty())
            report += QLatin1Char('\n');
        if (result) {
            report += QStringLiteral("== %1: pushed ==\n").arg(t.remote);
            report += (result.value().stdoutText + result.value().stderrText).trimmed();
        } else {
            if (!failed)
                firstFailure = result.error();
            failed = true;
            const QString why = result.error().stderrText.trimmed().isEmpty() ? result.error().message
                                                                              : result.error().stderrText.trimmed();
            report += QStringLiteral("== %1: FAILED ==\n").arg(t.remote) + why;
        }
        report += QLatin1Char('\n');
    }
    if (failed) {
        firstFailure.stderrText = report.trimmed();
        return firstFailure;
    }
    GitOutput out;
    out.stderrText = report.trimmed();
    return out;
}
