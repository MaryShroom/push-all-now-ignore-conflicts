#include "ConflictView.h"

#include <QFile>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSaveFile>
#include <QStackedWidget>
#include <QVBoxLayout>

#include <algorithm>

using conflict::Choice;
using conflict::LineKind;

namespace {

// Does this side still have the file?
bool sideHasFile(GitConflictKind kind, GitConflictSide side)
{
    switch (kind) {
    case GitConflictKind::DeletedByUs:
    case GitConflictKind::AddedByThem:
        return side == GitConflictSide::Theirs;
    case GitConflictKind::DeletedByThem:
    case GitConflictKind::AddedByUs:
        return side == GitConflictSide::Ours;
    case GitConflictKind::BothDeleted:
        return false;
    default:
        return true;
    }
}

} // namespace

ConflictView::ConflictView(QWidget *parent) : QWidget(parent)
{
    m_title = new QLabel(this);
    m_title->setMargin(4);
    m_title->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_title->setTextInteractionFlags(Qt::TextSelectableByMouse);

    m_status = new QLabel(this);
    m_status->setMargin(4);
    m_status->setWordWrap(true);
    m_status->hide();

    m_text = new TextView(this);
    m_text->setFrameShape(QFrame::NoFrame);
    m_text->setLineStyler([this](size_t line) { return styleForLine(line); });
    connect(m_text, &TextView::lineActionTriggered, this, [this](size_t line, int index) {
        if (line >= m_rendered.lines.size() || m_busy)
            return;
        const int region = m_rendered.lines[line].region;
        static const Choice choices[] = {Choice::Ours, Choice::Theirs, Choice::Both};
        if (region >= 0 && index >= 0 && index < 3)
            choose(region, choices[index]);
    });

    m_whole = new QWidget(this);
    m_wholeText = new QLabel(m_whole);
    m_wholeText->setWordWrap(true);
    m_wholeText->setAlignment(Qt::AlignCenter);
    m_useCurrent = new QPushButton(m_whole);
    m_useIncoming = new QPushButton(m_whole);
    auto *wholeLayout = new QVBoxLayout(m_whole);
    wholeLayout->addStretch(1);
    wholeLayout->addWidget(m_wholeText);
    auto *wholeButtons = new QHBoxLayout;
    wholeButtons->addStretch(1);
    wholeButtons->addWidget(m_useCurrent);
    wholeButtons->addWidget(m_useIncoming);
    wholeButtons->addStretch(1);
    wholeLayout->addLayout(wholeButtons);
    wholeLayout->addStretch(2);
    connect(m_useCurrent, &QPushButton::clicked, this, [this] { takeSide(GitConflictSide::Ours); });
    connect(m_useIncoming, &QPushButton::clicked, this, [this] { takeSide(GitConflictSide::Theirs); });

    m_stack = new QStackedWidget(this);
    m_stack->addWidget(m_text);
    m_stack->addWidget(m_whole);

    m_bar = new QWidget(this);
    auto *bar = new QHBoxLayout(m_bar);
    bar->setContentsMargins(4, 2, 4, 2);
    auto button = [&](const QString &text) {
        auto *b = new QPushButton(text, m_bar);
        b->setAutoDefault(false);
        b->setFocusPolicy(Qt::NoFocus);
        bar->addWidget(b);
        return b;
    };
    m_prev = button(QStringLiteral("\u25B2 Previous"));
    m_next = button(QStringLiteral("\u25BC Next"));
    bar->addStretch(1);
    m_allCurrent = button(QStringLiteral("Accept All Current"));
    m_allIncoming = button(QStringLiteral("Accept All Incoming"));
    m_undoButton = button(QStringLiteral("Undo"));
    m_reload = button(QStringLiteral("Reload"));
    m_save = button(QStringLiteral("Save and Mark Resolved"));
    connect(m_prev, &QPushButton::clicked, this, [this] { goToNext(false); });
    connect(m_next, &QPushButton::clicked, this, [this] { goToNext(true); });
    connect(m_allCurrent, &QPushButton::clicked, this, [this] { acceptAll(Choice::Ours); });
    connect(m_allIncoming, &QPushButton::clicked, this, [this] { acceptAll(Choice::Theirs); });
    connect(m_undoButton, &QPushButton::clicked, this, [this] { undo(); });
    connect(m_reload, &QPushButton::clicked, this, [this] { reload(); });
    connect(m_save, &QPushButton::clicked, this, [this] { save(); });

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(m_title);
    layout->addWidget(m_status);
    layout->addWidget(m_stack, 1);
    layout->addWidget(m_bar);
    updateBar();
}

QString ConflictView::titleText() const { return m_title->text(); }
QString ConflictView::messageText() const { return m_status->isHidden() ? m_wholeText->text() : m_status->text(); }
bool ConflictView::showsText() const { return m_stack->currentWidget() == m_text; }
bool ConflictView::showsWholeFile() const { return m_stack->currentWidget() == m_whole; }

