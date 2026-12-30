#include "FindInFilesPanel.h"

#include <QApplication>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMetaObject>
#include <QPainter>
#include <QPushButton>
#include <QSettings>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <mutex>

namespace {

enum Role {
    PathRole = Qt::UserRole + 1,
    LineRole,
    ColumnRole,
    OffsetRole,
    MatchStartRole, // in the displayed text
    MatchLengthRole,
    SizeRole,
    MtimeRole,
    UnsavedRole,
};

constexpr int kExpandBelowMatches = 400;

QToolButton *toggle(const QString &text, const QString &tip, const QString &name, QWidget *parent)
{
    auto *b = new QToolButton(parent);
    b->setText(text);
    b->setToolTip(tip);
    b->setObjectName(name);
    b->setCheckable(true);
    b->setAutoRaise(true);
    return b;
}

// Draws a result with its match highlighted.
class ResultDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        const int start = index.data(MatchStartRole).toInt();
        const int length = index.data(MatchLengthRole).toInt();
        if (length <= 0 || !index.parent().isValid()) {
            QStyledItemDelegate::paint(painter, option, index);
            return;
        }
        QStyleOptionViewItem opt = option;
        initStyleOption(&opt, index);
        const QString text = opt.text;
        opt.text.clear();
        const QWidget *widget = opt.widget;
        QStyle *style = widget ? widget->style() : QApplication::style();
        style->drawControl(QStyle::CE_ItemViewItem, &opt, painter, widget);

        QRect rect = style->subElementRect(QStyle::SE_ItemViewItemText, &opt, widget);
        const QFontMetrics fm(opt.font);
        const int s = qBound(0, start, int(text.size()));
        const int l = qBound(0, length, int(text.size()) - s);
        const QString before = text.left(s);
        const QString match = text.mid(s, l);
        const QString after = text.mid(s + l);
        painter->save();
        painter->setClipRect(rect);
        painter->setFont(opt.font);
        const bool selected = opt.state & QStyle::State_Selected;
        const QColor normal = opt.palette.color(selected ? QPalette::HighlightedText : QPalette::Text);
        const int y = rect.y() + (rect.height() - fm.height()) / 2 + fm.ascent();
        int x = rect.x() + 2;
        painter->setPen(normal);
        painter->drawText(x, y, before);
        x += fm.horizontalAdvance(before);
        const int w = fm.horizontalAdvance(match);
        painter->fillRect(QRect(x, rect.y() + (rect.height() - fm.height()) / 2, w, fm.height()),
                          QColor(255, 200, 0, selected ? 150 : 110));
        painter->setPen(normal);
        painter->drawText(x, y, match);
        x += w;
        painter->drawText(x, y, after);
        painter->restore();
    }
};

} // namespace

struct FindInFilesPanel::Shared {
    std::mutex mutex;
    std::vector<filesearch::FileResult> pending;
    bool posted = false;
    bool done = false;
    filesearch::Summary summary;
};

struct FindInFilesPanel::ReplaceJob {
    struct File {
        QString path;
        qint64 size = 0;
        qint64 mtimeMs = 0;
        std::set<size_t> chosen;
    };
    std::vector<File> files;
    search::Query query;
    QString replacement;
    // Filled by the worker.
    std::mutex mutex;
    bool finished = false;
    size_t replaced = 0;
    QStringList written;
    QStringList problems; // "name: why"
};

