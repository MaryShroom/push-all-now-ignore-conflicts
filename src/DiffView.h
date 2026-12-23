#pragma once

#include "TextView.h"
#include "git/DiffParser.h"
#include "git/GitJobRunner.h"
#include "git/GitTypes.h"

#include <QByteArray>
#include <QWidget>

#include <memory>

class QLabel;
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
    bool showsDiff() const;
    TextView::LineStyle styleForLine(size_t line) const;

private:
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

    QLabel *m_title = nullptr;
    QLabel *m_message = nullptr;
    QStackedWidget *m_stack = nullptr;
    TextView *m_text = nullptr;
};