void ConflictView::load(GitJobRunner *runner, const QString &root, const QString &path, GitConflictKind kind)
{
    m_runner = runner;
    m_root = root;
    m_path = path;
    m_kind = kind;
    reload();
}

void ConflictView::reload()
{
    m_job.cancel();
    m_busy = false;
    m_doc = {};
    m_choices.clear();
    m_undo.clear();
    m_rendered = {};
    m_current = -1;
    m_status->hide();

    // Text can only be merged when both sides have the file.
    if (!sideHasFile(m_kind, GitConflictSide::Ours) || !sideHasFile(m_kind, GitConflictSide::Theirs)) {
        showWhole(QString());
        return;
    }
    QFile file(m_root + QLatin1Char('/') + m_path);
    if (!file.open(QIODevice::ReadOnly)) {
        showWhole(QStringLiteral("The file cannot be read: %1").arg(file.errorString()));
        return;
    }
    if (file.size() > kMaxBytes) {
        showWhole(QStringLiteral("The file is too big to merge here."));
        return;
    }
    const QByteArray bytes = file.readAll();
    if (bytes.left(8192).contains('\0')) {
        showWhole(QStringLiteral("This looks like a binary file, which cannot be merged line by line."));
        return;
    }
    m_doc = conflict::parse(bytes);
    m_choices.assign(m_doc.regions.size(), Choice::Unresolved);
    m_stack->setCurrentWidget(m_text);
    m_text->setFoldingEnabled(false);
    m_current = -1;
    rebuild();
    if (!m_doc.regions.empty())
        goToNext(true);
    else {
        m_status->setText(QStringLiteral("No conflict markers are left in this file. "
                                         "If it is right, mark it resolved."));
        m_status->show();
    }
}

void ConflictView::showWhole(const QString &why)
{
    QString what;
    const QString them = m_rebasing ? QStringLiteral("your commit being replayed")
                                    : QStringLiteral("the branch you are merging");
    const QString us = m_rebasing ? QStringLiteral("the branch you are rebasing onto") : QStringLiteral("you");
    switch (m_kind) {
    case GitConflictKind::DeletedByUs:
        what = QStringLiteral("%1 deleted this file, and %2 changed it.").arg(us, them);
        break;
    case GitConflictKind::DeletedByThem:
        what = QStringLiteral("%1 changed this file, and %2 deleted it.").arg(us, them);
        break;
    case GitConflictKind::AddedByUs:
        what = QStringLiteral("Only %1 has this file.").arg(m_rebasing ? us : QStringLiteral("your branch"));
        break;
    case GitConflictKind::AddedByThem:
        what = QStringLiteral("Only %1 has this file.").arg(them);
        break;
    case GitConflictKind::BothDeleted:
        what = QStringLiteral("Both sides deleted this file.");
        break;
    default:
        what = why;
        break;
    }
    what.replace(0, 1, what.at(0).toUpper());
    m_wholeText->setText(what + QStringLiteral("\n\nWhich should be kept?"));
    auto describe = [&](GitConflictSide side) {
        return sideHasFile(m_kind, side) ? QStringLiteral("keep this version") : QStringLiteral("delete the file");
    };
    m_useCurrent->setText(QStringLiteral("Use Current (%1)").arg(describe(GitConflictSide::Ours)));
    m_useIncoming->setText(QStringLiteral("Use Incoming (%1)").arg(describe(GitConflictSide::Theirs)));
    m_stack->setCurrentWidget(m_whole);
    m_title->setText(m_path);
    updateBar();
}

void ConflictView::rebuild()
{
    const size_t top = m_text->firstVisibleLine();
    m_rendered = conflict::render(m_doc, m_choices);
    m_text->setText(QString::fromUtf8(m_rendered.display));
    m_text->scrollToLine(top);
    m_text->viewport()->update();
    updateBar();
}

void ConflictView::updateBar()
{
    const bool text = showsText();
    m_bar->setVisible(text);
    const int total = conflictCount();
    const int settled = settledCount();
    if (text) {
        m_title->setText(total == 0 ? m_path
                                    : QStringLiteral("%1 \u2014 %2 of %3 conflicts settled").arg(m_path).arg(settled).arg(total));
    }
    const bool open = settled < total;
    m_prev->setEnabled(open && !m_busy);
    m_next->setEnabled(open && !m_busy);
    m_allCurrent->setEnabled(open && !m_busy);
    m_allIncoming->setEnabled(open && !m_busy);
    m_undoButton->setEnabled(canUndo() && !m_busy);
    m_reload->setEnabled(!m_busy);
    m_save->setEnabled(canSave());
    m_save->setText(total == 0 ? QStringLiteral("Mark Resolved") : QStringLiteral("Save and Mark Resolved"));
    m_useCurrent->setEnabled(!m_busy);
    m_useIncoming->setEnabled(!m_busy);
}

