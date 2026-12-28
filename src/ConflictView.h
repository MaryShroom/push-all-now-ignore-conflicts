#pragma once

#include "git/ConflictParser.h"
#include "git/GitJobRunner.h"
#include "git/GitTypes.h"
#include "TextView.h"

#include <QWidget>

#include <vector>

class QLabel;
class QPushButton;
class QStackedWidget;

// Settles one conflicted file.
//
// A file with conflict markers is shown with each conflict colored and three
// links on its "<<<<<<<" line: Accept Current (our side), Accept Incoming
// (theirs) and Accept Both. Settled conflicts turn into the lines that were
// chosen. Nothing is written until "Save and Mark Resolved", which writes the
// file and stages it. A file that has no text to merge (deleted on one side,
// binary, too big) offers to take one side whole instead.
class ConflictView : public QWidget
{
    Q_OBJECT

public:
    explicit ConflictView(QWidget *parent = nullptr);

    // Reads the file and shows it. `root` is the repository folder, `path` is
    // relative to it. Choices made so far are dropped.
    void load(GitJobRunner *runner, const QString &root, const QString &path, GitConflictKind kind);
    // Reads the file again. Drops the choices.
    void reload();

    // A rebase is waiting, not a merge. "Ours" is then the branch being rebased
    // onto and "theirs" is the commit being replayed, which only changes the words
    // used on the whole-file page. Set before load().
    void setRebasing(bool rebasing) { m_rebasing = rebasing; }

    const QString &path() const { return m_path; }

    // Text mode.
    int conflictCount() const { return int(m_doc.regions.size()); }
    int settledCount() const { return conflict::settledCount(m_choices); }
    void choose(int region, conflict::Choice choice);
    void acceptAll(conflict::Choice choice); // only the conflicts that are still open
    void undo();
    bool canUndo() const { return !m_undo.empty(); }
    // Scrolls to the next (or previous) open conflict after the current one.
    void goToNext(bool forward);
    // Writes the file and stages it. Only when no conflict is open.
    bool canSave() const;
    void save();

    // For tests and the window.
    TextView *textView() const { return m_text; }
    QString titleText() const;
    QString messageText() const;
    bool showsText() const;
    bool showsWholeFile() const;
    QByteArray resultBytes() const { return m_rendered.bytes; }
    TextView::LineStyle styleForLine(size_t line) const;
    // Buttons of the whole-file page, for tests.
    QPushButton *useCurrentButton() const { return m_useCurrent; }
    QPushButton *useIncomingButton() const { return m_useIncoming; }
    QPushButton *saveButton() const { return m_save; }

    static constexpr qint64 kMaxBytes = 16 * 1024 * 1024;

signals:
    // The file was settled and staged.
    void resolved(const QString &path);

private:
    void showWhole(const QString &why);
    void rebuild();
    void updateBar();
    void pushUndo();
    void takeSide(GitConflictSide side);
    void showError(const QString &text);

    GitJobRunner *m_runner = nullptr;
    GitJob m_job;
    QString m_root;
    QString m_path;
    GitConflictKind m_kind = GitConflictKind::None;

    conflict::Document m_doc;
    std::vector<conflict::Choice> m_choices;
    std::vector<std::vector<conflict::Choice>> m_undo;
    conflict::Rendered m_rendered;
    int m_current = -1; // the conflict the Previous and Next buttons move from
    bool m_busy = false;
    bool m_rebasing = false;

    QLabel *m_title = nullptr;
    QLabel *m_status = nullptr; // errors, and the note when no markers are left
    QStackedWidget *m_stack = nullptr;
    TextView *m_text = nullptr;
    QWidget *m_whole = nullptr;
    QLabel *m_wholeText = nullptr;
    QPushButton *m_useCurrent = nullptr;
    QPushButton *m_useIncoming = nullptr;
    QWidget *m_bar = nullptr;
    QPushButton *m_prev = nullptr;
    QPushButton *m_next = nullptr;
    QPushButton *m_allCurrent = nullptr;
    QPushButton *m_allIncoming = nullptr;
    QPushButton *m_undoButton = nullptr;
    QPushButton *m_reload = nullptr;
    QPushButton *m_save = nullptr;
};
