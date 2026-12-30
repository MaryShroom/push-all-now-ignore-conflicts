#include "FileSearch.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QSaveFile>
#include <QStringDecoder>
#include <algorithm>
#include <chrono>
#include <thread>

namespace filesearch {

namespace {

constexpr int kSniffBytes = 8192;
constexpr int kMaxPreviewBytes = 300;
const QByteArray kBom("\xEF\xBB\xBF", 3);

// A glob as a regular expression over a whole relative path.
QRegularExpression globToRegex(QString glob)
{
    while (glob.startsWith(QStringLiteral("./")))
        glob.remove(0, 2);
    while (glob.startsWith(QLatin1Char('/')))
        glob.remove(0, 1);
    while (glob.endsWith(QLatin1Char('/')))
        glob.chop(1);
    if (glob.isEmpty())
        return {};
    if (!glob.contains(QLatin1Char('/')))
        glob.prepend(QStringLiteral("**/"));

    QString re = QStringLiteral("^");
    for (qsizetype i = 0; i < glob.size(); ++i) {
        const QChar c = glob.at(i);
        if (c == QLatin1Char('*')) {
            if (i + 1 < glob.size() && glob.at(i + 1) == QLatin1Char('*')) {
                ++i;
                if (i + 1 < glob.size() && glob.at(i + 1) == QLatin1Char('/')) {
                    ++i;
                    re += QStringLiteral("(?:.*/)?"); // "**/" also matches nothing
                } else {
                    re += QStringLiteral(".*");
                }
            } else {
                re += QStringLiteral("[^/]*");
            }
        } else if (c == QLatin1Char('?')) {
            re += QStringLiteral("[^/]");
        } else if (c == QLatin1Char('[')) {
            const qsizetype close = glob.indexOf(QLatin1Char(']'), i + 2);
            if (close < 0) {
                re += QStringLiteral("\\[");
            } else {
                QString set = glob.mid(i + 1, close - i - 1);
                if (set.startsWith(QLatin1Char('!')))
                    set[0] = QLatin1Char('^');
                set.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
                re += QLatin1Char('[') + set + QLatin1Char(']');
                i = close;
            }
        } else {
            re += QRegularExpression::escape(QString(c));
        }
    }
    re += QStringLiteral("(?:/.*)?$"); // a folder takes what is under it
    return QRegularExpression(re);
}

bool stopSoon(std::stop_token stop) { return stop.stop_requested(); }

QStringList gitFiles(const QString &root, std::stop_token stop, bool *ok)
{
    *ok = false;
    QProcess git;
    git.setWorkingDirectory(root);
    git.setProcessChannelMode(QProcess::SeparateChannels);
    git.start(QStringLiteral("git"), {QStringLiteral("ls-files"), QStringLiteral("-z"), QStringLiteral("--cached"),
                                      QStringLiteral("--others"), QStringLiteral("--exclude-standard")});
    if (!git.waitForStarted(5000))
        return {};
    QByteArray out;
    while (!git.waitForFinished(20)) {
        out += git.readAllStandardOutput();
        if (git.state() == QProcess::NotRunning)
            break;
        if (stopSoon(stop)) {
            git.kill();
            git.waitForFinished(2000);
            return {};
        }
    }
    out += git.readAllStandardOutput();
    if (git.exitStatus() != QProcess::NormalExit || git.exitCode() != 0)
        return {};
    *ok = true;
    QStringList files;
    for (const QByteArray &part : out.split('\0')) {
        if (!part.isEmpty())
            files.append(QString::fromUtf8(part));
    }
    return files;
}

QStringList walkFiles(const QString &root, std::stop_token stop)
{
    QStringList files;
    const QDir dir(root);
    QDirIterator it(root, QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden | QDir::NoSymLinks,
                    QDirIterator::Subdirectories);
    int counter = 0;
    while (it.hasNext()) {
        const QString path = it.next();
        if ((++counter & 255) == 0 && stopSoon(stop))
            return {};
        const QString rel = dir.relativeFilePath(path);
        if (rel == QStringLiteral(".git") || rel.startsWith(QStringLiteral(".git/")) || rel.contains(QStringLiteral("/.git/")))
            continue;
        if (it.fileInfo().isFile())
            files.append(rel);
    }
    return files;
}

// Where the line of `offset` starts and ends in the rope (end excludes "\n").
struct LineSpan {
    size_t start;
    size_t end;
    int number;
};
LineSpan lineAt(const Rope &rope, size_t offset)
{
    const size_t line = rope.lineOfOffset(offset);
    const size_t start = rope.lineStart(line);
    size_t end = line + 1 < rope.lineCount() ? rope.lineStart(line + 1) - 1 : rope.size();
    if (end < start)
        end = start;
    return {start, end, int(line)};
}

int utf16Size(const std::string &bytes) { return int(QString::fromUtf8(bytes.data(), qsizetype(bytes.size())).size()); }

LineHit makeHit(const Rope &rope, search::Match match)
{
    LineHit hit;
    const LineSpan line = lineAt(rope, match.start);
    hit.line = line.number;
    hit.offset = match.start;
    const size_t matchEnd = std::min(match.end, line.end);

    hit.column = utf16Size(rope.substr(line.start, match.start - line.start));
    hit.length = utf16Size(rope.substr(match.start, matchEnd > match.start ? matchEnd - match.start : 0));

    // The text to show: the whole line, or a window of it around the match when it is long.
    size_t from = line.start;
    size_t to = line.end;
    if (to - from > size_t(kMaxPreviewBytes)) {
        from = match.start > size_t(kMaxPreviewBytes / 3) ? match.start - kMaxPreviewBytes / 3 : 0;
        from = std::max(from, line.start);
        to = std::min(line.end, from + size_t(kMaxPreviewBytes));
        auto continuation = [&](size_t at) {
            return at < rope.size() && (static_cast<unsigned char>(rope.byteAt(at)) & 0xC0) == 0x80;
        };
        while (from < match.start && continuation(from))
            ++from;
        while (to > matchEnd && to < line.end && continuation(to))
            --to; // never cut a character in two
        if (to < matchEnd)
            to = matchEnd;
    }
    QString text = QString::fromUtf8(rope.substr(from, to - from).c_str());
    const int before = utf16Size(rope.substr(from, match.start - from));
    int shown = std::min(hit.length, std::max(0, int(text.size()) - before));

    // Leading blanks are not worth the room.
    int trim = 0;
    while (trim < text.size() && trim < before && text.at(trim).isSpace())
        ++trim;
    text.remove(0, trim);
    hit.text = text;
    hit.textColumn = before - trim;
    hit.textLength = shown;
    if (from > line.start)
        hit.text.prepend(QChar(0x2026)), hit.textColumn += 1;
    if (to < line.end)
        hit.text.append(QChar(0x2026));
    return hit;
}

} // namespace

GlobSet GlobSet::parse(const QString &list)
{
    GlobSet set;
    QString normalized = list;
    normalized.replace(QLatin1Char('\n'), QLatin1Char(','));
    for (const QString &part : normalized.split(QLatin1Char(','))) {
        const QString glob = part.trimmed();
        if (glob.isEmpty())
            continue;
        const QRegularExpression re = globToRegex(glob);
        if (re.isValid() && !re.pattern().isEmpty())
            set.m_patterns.append(re);
    }
    return set;
}

bool GlobSet::matches(const QString &relativePath) const
{
    for (const QRegularExpression &re : m_patterns) {
        if (re.match(relativePath).hasMatch())
            return true;
    }
    return false;
}

QStringList listFiles(const QString &root, std::stop_token stop, bool *usedGit)
{
    bool ok = false;
    QStringList files = gitFiles(root, stop, &ok);
    if (usedGit)
        *usedGit = ok;
    if (!ok) {
        if (stopSoon(stop))
            return {};
        files = walkFiles(root, stop);
    }
    files.removeDuplicates();
    std::sort(files.begin(), files.end());
    return files;
}

Skip loadFile(const QString &path, qint64 maxBytes, Loaded *out)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return Skip::Unreadable;
    if (file.size() > maxBytes)
        return Skip::TooLarge;
    QByteArray bytes = file.readAll();
    out->bom = bytes.startsWith(kBom);
    if (out->bom)
        bytes.remove(0, kBom.size());
    if (bytes.left(kSniffBytes).contains('\0'))
        return Skip::Binary;
    if (!QByteArrayView(bytes).isValidUtf8())
        return Skip::Encoding;

