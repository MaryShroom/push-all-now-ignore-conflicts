#include "CommitPanel.h"

#include <QCheckBox>
#include <QEvent>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QToolButton>
#include <QTextDocument>
#include <QVBoxLayout>

#include <algorithm>

CommitPanel::CommitPanel(QWidget *parent) : QWidget(parent)
{
    m_text = new QPlainTextEdit(this);
    m_text->setPlaceholderText(QStringLiteral("Commit message (Ctrl+Enter to commit)"));
    m_text->setTabChangesFocus(true);
    m_text->setMaximumHeight(110);
    m_text->setMinimumHeight(60);
    m_text->installEventFilter(this);
    connect(m_text, &QPlainTextEdit::textChanged, this, [this] { update(); });

    m_amend = new QCheckBox(QStringLiteral("Amend last commit"), this);
    connect(m_amend, &QCheckBox::toggled, this, [this](bool on) { onAmendToggled(on); });

    m_commit = new QPushButton(QStringLiteral("Commit"), this);
    connect(m_commit, &QPushButton::clicked, this, [this] { submit(); });

    m_info = new QLabel(this);
    m_info->setWordWrap(true);
    m_info->setTextFormat(Qt::PlainText);

    m_resultHeading = new QLabel(this);
    m_resultHide = new QToolButton(this);
    m_resultHide->setText(QStringLiteral("\u00D7"));
    m_resultHide->setAutoRaise(true);
    m_resultHide->setToolTip(QStringLiteral("Hide"));
    connect(m_resultHide, &QToolButton::clicked, this, [this] { hideResult(); });

    m_result = new QPlainTextEdit(this);
    m_result->setReadOnly(true);
    m_result->setLineWrapMode(QPlainTextEdit::NoWrap);
    m_result->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));

    auto *row = new QHBoxLayout;
    row->addWidget(m_amend);
    row->addStretch(1);
    row->addWidget(m_commit);

    auto *headingRow = new QHBoxLayout;
    headingRow->addWidget(m_resultHeading, 1);
    headingRow->addWidget(m_resultHide);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(4, 4, 4, 4);
    layout->setSpacing(4);
    layout->addLayout(headingRow);
    layout->addWidget(m_result);
    layout->addWidget(m_text);
    layout->addLayout(row);
    layout->addWidget(m_info);

    hideResult();
    update();
}