FindInFilesPanel::FindInFilesPanel(QWidget *parent) : QWidget(parent)
{
    setObjectName("findInFilesPanel");
    m_confirm = [this](const QString &text) {
        return QMessageBox::question(this, "Replace in Files", text, QMessageBox::Yes | QMessageBox::Cancel,
                                     QMessageBox::Cancel) == QMessageBox::Yes;
    };

    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(6, 3, 6, 3);
    outer->setSpacing(2);

    auto *findRow = new QHBoxLayout;
    findRow->setSpacing(3);
    m_pattern = new QLineEdit(this);
    m_pattern->setObjectName("ffPattern");
    m_pattern->setPlaceholderText("Find in files");
    m_pattern->setClearButtonEnabled(true);
    m_case = toggle("Aa", "Match case", "ffCase", this);
    m_word = toggle("W", "Whole words only", "ffWord", this);
    m_regex = toggle(".*", "Regular expression", "ffRegex", this);
    findRow->addWidget(m_pattern, 1);
    findRow->addWidget(m_case);
    findRow->addWidget(m_word);
    findRow->addWidget(m_regex);
    outer->addLayout(findRow);

    auto *replaceRow = new QHBoxLayout;
    replaceRow->setSpacing(3);
    m_replacement = new QLineEdit(this);
    m_replacement->setObjectName("ffReplacement");
    m_replacement->setPlaceholderText("Replace with (\\1 or $1 for groups with a regular expression)");
    m_replaceAllButton = new QPushButton("Replace All", this);
    m_replaceAllButton->setObjectName("ffReplaceAll");
    m_replaceAllButton->setToolTip("Replace the checked matches in all files");
    m_replaceAllButton->setEnabled(false);
    replaceRow->addWidget(m_replacement, 1);
    replaceRow->addWidget(m_replaceAllButton);
    outer->addLayout(replaceRow);

    auto *globRow = new QHBoxLayout;
    globRow->setSpacing(3);
    m_include = new QLineEdit(this);
    m_include->setObjectName("ffInclude");
    m_include->setPlaceholderText("Files to include: *.cpp, src/");
    m_include->setClearButtonEnabled(true);
    m_exclude = new QLineEdit(this);
    m_exclude->setObjectName("ffExclude");
    m_exclude->setPlaceholderText("Files to exclude: build/, *.min.js");
    m_exclude->setClearButtonEnabled(true);
    globRow->addWidget(m_include, 1);
    globRow->addWidget(m_exclude, 1);
    outer->addLayout(globRow);

    m_status = new QLabel(this);
    m_status->setObjectName("ffStatus");
    m_status->setWordWrap(true);
    outer->addWidget(m_status);

    m_tree = new QTreeWidget(this);
    m_tree->setObjectName("ffResults");
    m_tree->setHeaderHidden(true);
    m_tree->setUniformRowHeights(true);
    m_tree->setRootIsDecorated(true);
    m_tree->setItemDelegate(new ResultDelegate(m_tree));
    m_tree->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_tree->setSelectionMode(QAbstractItemView::ExtendedSelection);
    outer->addWidget(m_tree, 1);

    QSettings s(QStringLiteral("PANIC"), QStringLiteral("panic"));
    m_case->setChecked(s.value("findInFiles/matchCase", false).toBool());
    m_word->setChecked(s.value("findInFiles/wholeWord", false).toBool());
    m_regex->setChecked(s.value("findInFiles/regex", false).toBool());
    m_include->setText(s.value("findInFiles/include").toString());
    m_exclude->setText(s.value("findInFiles/exclude").toString());

    m_debounce = new QTimer(this);
    m_debounce->setSingleShot(true);
    m_debounce->setInterval(300);
    connect(m_debounce, &QTimer::timeout, this, &FindInFilesPanel::searchNow);

    connect(m_pattern, &QLineEdit::textChanged, this, [this] { scheduleSearch(); });
    connect(m_pattern, &QLineEdit::returnPressed, this, &FindInFilesPanel::searchNow);
    connect(m_include, &QLineEdit::returnPressed, this, &FindInFilesPanel::searchNow);
    connect(m_exclude, &QLineEdit::returnPressed, this, &FindInFilesPanel::searchNow);
    connect(m_include, &QLineEdit::textChanged, this, [this] { scheduleSearch(); });
    connect(m_exclude, &QLineEdit::textChanged, this, [this] { scheduleSearch(); });
    for (QToolButton *b : {m_case, m_word, m_regex}) {
        connect(b, &QToolButton::toggled, this, [this] {
            saveSettings();
            searchNow();
        });
    }
    connect(m_replacement, &QLineEdit::returnPressed, this, &FindInFilesPanel::replaceAll);
    connect(m_replaceAllButton, &QPushButton::clicked, this, &FindInFilesPanel::replaceAll);
    connect(m_tree, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *item, int) { activated(item); });
    connect(m_tree, &QTreeWidget::itemChanged, this, [this] { updateReplaceButton(); });
}

FindInFilesPanel::~FindInFilesPanel()
{
    m_worker.request_stop();
    m_replaceWorker.request_stop();
    // the jthreads join here, before the members they report to go away
    if (m_worker.joinable())
        m_worker.join();
    if (m_replaceWorker.joinable())
        m_replaceWorker.join();
}

QString FindInFilesPanel::pattern() const { return m_pattern->text(); }

Editor::FindOptions FindInFilesPanel::options() const
{
    return Editor::FindOptions{m_case->isChecked(), m_word->isChecked(), m_regex->isChecked()};
}

void FindInFilesPanel::saveSettings() const
{
    QSettings s(QStringLiteral("PANIC"), QStringLiteral("panic"));
    s.setValue("findInFiles/matchCase", m_case->isChecked());
    s.setValue("findInFiles/wholeWord", m_word->isChecked());
    s.setValue("findInFiles/regex", m_regex->isChecked());
    s.setValue("findInFiles/include", m_include->text());
    s.setValue("findInFiles/exclude", m_exclude->text());
}

