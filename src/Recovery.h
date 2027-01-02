#pragma once

#include <QList>
#include <QString>

#include <memory>

class QLockFile;

// Copies of text that has not been saved, so a crash, a power cut or closing the
// window does not lose it: edits to a file, edits to a file that was deleted
// meanwhile, and untitled buffers.
//
// One file per tab in the user's data folder (~/.local/share/panic/recovery), the
// folder readable by the user only. A file holds one JSON line (which file it
// belongs to, its line ending, and what the file looked like on disk when it was
// read) and then the text as UTF-8. Nothing is ever logged.
//
// Nothing here runs by itself: the window writes an entry a few seconds after an
// edit, and removes it when the tab is saved or closed.
namespace recovery {

struct Entry {
    QString id;   // 32 hex digits, names the file; see newId()
    QString path; // the file the text belongs to; empty for an untitled buffer
    QString name; // "Untitled-2" for an untitled buffer
    QString eol = QStringLiteral("\n");
    bool bom = false;
    qint64 mtime = 0; // the file's modification time (ms) and size when the text was read
    qint64 size = 0;
    QString text;

    bool operator==(const Entry &) const = default;
};

class Store
{
public:
    explicit Store(const QString &dir);
    ~Store();
    Store(const Store &) = delete;
    Store &operator=(const Store &) = delete;

    // $XDG_DATA_HOME/panic/recovery
    static QString defaultDir();
    static QString newId();
    static bool validId(const QString &id);

    // The most text one entry keeps (UTF-8 bytes); a bigger buffer is not kept.
    static constexpr qint64 kMaxBytes = 32 * 1024 * 1024;

    // Makes the folder (mode 0700) and takes ownership of it. False when another
    // running PANIC has it (then that one restores and writes; this one must not)
    // or the folder cannot be made.
    bool lock();

    // Writes the entry, replacing one with the same id. False when the text is
    // over kMaxBytes or the file cannot be written.
    bool write(const Entry &entry);
    // Forgets an entry; an unknown or malformed id is ignored.
    void remove(const QString &id);
    // Every entry that can be read, oldest first. Damaged files are skipped (and
    // left alone).
    QList<Entry> readAll() const;

    QString dir() const { return m_dir; }

private:
    QString fileFor(const QString &id) const;

    QString m_dir;
    std::unique_ptr<QLockFile> m_lock;
};

} // namespace recovery