bool CommitPanel::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_text && event->type() == QEvent::KeyPress) {
        auto *key = static_cast<QKeyEvent *>(event);
        if ((key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter)
            && (key->modifiers() & Qt::ControlModifier)) {
            submit();
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void CommitPanel::setState(int stagedFiles, bool canAmend, bool amendsPublished, int conflicts, bool merging)
{
    const bool wasMerging = m_merging;
    m_merging = merging;
    canAmend = canAmend && !merging; // git refuses to amend in the middle of a merge
    m_staged = stagedFiles;
    m_canAmend = canAmend;
    m_amendsPublished = amendsPublished;
    m_conflicts = conflicts;
    if (!canAmend && m_amend->isChecked())
        m_amend->setChecked(false); // the branch has no commit to amend
    update();

    if (merging && !wasMerging && m_text->toPlainText().trimmed().isEmpty())
        emit mergeMessageRequested();
    if (!merging && wasMerging && !m_mergeLoaded.isEmpty()) {
        // The merge is over (finished or aborted). Do not leave its message behind
        // unless the user wrote something of their own.
        if (m_text->toPlainText() == m_mergeLoaded)
            m_text->clear();
        m_mergeLoaded.clear();
    }
}

void CommitPanel::setMergeMessage(const QString &text)
{
    if (!m_merging || !m_text->toPlainText().trimmed().isEmpty() || text.trimmed().isEmpty())
        return;
    m_mergeLoaded = text;
    m_text->setPlainText(text);
}

void CommitPanel::setBusy(bool busy)
{
    m_busy = busy;
    update();
}

QString CommitPanel::message() const { return m_text->toPlainText(); }

void CommitPanel::setMessage(const QString &text) { m_text->setPlainText(text); }

bool CommitPanel::amend() const { return m_amend->isChecked(); }

bool CommitPanel::canCommit() const
{
    if (m_busy || m_text->toPlainText().trimmed().isEmpty())
        return false;
    return m_staged > 0 || m_amend->isChecked() || m_merging;
}

void CommitPanel::onAmendToggled(bool on)
{
    if (on) {
        // Keep what the user typed. An empty box gets the message being amended.
        m_draft = m_text->toPlainText();
        m_loadedMessage.clear();
        if (m_draft.trimmed().isEmpty())
            emit lastMessageRequested();
    } else if (!m_loadedMessage.isEmpty() && m_text->toPlainText() == m_loadedMessage) {
        // The box still holds the old message: give back what was there before.
        m_text->setPlainText(m_draft);
        m_loadedMessage.clear();
    }
    update();
}

void CommitPanel::setAmendMessage(const QString &text)
{
    // The answer may arrive after the user changed their mind or started typing.
    if (!m_amend->isChecked() || !m_text->toPlainText().trimmed().isEmpty())
        return;
    m_loadedMessage = text;
    m_text->setPlainText(text);
}

void CommitPanel::update()
{
    const bool amend = m_amend->isChecked();
    m_commit->setText(amend ? QStringLiteral("Amend") : QStringLiteral("Commit"));
    m_commit->setEnabled(canCommit());
    m_text->setEnabled(!m_busy);
    m_amend->setEnabled(!m_busy && m_canAmend);

    QString info;
    if (m_busy)
        info = QStringLiteral("Committing...");
    else if (m_conflicts > 0)
        info = QStringLiteral("%1 file(s) still have conflicts. Resolve and stage them first.").arg(m_conflicts);
    else if (m_merging)
        info = QStringLiteral("Merge in progress. Committing finishes the merge.");
    else if (amend && m_amendsPublished)
        info = QStringLiteral("This commit is already on the remote. Amending it means a forced push.");
    else if (m_staged == 0 && !amend)
        info = QStringLiteral("Nothing is staged.");
    else if (amend && m_staged == 0)
        info = QStringLiteral("Only the message will change.");
    else
        info = QStringLiteral("%1 file(s) staged.").arg(m_staged);
    m_info->setText(info);
}

void CommitPanel::submit()
{
    if (!canCommit())
        return;
    emit commitRequested(m_text->toPlainText(), m_amend->isChecked());
}

void CommitPanel::showResult(bool success, const QString &heading, const QString &details)
{
    m_resultHeading->setText(heading);
    QPalette pal = m_resultHeading->palette();
    pal.setColor(QPalette::WindowText, success ? QColor(46, 140, 67) : QColor(200, 50, 45));
    m_resultHeading->setPalette(pal);
    QFont font = m_resultHeading->font();
    font.setBold(true);
    m_resultHeading->setFont(font);
    m_result->setPlainText(details);
    // As tall as the text needs, up to a limit: one line of hook output should not take a big box.
    const int lines = std::max(1, m_result->document()->blockCount());
    // A ceiling, not a fixed height: a fixed one raises the panel's minimum
    // size, which on a short screen makes the window grow (and be maximized
    // by the window manager) the moment a commit finishes.
    const int wanted = std::min(140, lines * m_result->fontMetrics().lineSpacing() + 14);
    m_result->setMaximumHeight(wanted);
    m_result->setMinimumHeight(std::min(wanted, m_result->fontMetrics().lineSpacing() + 14));
    m_resultHeading->setVisible(true);
    m_resultHide->setVisible(true);
    m_result->setVisible(!details.trimmed().isEmpty());
}

void CommitPanel::hideResult()
{
    m_resultHeading->setVisible(false);
    m_resultHide->setVisible(false);
    m_result->setVisible(false);
    m_result->clear();
}

QString CommitPanel::resultText() const { return m_result->toPlainText(); }

bool CommitPanel::resultVisible() const { return m_resultHeading->isVisibleTo(this); }

void CommitPanel::clearAfterCommit()
{
    const QSignalBlocker blocker(m_amend);
    m_amend->setChecked(false);
    m_draft.clear();
    m_loadedMessage.clear();
    m_mergeLoaded.clear();
    m_text->clear();
    update();
}