void FindInFilesPanel::setFieldError(bool error)
{
    QPalette p;
    if (error)
        p.setColor(QPalette::Base, QColor(255, 80, 80, 90));
    m_pattern->setPalette(p);
}

void FindInFilesPanel::setRoot(const QString &path)
{
    if (path == m_root)
        return;
    cancel();
    m_root = path;
    m_notice.clear();
    clearResults();
    updateStatus();
    if (!m_pattern->text().isEmpty() && isVisible())
        scheduleSearch();
}

void FindInFilesPanel::openSearch(const QString &seed)
{
    if (!seed.isEmpty() && !seed.contains(QLatin1Char('\n')) && seed.size() <= 200)
        m_pattern->setText(seed);
    m_pattern->setFocus();
    m_pattern->selectAll();
    if (!m_pattern->text().isEmpty() && !m_searching && m_matches == 0)
        searchNow();
}

void FindInFilesPanel::scheduleSearch()
{
    m_debounce->start();
}

void FindInFilesPanel::clearResults()
{
    m_tree->clear();
    m_matches = 0;
    m_files = 0;
    m_hitLimit = false;
    m_summary = {};
    updateReplaceButton();
}

void FindInFilesPanel::cancel()
{
    m_debounce->stop();
    m_worker.request_stop();
    if (m_worker.joinable())
        m_worker.join();
    m_shared.reset(); // a result that is still on its way is ignored
    if (m_searching) {
        m_searching = false;
        emit busyChanged(isBusy());
    }
}

void FindInFilesPanel::searchNow()
{
    m_debounce->stop();
    startSearch();
}

void FindInFilesPanel::startSearch()
{
    if (m_replacing)
        return;
    cancel();
    clearResults();
    m_error.clear();
    setFieldError(false);
    saveSettings();

    const QString text = m_pattern->text();
    if (text.isEmpty() || m_root.isEmpty()) {
        m_notice.clear();
        updateStatus();
        return;
    }
    const Editor::FindOptions o = options();
    search::Query query(text, search::Options{o.matchCase, o.wholeWord, o.regex});
    if (!query.isValid()) {
        m_error = query.error();
        setFieldError(true);
        updateStatus();
        return;
    }
    m_query = query;
    m_queryPattern = text;
    m_queryOptions = o;

    filesearch::Params params;
    params.root = m_root;
    params.query = query;
    params.include = filesearch::GlobSet::parse(m_include->text());
    params.exclude = filesearch::GlobSet::parse(m_exclude->text());
    if (m_unsaved)
        params.unsaved = m_unsaved();

    auto shared = std::make_shared<Shared>();
    m_shared = shared;
    m_searching = true;
    emit busyChanged(true);
    updateStatus();

    m_worker = std::jthread([this, params = std::move(params), shared](std::stop_token stop) {
        // Hands what the search found to the window thread, once per batch.
        auto post = [this, shared] {
            QMetaObject::invokeMethod(this, [this, shared] { drain(shared); }, Qt::QueuedConnection);
        };
        const filesearch::Summary summary = filesearch::run(params, stop, [&](filesearch::FileResult &&r) {
            std::lock_guard lock(shared->mutex);
            shared->pending.push_back(std::move(r));
            if (!shared->posted) {
                shared->posted = true;
                post();
            }
        });
        std::lock_guard lock(shared->mutex);
        shared->summary = summary;
        shared->done = true;
        if (!shared->posted) {
            shared->posted = true;
            post();
        }
    });
}

void FindInFilesPanel::drain(const std::shared_ptr<Shared> &shared)
{
    if (shared != m_shared)
        return; // an older search
    std::vector<filesearch::FileResult> batch;
    bool done = false;
    filesearch::Summary summary;
    {
        std::lock_guard lock(shared->mutex);
        batch.swap(shared->pending);
        shared->posted = false;
        done = shared->done;
        summary = shared->summary;
    }
    if (!batch.empty()) {
        m_tree->setUpdatesEnabled(false);
        const QSignalBlocker block(m_tree);
        for (filesearch::FileResult &r : batch)
            addResult(std::move(r));
        m_tree->setUpdatesEnabled(true);
        updateReplaceButton();
    }
    if (done)
        finishSearch(summary);
    else
        updateStatus();
}