    int lf = 0, crlf = 0, cr = 0;
    if (bytes.contains('\r')) {
        for (qsizetype i = 0; i < bytes.size(); ++i) {
            if (bytes.at(i) == '\r') {
                if (i + 1 < bytes.size() && bytes.at(i + 1) == '\n') {
                    ++crlf;
                    ++i;
                } else {
                    ++cr;
                }
            } else if (bytes.at(i) == '\n') {
                ++lf;
            }
        }
        out->mixedEol = (lf > 0) + (crlf > 0) + (cr > 0) > 1;
        if (crlf > 0 && crlf >= lf && crlf >= cr)
            out->eol = QStringLiteral("\r\n");
        else if (cr > lf && cr > crlf)
            out->eol = QStringLiteral("\r");
        bytes.replace("\r\n", "\n");
        bytes.replace('\r', '\n');
    }
    out->text.assign(bytes.constData(), size_t(bytes.size()));
    return Skip::None;
}

Summary run(const Params &params, std::stop_token stop, const std::function<void(FileResult &&)> &onResult)
{
    Summary summary;
    const QStringList files = listFiles(params.root, stop, &summary.usedGit);
    if (stopSoon(stop)) {
        summary.stopped = true;
        return summary;
    }
    summary.filesListed = size_t(files.size());
    const QDir dir(params.root);

    for (const QString &rel : files) {
        if (stopSoon(stop)) {
            summary.stopped = true;
            return summary;
        }
        if (!params.include.isEmpty() && !params.include.matches(rel))
            continue;
        if (params.exclude.matches(rel))
            continue;
        const QString path = dir.absoluteFilePath(rel);
        const QFileInfo info(path);
        if (!info.isFile() || info.isSymLink())
            continue;

        FileResult result;
        result.path = path;
        result.relativePath = rel;
        result.size = info.size();
        result.mtimeMs = info.lastModified().toMSecsSinceEpoch();

        Loaded loaded;
        const auto unsaved = params.unsaved.constFind(path);
        if (unsaved != params.unsaved.constEnd()) {
            loaded.text = unsaved->toUtf8().toStdString();
            result.unsaved = true;
        } else {
            const Skip skip = loadFile(path, params.maxFileBytes, &loaded);
            if (skip == Skip::Binary) {
                ++summary.skippedBinary;
                continue;
            }
            if (skip == Skip::TooLarge) {
                ++summary.skippedLarge;
                continue;
            }
            if (skip == Skip::Encoding) {
                ++summary.skippedEncoding;
                continue;
            }
            if (skip != Skip::None)
                continue;
        }
        ++summary.filesSearched;

        const Rope rope{std::string_view(loaded.text)};
        const size_t room = params.maxMatches - summary.matches;
        const size_t perFile = std::min(params.maxPerFile, room);
        bool limited = false;
        const std::vector<search::Match> matches = search::findAll(rope, params.query, perFile, stop, &limited);
        if (stopSoon(stop)) {
            summary.stopped = true;
            return summary;
        }
        if (matches.empty())
            continue;
        result.truncated = limited;
        result.hits.reserve(matches.size());
        for (const search::Match &m : matches)
            result.hits.push_back(makeHit(rope, m));
        summary.matches += result.hits.size();
        ++summary.filesWithMatches;
        onResult(std::move(result));
        if (summary.matches >= params.maxMatches) {
            summary.limited = true;
            return summary;
        }
    }
    return summary;
}

