#include "HistoryPanel.h"

#include "GraphView.h"

#include <QDateTime>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPointer>
#include <QSplitter>
#include <QVBoxLayout>

HistoryPanel::HistoryPanel(QWidget *parent) : QWidget(parent)
{
    m_view = new GraphView;
    m_details = new QPlainTextEdit;
    m_details->setReadOnly(true);
    m_details->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    m_details->setMaximumBlockCount(0);
    m_status = new QLabel;
    m_status->setContentsMargins(6, 2, 6, 2);
    m_status->hide();

    auto *splitter = new QSplitter(Qt::Vertical);
    splitter->setChildrenCollapsible(false);
    splitter->addWidget(m_view);
    splitter->addWidget(m_details);
    splitter->setStretchFactor(0, 3);
    splitter->setStretchFactor(1, 1);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(m_status);
    layout->addWidget(splitter, 1);

    connect(m_view, &GraphView::moreRequested, this, [this] {
        if (m_runner && !m_loading)
            loadPage(size_t(m_view->commitCount()), m_serial);
    });
    connect(m_view, &GraphView::currentChanged, this, [this](const QString &hash) { showDetails(hash); });
    connect(m_view, &GraphView::commitActivated, this, &HistoryPanel::commitOpened);
    connect(m_view, &GraphView::createBranchRequested, this, &HistoryPanel::createBranchRequested);
    connect(m_view, &GraphView::createTagRequested, this, &HistoryPanel::createTagRequested);
}

QString HistoryPanel::currentHash() const
{
    return m_view->currentHash();
}

void HistoryPanel::setRunner(GitJobRunner *runner)
{
    ++m_serial;
    m_logJob.cancel();
    m_messageJob.cancel();
    m_loading = false;
    m_runner = runner;
    m_wantSelect.clear();
    m_view->clear();
    m_status->hide();
    clearDetails(QString());
}

void HistoryPanel::reload()
{
    if (!m_runner)
        return;
    ++m_serial;
    m_logJob.cancel();
    if (!m_view->currentHash().isEmpty())
        m_wantSelect = m_view->currentHash();
    m_loading = false;
    m_firstPage = true;
    loadPage(0, m_serial);
}

void HistoryPanel::loadPage(size_t skip, quint64 serial)
{
    if (!m_runner)
        return;
    m_loading = true;
    const size_t count = kPageSize;
    m_logJob = m_runner->submit(
        [skip, count](GitBackend &git, std::stop_token stop) { return git.log(skip, count, stop); }, this,
        [this, serial, skip](GitResult<QList<GitCommit>> result) {
            if (serial != m_serial)
                return; // a newer load took over
            m_loading = false;
            if (!result) {
                if (result.error().kind == GitErrorKind::Cancelled)
                    return;
                m_status->setText(QStringLiteral("Could not read the history: %1").arg(result.error().message));
                m_status->show();
                return;
            }
            m_status->hide();
            const QList<GitCommit> &commits = result.value();
            if (m_firstPage || skip == 0) {
                m_view->clear(); // the new first page replaces the old list
                clearDetails(QString());
                m_firstPage = false;
            }
            m_view->appendCommits(commits, commits.size() >= qsizetype(kPageSize));
            if (!m_wantSelect.isEmpty()) {
                const QString want = m_wantSelect;
                if (m_view->selectHash(want))
                    m_wantSelect.clear();
                else if (!m_view->hasMore()) {
                    m_wantSelect.clear(); // not in the list at all
                    clearDetails(QString());
                }
                // Otherwise it may come with a later page: keep looking.
            }
        });
}

void HistoryPanel::clearDetails(const QString &text)
{
    m_messageJob.cancel();
    m_details->setPlainText(text);
}

void HistoryPanel::showDetails(const QString &hash)
{
    m_messageJob.cancel();
    const GitCommit *commit = m_view->commitAt(m_view->currentRow());
    if (!commit || commit->hash != hash || !m_runner) {
        m_details->clear();
        return;
    }
    QString header = QStringLiteral("commit %1\nAuthor: %2 <%3>\nDate:   %4\n")
                         .arg(commit->hash, commit->authorName, commit->authorEmail,
                              QDateTime::fromSecsSinceEpoch(commit->time).toString(Qt::TextDate));
    if (!commit->parents.isEmpty()) {
        QStringList shortParents;
        for (const QString &parent : commit->parents)
            shortParents << parent.left(10);
        header += QStringLiteral("Parents: %1\n").arg(shortParents.join(QStringLiteral(", ")));
    }
    if (!commit->refs.isEmpty()) {
        QStringList names;
        for (const GitRef &ref : commit->refs)
            names << ref.name;
        header += QStringLiteral("Refs:    %1\n").arg(names.join(QStringLiteral(", ")));
    }
    header += QStringLiteral("\n");
    m_details->setPlainText(header + commit->subject);

    const QString wanted = commit->hash;
    m_messageJob = m_runner->submit(
        [wanted](GitBackend &git, std::stop_token stop) { return git.commitMessage(wanted, stop); }, this,
        [this, wanted, header](GitResult<QString> result) {
            if (!result || m_view->currentHash() != wanted)
                return;
            m_details->setPlainText(header + result.value().trimmed());
        });
}