void FindInFilesPanel::addResult(filesearch::FileResult &&result)
{
    auto *file = new QTreeWidgetItem;
    file->setText(0, QString("%1  (%2%3)").arg(result.relativePath).arg(result.hits.size()).arg(result.truncated ? "+" : ""));
    file->setToolTip(0, result.path + (result.unsaved ? "\nSearched as in the editor (unsaved changes)" : QString()));
    file->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable | Qt::ItemIsAutoTristate);
    file->setData(0, PathRole, result.path);
    file->setData(0, SizeRole, result.size);
    file->setData(0, MtimeRole, result.mtimeMs);
    file->setData(0, UnsavedRole, result.unsaved);
    QFont bold = file->font(0);
    bold.setBold(true);
    file->setFont(0, bold);
    if (result.unsaved) {
        file->setText(0, file->text(0) + QStringLiteral("  - unsaved changes"));
        file->setCheckState(0, Qt::Unchecked); // not written to disk
    } else {
        file->setCheckState(0, Qt::Checked);
    }
    m_tree->addTopLevelItem(file);

    for (const filesearch::LineHit &hit : result.hits) {
        auto *child = new QTreeWidgetItem(file);
        const QString prefix = QString("%1:  ").arg(hit.line + 1);
        child->setText(0, prefix + hit.text);
        child->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
        child->setCheckState(0, result.unsaved ? Qt::Unchecked : Qt::Checked);
        child->setData(0, PathRole, result.path);
        child->setData(0, LineRole, hit.line);
        child->setData(0, ColumnRole, hit.column);
        child->setData(0, OffsetRole, qulonglong(hit.offset));
        child->setData(0, MatchStartRole, int(prefix.size()) + hit.textColumn);
        child->setData(0, MatchLengthRole, hit.textLength);
        child->setToolTip(0, QString("Line %1, column %2").arg(hit.line + 1).arg(hit.column + 1));
    }
    ++m_files;
    m_matches += int(result.hits.size());
    if (m_matches <= kExpandBelowMatches)
        file->setExpanded(true);
}

void FindInFilesPanel::finishSearch(const filesearch::Summary &summary)
{
    m_summary = summary;
    m_searching = false;
    m_hitLimit = summary.limited;
    emit busyChanged(isBusy());
    updateStatus();
    updateReplaceButton();
    if (m_files > 0 && m_tree->topLevelItemCount() > 0 && !m_tree->currentItem())
        m_tree->setCurrentItem(m_tree->topLevelItem(0));
}

void FindInFilesPanel::updateStatus()
{
    QString text;
    if (!m_error.isEmpty()) {
        text = "Invalid pattern: " + m_error;
    } else if (m_pattern->text().isEmpty() || m_root.isEmpty()) {
        text = m_root.isEmpty() ? "Open a folder to search in it" : QString();
    } else if (m_searching) {
        text = m_files == 0 ? QString("Searching...") : QString("Searching... %1 matches in %2 files").arg(m_matches).arg(m_files);
    } else if (m_matches == 0) {
        text = "No results";
    } else {
        text = QString("%1 match%2 in %3 file%4")
                   .arg(m_matches).arg(m_matches == 1 ? "" : "es").arg(m_files).arg(m_files == 1 ? "" : "s");
        if (m_hitLimit)
            text += " (stopped at the limit; narrow the search)";
    }
    if (!m_searching && !m_pattern->text().isEmpty() && m_error.isEmpty()) {
        QStringList skipped;
        if (m_summary.skippedBinary)
            skipped << QString("%1 binary").arg(m_summary.skippedBinary);
        if (m_summary.skippedLarge)
            skipped << QString("%1 too large").arg(m_summary.skippedLarge);
        if (m_summary.skippedEncoding)
            skipped << QString("%1 not UTF-8").arg(m_summary.skippedEncoding);
        if (!skipped.isEmpty())
            text += QString(". Skipped: %1").arg(skipped.join(", "));
    }
    if (m_replacing)
        text = "Replacing...";
    else if (!m_notice.isEmpty())
        text = m_notice + (text.isEmpty() ? QString() : "\n" + text);
    m_status->setText(text);
}

void FindInFilesPanel::updateReplaceButton()
{
    bool any = false;
    for (int i = 0; i < m_tree->topLevelItemCount() && !any; ++i) {
        const QTreeWidgetItem *file = m_tree->topLevelItem(i);
        for (int j = 0; j < file->childCount(); ++j) {
            if (file->child(j)->checkState(0) == Qt::Checked) {
                any = true;
                break;
            }
        }
    }
    m_replaceAllButton->setEnabled(any && !m_searching && !m_replacing);
}

