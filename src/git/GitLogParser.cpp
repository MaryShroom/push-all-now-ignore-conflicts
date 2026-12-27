#include "GitLogParser.h"

namespace {

GitError invalidOutput()
{
    GitError error;
    error.kind = GitErrorKind::InvalidOutput;
    error.message = QStringLiteral("Unexpected git log output");
    return error;
}

bool takePrefix(QByteArray &name, const char *prefix)
{
    const QByteArray p(prefix);
    if (!name.startsWith(p))
        return false;
    name.remove(0, p.size());
    return true;
}

} // namespace

QList<GitRef> parseDecorations(const QByteArray &text)
{
    QList<GitRef> refs;
    if (text.isEmpty())
        return refs;
    for (QByteArray item : text.split(',')) {
        item = item.trimmed();
        if (item.isEmpty())
            continue;
        GitRef ref;
        if (item == "HEAD") {
            ref.name = QStringLiteral("HEAD");
            ref.kind = GitRef::Kind::Head;
            ref.current = true;
            refs.append(ref);
            continue;
        }
        if (takePrefix(item, "HEAD -> ")) {
            ref.current = true;
            item = item.trimmed();
        }
        if (takePrefix(item, "tag: ")) {
            if (!takePrefix(item, "refs/tags/"))
                continue;
            ref.kind = GitRef::Kind::Tag;
        } else if (takePrefix(item, "refs/heads/")) {
            ref.kind = GitRef::Kind::Branch;
        } else if (takePrefix(item, "refs/remotes/")) {
            if (item.endsWith("/HEAD"))
                continue; // origin/HEAD says nothing a reader wants
            ref.kind = GitRef::Kind::Remote;
        } else {
            continue; // refs/stash, refs/notes, ...
        }
        ref.name = QString::fromUtf8(item);
        refs.append(ref);
    }
    return refs;
}

GitResult<QList<GitCommit>> parseLog(const QByteArray &output)
{
    QList<GitCommit> commits;
    qsizetype pos = 0;
    while (pos < output.size()) {
        qsizetype end = output.indexOf('\0', pos);
        if (end < 0)
            end = output.size();
        const QByteArray record = output.mid(pos, end - pos);
        pos = end + 1;
        if (record.trimmed().isEmpty())
            continue;
        // The subject is the last field and cannot hold a separator, but be safe.
        const QList<QByteArray> fields = record.split('\x1f');
        if (fields.size() < 7)
            return invalidOutput();
        GitCommit commit;
        commit.hash = QString::fromLatin1(fields[0]).trimmed();
        if (commit.hash.size() < 40)
            return invalidOutput();
        for (const QByteArray &parent : fields[1].split(' ')) {
            if (!parent.isEmpty())
                commit.parents.append(QString::fromLatin1(parent));
        }
        commit.authorName = QString::fromUtf8(fields[2]);
        commit.authorEmail = QString::fromUtf8(fields[3]);
        commit.time = fields[4].toLongLong();
        commit.refs = parseDecorations(fields[5]);
        QByteArray subject = fields[6];
        for (qsizetype i = 7; i < fields.size(); ++i)
            subject += '\x1f' + fields[i];
        commit.subject = QString::fromUtf8(subject);
        commits.append(std::move(commit));
    }
    return commits;
}