ReplaceResult replaceInFile(const QString &path, const search::Query &query, const QString &replacement,
                            const std::set<size_t> &chosen, qint64 expectedSize, qint64 expectedMtimeMs,
                            qint64 maxBytes)
{
    using Status = ReplaceResult::Status;
    auto fail = [](Status status, const QString &why) {
        ReplaceResult r;
        r.status = status;
        r.message = why;
        return r;
    };
    if (!query.isValid())
        return fail(Status::Invalid, QStringLiteral("the search is not valid"));
    const QFileInfo info(path);
    if (!info.isFile())
        return fail(Status::Unreadable, QStringLiteral("the file is gone"));
    if (info.size() != expectedSize || info.lastModified().toMSecsSinceEpoch() != expectedMtimeMs)
        return fail(Status::Stale, QStringLiteral("it changed since the search"));

    Loaded loaded;
    switch (loadFile(path, maxBytes, &loaded)) {
    case Skip::None: break;
    case Skip::Unreadable: return fail(Status::Unreadable, QStringLiteral("it cannot be read"));
    case Skip::Binary: return fail(Status::Skipped, QStringLiteral("it is a binary file"));
    case Skip::TooLarge: return fail(Status::Skipped, QStringLiteral("it is too large"));
    case Skip::Encoding: return fail(Status::Skipped, QStringLiteral("it is not valid UTF-8"));
    }
    if (loaded.mixedEol)
        return fail(Status::Skipped, QStringLiteral("it has mixed line endings"));

    const Rope rope{std::string_view(loaded.text)};
    const std::vector<search::Replacement> all = search::replaceAll(rope, query, replacement);
    std::vector<const search::Replacement *> picked;
    for (const search::Replacement &r : all) {
        if (chosen.count(r.start))
            picked.push_back(&r);
    }
    if (picked.size() != chosen.size())
        return fail(Status::Stale, QStringLiteral("its matches are not the ones found"));
    if (picked.empty())
        return fail(Status::Skipped, QStringLiteral("nothing chosen"));

    std::string text = loaded.text;
    for (auto it = picked.rbegin(); it != picked.rend(); ++it)
        text.replace((*it)->start, (*it)->length, (*it)->text);

    QByteArray bytes(text.data(), qsizetype(text.size()));
    if (loaded.eol == QStringLiteral("\r\n"))
        bytes.replace("\n", "\r\n");
    else if (loaded.eol == QStringLiteral("\r"))
        bytes.replace('\n', '\r');
    if (loaded.bom)
        bytes.prepend(kBom);

    const QFileDevice::Permissions permissions = QFile::permissions(path);
    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly))
        return fail(Status::WriteFailed, out.errorString());
    out.setPermissions(permissions);
    if (out.write(bytes) != bytes.size() || !out.commit())
        return fail(Status::WriteFailed, out.errorString());

    ReplaceResult done;
    done.count = picked.size();
    return done;
}

} // namespace filesearch