void FindInFilesPanel::activated(QTreeWidgetItem *item)
{
    if (!item)
        return;
    QTreeWidgetItem *match = item;
    if (!item->parent()) {
        if (item->childCount() == 0)
            return;
        match = item->child(0);
    }
    emit openRequested(match->data(0, PathRole).toString(), match->data(0, LineRole).toInt(),
                       match->data(0, ColumnRole).toInt(), m_queryPattern, m_queryOptions);
}

void FindInFilesPanel::replaceAll()
{
    if (m_replacing || m_searching || !m_replaceAllButton->isEnabled())
        return;

    const QHash<QString, QString> unsaved = m_unsaved ? m_unsaved() : QHash<QString, QString>();
    auto job = std::make_shared<ReplaceJob>();
    job->query = m_query;
    job->replacement = m_replacement->text();
    size_t matches = 0;
    int skippedUnsaved = 0;
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
        const QTreeWidgetItem *fileItem = m_tree->topLevelItem(i);
        ReplaceJob::File file;
        file.path = fileItem->data(0, PathRole).toString();
        file.size = fileItem->data(0, SizeRole).toLongLong();
        file.mtimeMs = fileItem->data(0, MtimeRole).toLongLong();
        for (int j = 0; j < fileItem->childCount(); ++j) {
            const QTreeWidgetItem *c = fileItem->child(j);
            if (c->checkState(0) == Qt::Checked)
                file.chosen.insert(size_t(c->data(0, OffsetRole).toULongLong()));
        }
        if (file.chosen.empty())
            continue;
        if (fileItem->data(0, UnsavedRole).toBool() || unsaved.contains(file.path)) {
            ++skippedUnsaved; // the editor has the newer text; saving it first is the user's call
            continue;
        }
        matches += file.chosen.size();
        job->files.push_back(std::move(file));
    }
    if (job->files.empty()) {
        m_notice = skippedUnsaved ? QString("Nothing replaced: %1 file(s) have unsaved changes. Save them first.").arg(skippedUnsaved)
                                  : QString("Nothing is checked");
        updateStatus();
        return;
    }
    QString question = QString("Replace %1 match%2 in %3 file%4 on disk?\n\nThis writes the files. Undo is only possible with git.")
                           .arg(matches).arg(matches == 1 ? "" : "es").arg(job->files.size()).arg(job->files.size() == 1 ? "" : "s");
    if (skippedUnsaved)
        question += QString("\n\n%1 file(s) with unsaved changes are left out.").arg(skippedUnsaved);
    if (!m_confirm(question))
        return;

    m_replacing = true;
    m_replaceAllButton->setEnabled(false);
    m_replaceJob = job;
    emit busyChanged(true);
    updateStatus();
    m_notice = skippedUnsaved ? QString("%1 file(s) with unsaved changes were left out.").arg(skippedUnsaved) : QString();

    m_replaceWorker = std::jthread([this, job](std::stop_token stop) {
        size_t replaced = 0;
        QStringList written;
        QStringList problems;
        for (const ReplaceJob::File &file : job->files) {
            if (stop.stop_requested())
                break;
            const filesearch::ReplaceResult r = filesearch::replaceInFile(file.path, job->query, job->replacement,
                                                                         file.chosen, file.size, file.mtimeMs);
            if (r.status == filesearch::ReplaceResult::Status::Replaced) {
                replaced += r.count;
                written << file.path;
            } else {
                problems << QString("%1: %2").arg(QFileInfo(file.path).fileName(), r.message);
            }
        }
        {
            std::lock_guard lock(job->mutex);
            job->replaced = replaced;
            job->written = written;
            job->problems = problems;
            job->finished = true;
        }
        QMetaObject::invokeMethod(this, [this, job] { replaceDone(job); }, Qt::QueuedConnection);
    });
}

void FindInFilesPanel::replaceDone(const std::shared_ptr<ReplaceJob> &job)
{
    if (job != m_replaceJob)
        return;
    QStringList written;
    QStringList problems;
    size_t replaced;
    {
        std::lock_guard lock(job->mutex);
        replaced = job->replaced;
        written = job->written;
        problems = job->problems;
    }
    m_replacing = false;
    m_replaceJob.reset();
    QString notice = QString("Replaced %1 match%2 in %3 file%4.")
                         .arg(replaced).arg(replaced == 1 ? "" : "es").arg(written.size()).arg(written.size() == 1 ? "" : "s");
    if (!problems.isEmpty())
        notice += QString(" Not done: %1").arg(problems.join("; "));
    if (!m_notice.isEmpty())
        notice += " " + m_notice;
    emit filesReplaced(written);
    emit message(notice);
    emit busyChanged(false);
    startSearch(); // what is left
    m_notice = notice;
    updateStatus();
}
