#pragma once

#include "TextView.h"
#include "git/DiffParser.h"
#include "git/GitJobRunner.h"
#include "git/GitTypes.h"

#include <QByteArray>
#include <QWidget>

#include <memory>
#include <vector>

class QLabel;
class QPushButton;
class QStackedWidget;

// A diff, read from git and parsed, ready to show. Built on the git worker
// thread, then only read.
struct DiffDocument {
    QByteArray raw; // what git printed, cut at kMaxBytes
    Rope text;
    diff::Parsed parsed;
    bool truncated = false;

    int added() const;
    int removed() const;

    // Diffs bigger than this are cut at a line break. Showing a diff costs
    // memory in proportion to its size, and nobody reads past this.
    static constexpr qsizetype kMaxBytes = 32 * 1024 * 1024;
    static std::shared_ptr<const DiffDocument> build(QByteArray raw);
};

// Shows one file's diff: colored lines and a gutter with the old and new line
// numbers. It asks git for the diff itself, through a GitJobRunner, and
// replaces it when the file changes.
class DiffView : public QWidget
{
    Q_OBJECT

public:
    // What a hunk's buttons can do. The patch holds just that hunk.
    enum class PatchAction {
        Stage,   // add the hunk to the index
        Unstage, // take the hunk out of the index
        Discard, // throw the hunk away from the working tree
    };

    explicit DiffView(QWidget *parent = nullptr);

    // Shows this target. A newer request cancels the one still running. The
    // runner must outlive this view's requests.
    void load(GitJobRunner *runner, const GitDiffTarget &target);
    // Asks git again for the current target and updates the view if it
    // changed. The scroll position stays.
    void reload();

    bool hasTarget() const { return m_hasTarget; }
    const GitDiffTarget &target() const { return m_target; }

    // For tests and for the title.
    TextView *textView() const { return m_text; }
    QString titleText() const;
    QString messageText() const;
    // The diff lines (numbers in the parsed text) in the selection that are
    // changes, and which file they belong to. Empty when none.
    std::vector<size_t> selectedChangedLines() const;
    bool showsDiff() const;
    TextView::LineStyle styleForLine(size_t line) const;

signals:
    // The user clicked a hunk's button. `patch` applies with `git apply`.
    // `what` says how much it covers, for messages: "hunk", "1 line", "3 lines".
    void patchRequested(DiffView::PatchAction action, const QByteArray &patch, const QString &what);

private:
    struct HunkRef {
        size_t line; // the "@@" line
        size_t file;
        size_t hunk;
    };

    const HunkRef *hunkAtLine(size_t line) const;
    QStringList actionsForHunks() const;
    void triggerAction(size_t line, int index);
    void triggerLineAction(PatchAction action);
    void updateLineButtons();
    void request();
    void apply(GitResult<std::shared_ptr<const DiffDocument>> result);
    void showMessage(const QString &text);
    void updateTitle();

    GitJobRunner *m_runner = nullptr;
    GitJob m_job;
    quint64 m_serial = 0;
    GitDiffTarget m_target;
    bool m_hasTarget = false;
    GitDiffTarget m_shownTarget; // what m_doc is a diff of
    std::shared_ptr<const DiffDocument> m_doc;
    int m_numberWidth = 1;
    std::vector<HunkRef> m_hunks; // sorted by line

    QLabel *m_title = nullptr;
    QLabel *m_message = nullptr;
    QWidget *m_lineBar = nullptr;
    QPushButton *m_stageLines = nullptr;   // "Stage lines" / "Unstage lines"
    QPushButton *m_discardLines = nullptr;
    QStackedWidget *m_stack = nullptr;
    TextView *m_text = nullptr;
};