bool ConflictView::canSave() const
{
    return showsText() && !m_busy && m_runner && settledCount() == conflictCount();
}

void ConflictView::pushUndo()
{
    m_undo.push_back(m_choices);
}

void ConflictView::choose(int region, Choice choice)
{
    if (region < 0 || size_t(region) >= m_choices.size() || m_busy)
        return;
    if (m_choices[size_t(region)] == choice)
        return;
    pushUndo();
    m_choices[size_t(region)] = choice;
    m_current = region;
    rebuild();
    if (choice != Choice::Unresolved)
        goToNext(true); // on to the next one that is still open
}

void ConflictView::acceptAll(Choice choice)
{
    if (m_busy)
        return;
    bool any = false;
    for (const Choice c : m_choices)
        any = any || c == Choice::Unresolved;
    if (!any)
        return;
    pushUndo();
    for (Choice &c : m_choices)
        if (c == Choice::Unresolved)
            c = choice;
    rebuild();
}

void ConflictView::undo()
{
    if (m_undo.empty() || m_busy)
        return;
    m_choices = std::move(m_undo.back());
    m_undo.pop_back();
    rebuild();
}

void ConflictView::goToNext(bool forward)
{
    const int total = conflictCount();
    if (total == 0)
        return;
    // The first open conflict after (or before) the current one, wrapping around.
    for (int step = 1; step <= total; ++step) {
        const int index = ((m_current + (forward ? step : -step)) % total + total) % total;
        if (m_choices[size_t(index)] == Choice::Unresolved) {
            m_current = index;
            const int line = m_rendered.startLine[size_t(index)];
            if (line >= 0) {
                m_text->scrollToLine(size_t(line));
                m_text->viewport()->update();
            }
            return;
        }
    }
}

void ConflictView::showError(const QString &text)
{
    m_status->setText(text);
    m_status->show();
}

void ConflictView::save()
{
    if (!canSave())
        return;
    m_status->hide();
    if (conflictCount() > 0) {
        QSaveFile file(m_root + QLatin1Char('/') + m_path);
        if (!file.open(QIODevice::WriteOnly) || file.write(m_rendered.bytes) != m_rendered.bytes.size()
            || !file.commit()) {
            showError(QStringLiteral("Could not write the file: %1").arg(file.errorString()));
            return;
        }
    }
    m_busy = true;
    updateBar();
    const QString path = m_path;
    m_job = m_runner->submit(
        [path](GitBackend &git, std::stop_token stop) { return git.stage({path}, stop); }, this,
        [this, path](GitResult<GitOutput> result) {
            m_busy = false;
            if (!result) {
                if (result.error().kind != GitErrorKind::Cancelled)
                    showError(QStringLiteral("The file was saved but could not be staged: %1").arg(result.error().message));
                updateBar();
                return;
            }
            updateBar();
            emit resolved(path);
        });
}

void ConflictView::takeSide(GitConflictSide side)
{
    if (!m_runner || m_busy)
        return;
    m_busy = true;
    updateBar();
    const QString path = m_path;
    m_job = m_runner->submit(
        [path, side](GitBackend &git, std::stop_token stop) { return git.resolveConflict(path, side, stop); }, this,
        [this, path](GitResult<GitOutput> result) {
            m_busy = false;
            if (!result) {
                if (result.error().kind != GitErrorKind::Cancelled) {
                    m_wholeText->setText(QStringLiteral("Could not settle the file: %1").arg(result.error().message));
                }
                updateBar();
                return;
            }
            updateBar();
            emit resolved(path);
        });
}

TextView::LineStyle ConflictView::styleForLine(size_t line) const
{
    TextView::LineStyle style;
    if (line >= m_rendered.lines.size())
        return style;
    const conflict::LineInfo &info = m_rendered.lines[line];
    switch (info.kind) {
    case LineKind::Plain:
        break;
    case LineKind::StartMarker:
        style.background = QColor(46, 160, 67, 90);
        style.bold = true;
        style.actions = {QStringLiteral("Accept Current"), QStringLiteral("Accept Incoming"),
                         QStringLiteral("Accept Both")};
        break;
    case LineKind::Ours:
        style.background = QColor(46, 160, 67, 45);
        break;
    case LineKind::BaseMarker:
        style.background = QColor(140, 140, 140, 80);
        style.bold = true;
        break;
    case LineKind::Base:
        style.background = QColor(140, 140, 140, 35);
        break;
    case LineKind::MidMarker:
        style.background = QColor(140, 140, 140, 60);
        style.bold = true;
        break;
    case LineKind::Theirs:
        style.background = QColor(56, 132, 244, 45);
        break;
    case LineKind::EndMarker:
        style.background = QColor(56, 132, 244, 90);
        style.bold = true;
        break;
    case LineKind::Resolved:
        style.background = QColor(240, 200, 60, 35);
        break;
    }
    return style;
}
