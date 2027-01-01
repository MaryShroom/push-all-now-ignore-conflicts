#include "SessionState.h"

#include <QFileInfo>
#include <QSettings>

namespace session {

namespace {
constexpr int kVersion = 1;
constexpr int kMaxFiles = 200; // a runaway list is not worth reopening
}

void save(QSettings &settings, const State &state)
{
    settings.remove(QStringLiteral("session"));
    if (state.isEmpty())
        return;
    settings.setValue(QStringLiteral("session/version"), kVersion);
    settings.setValue(QStringLiteral("session/folder"), state.folder);
    settings.setValue(QStringLiteral("session/files"), state.files);
    settings.setValue(QStringLiteral("session/current"), state.current);
}

State load(QSettings &settings)
{
    State state;
    if (settings.value(QStringLiteral("session/version")).toInt() != kVersion)
        return state;

    const QString folder = settings.value(QStringLiteral("session/folder")).toString();
    if (!folder.isEmpty() && QFileInfo(folder).isDir())
        state.folder = folder;

    const QStringList saved = settings.value(QStringLiteral("session/files")).toStringList();
    const int current = settings.value(QStringLiteral("session/current"), -1).toInt();
    QString currentPath;
    if (current >= 0 && current < saved.size())
        currentPath = saved.at(current);
    for (const QString &path : saved) {
        if (state.files.size() >= kMaxFiles)
            break;
        if (path.isEmpty() || state.files.contains(path) || !QFileInfo(path).isFile())
            continue;
        state.files.append(path);
    }
    state.current = currentPath.isEmpty() ? -1 : int(state.files.indexOf(currentPath));
    return state;
}

namespace {
constexpr int kMaxLanguages = 500;
const QString kLanguageKey = QStringLiteral("languages/byFile");

// "language<TAB>path"; a path with a tab in it is not kept.
QStringList languageEntries(QSettings &settings) { return settings.value(kLanguageKey).toStringList(); }
int languageEntry(const QStringList &entries, const QString &path)
{
    const QString suffix = QLatin1Char('\t') + path;
    for (int i = 0; i < entries.size(); ++i) {
        if (entries.at(i).endsWith(suffix))
            return i;
    }
    return -1;
}
} // namespace

QString languageFor(QSettings &settings, const QString &path)
{
    const QStringList entries = languageEntries(settings);
    const int at = languageEntry(entries, path);
    return at < 0 ? QString() : entries.at(at).left(entries.at(at).size() - path.size() - 1);
}

void setLanguageFor(QSettings &settings, const QString &path, const QString &language)
{
    if (path.isEmpty() || path.contains(QLatin1Char('\t')) || language.contains(QLatin1Char('\t')))
        return;
    QStringList entries = languageEntries(settings);
    if (const int at = languageEntry(entries, path); at >= 0)
        entries.removeAt(at);
    if (!language.isEmpty())
        entries.append(language + QLatin1Char('\t') + path);
    while (entries.size() > kMaxLanguages)
        entries.removeFirst();
    if (entries.isEmpty())
        settings.remove(kLanguageKey);
    else
        settings.setValue(kLanguageKey, entries);
}

void moveLanguage(QSettings &settings, const QString &from, const QString &to)
{
    const QString language = languageFor(settings, from);
    if (language.isEmpty())
        return;
    setLanguageFor(settings, from, QString());
    setLanguageFor(settings, to, language);
}

} // namespace session
