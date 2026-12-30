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

} // namespace session
