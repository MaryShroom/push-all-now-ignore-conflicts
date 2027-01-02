#pragma once

#include <QString>
#include <QStringList>

class QSettings;

// What PANIC reopens at the next start: the folder, the files that had a tab and
// which tab was in front. Only paths are kept (no contents); text that was never
// saved is kept by the recovery store (Recovery.h), not here.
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

// The language a file was given by hand (the status bar's language menu), kept
// per path: a language name, "none" for plain text. No entry: by the file name.
// The newest 500 are kept. Paths only, no contents.
QString languageFor(QSettings &settings, const QString &path);
void setLanguageFor(QSettings &settings, const QString &path, const QString &language); // empty forgets
void moveLanguage(QSettings &settings, const QString &from, const QString &to);       // a renamed file

} // namespace session
