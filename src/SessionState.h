#pragma once

#include <QString>
#include <QStringList>

class QSettings;

// What PANIC reopens at the next start: the folder, the files that had a tab and
// which tab was in front. Only paths are kept (no contents), so nothing here can
// bring back text that was never saved.
namespace session {

struct State {
    QString folder;
    QStringList files; // in tab order
    int current = -1;  // index into files, or -1

    bool isEmpty() const { return folder.isEmpty() && files.isEmpty(); }
    bool operator==(const State &) const = default;
};

void save(QSettings &settings, const State &state);

// What save() wrote, minus what is gone since: a folder that is no longer a
// folder is dropped, and so are files that no longer exist (the current tab
// follows the files that are left).
State load(QSettings &settings);

} // namespace session
