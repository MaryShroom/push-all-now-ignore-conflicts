#include "GitStatusParser.h"

#include <optional>

namespace {

GitError invalid(const QString &what, const QByteArray &record)
{
    GitError error;
    error.kind = GitErrorKind::InvalidOutput;
    error.message = QStringLiteral("Unexpected git status output: %1").arg(what);
    error.stderrText = QString::fromUtf8(record.left(200));
    return error;
}

std::optional<GitFileState> stateFromChar(char c)
{
    switch (c) {
    case '.': return GitFileState::Unmodified;
    case 'M': return GitFileState::Modified;
    case 'T': return GitFileState::TypeChanged;
    case 'A': return GitFileState::Added;
    case 'D': return GitFileState::Deleted;
    case 'R': return GitFileState::Renamed;
    case 'C': return GitFileState::Copied;
    default: return std::nullopt;
    }
}

// Splits off the first `count` space-separated fields. What is left over is
// the path, which may itself contain spaces. Returns false if there are fewer
// than `count` fields plus a non-empty path.
bool splitFields(const QByteArray &record, int count, QList<QByteArray> &fields, QByteArray &rest)
{
    fields.clear();
    qsizetype pos = 0;
    for (int i = 0; i < count; ++i) {
        const qsizetype space = record.indexOf(' ', pos);
        if (space < 0)
            return false;
        fields.append(record.mid(pos, space - pos));
        pos = space + 1;
    }
    rest = record.mid(pos);
    return !rest.isEmpty();
}

bool parseXY(const QByteArray &xy, GitStatusEntry &entry)
{
    if (xy.size() != 2)
        return false;
    const auto index = stateFromChar(xy[0]);
    const auto worktree = stateFromChar(xy[1]);
    if (!index || !worktree)
        return false;
    entry.index = *index;
    entry.worktree = *worktree;
    return true;
}

GitConflictKind conflictKind(const QByteArray &xy)
{
    if (xy == "UU") return GitConflictKind::BothModified;
    if (xy == "AA") return GitConflictKind::BothAdded;
    if (xy == "DD") return GitConflictKind::BothDeleted;
    if (xy == "AU") return GitConflictKind::AddedByUs;
    if (xy == "UA") return GitConflictKind::AddedByThem;
    if (xy == "DU") return GitConflictKind::DeletedByUs;
    if (xy == "UD") return GitConflictKind::DeletedByThem;
    return GitConflictKind::BothModified; // unknown: treat like the common case
}

} // namespace

GitResult<GitStatus> parseStatusV2(const QByteArray &output)
{
    GitStatus status;

    // Records end with NUL. A rename or copy is followed by one more record
    // that holds the original path.
    qsizetype pos = 0;
    auto next = [&](QByteArray &record) {
        if (pos >= output.size())
            return false;
        qsizetype end = output.indexOf('\0', pos);
        if (end < 0)
            end = output.size(); // tolerate a missing final NUL
        record = output.mid(pos, end - pos);
        pos = end + 1;
        return true;
    };

    QByteArray record;
    QList<QByteArray> fields;
    QByteArray path;
    while (next(record)) {
        if (record.isEmpty())
            continue;

        const char kind = record[0];
        if (kind == '#') {
            // "# branch.head main", and headers we do not know are skipped.
            const QByteArray body = record.mid(2);
            if (body.startsWith("branch.oid ")) {
                const QByteArray oid = body.mid(11);
                status.branch.oid = oid == "(initial)" ? QString() : QString::fromLatin1(oid);
            } else if (body.startsWith("branch.head ")) {
                const QByteArray head = body.mid(12);
                status.branch.detached = head == "(detached)";
                status.branch.head = status.branch.detached ? QString() : QString::fromUtf8(head);
            } else if (body.startsWith("branch.upstream ")) {
                status.branch.upstream = QString::fromUtf8(body.mid(16));
            } else if (body.startsWith("branch.ab ")) {
                // "+3 -1"
                const QList<QByteArray> parts = body.mid(10).split(' ');
                bool aheadOk = false;
                bool behindOk = false;
                int ahead = 0;
                int behind = 0;
                if (parts.size() == 2 && parts[0].startsWith('+') && parts[1].startsWith('-')) {
                    ahead = parts[0].mid(1).toInt(&aheadOk);
                    behind = parts[1].mid(1).toInt(&behindOk);
                }
                if (!aheadOk || !behindOk)
                    return invalid(QStringLiteral("bad branch.ab"), record);
                status.branch.ahead = ahead;
                status.branch.behind = behind;
            }
            continue;
        }

        GitStatusEntry entry;
        if (kind == '1') {
            // 1 XY sub mH mI mW hH hI path
            if (!splitFields(record, 8, fields, path) || !parseXY(fields[1], entry))
                return invalid(QStringLiteral("bad changed entry"), record);
            entry.path = QString::fromUtf8(path);
        } else if (kind == '2') {
            // 2 XY sub mH mI mW hH hI Xscore path, then the original path
            QByteArray orig;
            if (!splitFields(record, 9, fields, path) || !parseXY(fields[1], entry)
                || !next(orig) || orig.isEmpty())
                return invalid(QStringLiteral("bad renamed entry"), record);
            entry.path = QString::fromUtf8(path);
            entry.origPath = QString::fromUtf8(orig);
        } else if (kind == 'u') {
            // u XY sub m1 m2 m3 mW h1 h2 h3 path
            if (!splitFields(record, 10, fields, path) || fields[1].size() != 2)
                return invalid(QStringLiteral("bad unmerged entry"), record);
            entry.unmerged = true;
            entry.conflict = conflictKind(fields[1]);
            entry.path = QString::fromUtf8(path);
        } else if (kind == '?') {
            // ? path
            if (record.size() < 3 || record[1] != ' ')
                return invalid(QStringLiteral("bad untracked entry"), record);
            entry.untracked = true;
            entry.path = QString::fromUtf8(record.mid(2));
        } else if (kind == '!') {
            continue; // ignored files are not shown
        } else {
            return invalid(QStringLiteral("unknown record type"), record);
        }
        status.entries.append(std::move(entry));
    }

    return status;
}
