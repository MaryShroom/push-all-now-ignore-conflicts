#include "DiffView.h"

#include <QLabel>
#include <QPalette>
#include <QStackedWidget>
#include <QVBoxLayout>

#include <algorithm>

int DiffDocument::added() const
{
    int total = 0;
    for (const diff::File &file : parsed.files)
        total += file.added;
    return total;
}

int DiffDocument::removed() const
{
    int total = 0;
    for (const diff::File &file : parsed.files)
        total += file.removed;
    return total;
}

std::shared_ptr<const DiffDocument> DiffDocument::build(QByteArray raw)
{
    auto doc = std::make_shared<DiffDocument>();
    if (raw.size() > kMaxBytes) {
        qsizetype cut = raw.lastIndexOf('\n', kMaxBytes);
        raw.truncate(cut < 0 ? kMaxBytes : cut + 1);
        raw += "[diff cut here: it is too big to show in full]\n";
        doc->truncated = true;
    }
    doc->text = Rope(std::string_view(raw.constData(), size_t(raw.size())));
    doc->parsed = diff::parse(std::string_view(raw.constData(), size_t(raw.size())));
    doc->raw = std::move(raw);
    return doc;
}

namespace {
int digitsIn(int number)
{
    int digits = 1;
    for (; number >= 10; number /= 10)
        ++digits;
    return digits;
}

QString sideName(GitDiffSide side)
{
    switch (side) {
    case GitDiffSide::Staged: return QStringLiteral("Staged");
    case GitDiffSide::Untracked: return QStringLiteral("Untracked");
    default: return QStringLiteral("Changes");
    }
}
} // namespace

DiffView::DiffView(QWidget *parent) : QWidget(parent)
{
    m_title = new QLabel(this);
    m_title->setMargin(4);
    m_title->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_title->setTextInteractionFlags(Qt::TextSelectableByMouse);

    m_message = new QLabel(this);
    m_message->setAlignment(Qt::AlignCenter);
    m_message->setWordWrap(true);
    m_message->setMargin(8);

    m_text = new TextView(this);
    m_text->setLineStyler([this](size_t line) { return styleForLine(line); });
    m_text->setFrameShape(QFrame::NoFrame);
    connect(m_text, &TextView::lineActionTriggered, this,
            [this](size_t line, int index) { triggerAction(line, index); });

    m_stack = new QStackedWidget(this);
    m_stack->addWidget(m_message);
    m_stack->addWidget(m_text);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(m_title);
    layout->addWidget(m_stack, 1);

    showMessage(QStringLiteral("No file selected"));
}

QString DiffView::titleText() const { return m_title->text(); }
QString DiffView::messageText() const { return m_message->text(); }
bool DiffView::showsDiff() const { return m_stack->currentWidget() == m_text; }

void DiffView::showMessage(const QString &text)
{
    m_doc.reset();
    m_hunks.clear();
    m_message->setText(text);
    m_stack->setCurrentWidget(m_message);
}

void DiffView::updateTitle()
{
    if (!m_hasTarget) {
        m_title->clear();
        return;
    }
    QString name = m_target.origPath.isEmpty()
        ? m_target.path
        : QStringLiteral("%1 \u2192 %2").arg(m_target.origPath, m_target.path);
    QString text = QStringLiteral("%1  \u00B7  %2").arg(name, sideName(m_target.side));
    if (m_doc && m_shownTarget == m_target) {
        bool binary = false;
        for (const diff::File &file : m_doc->parsed.files)
            binary = binary || file.binary;
        if (binary)
            text += QStringLiteral("  \u00B7  binary");
        else
            text += QStringLiteral("  \u00B7  +%1 \u2212%2").arg(m_doc->added()).arg(m_doc->removed());
        if (m_doc->truncated)
            text += QStringLiteral("  \u00B7  cut");
    }
    m_title->setText(text);
    m_title->setToolTip(text);
}

void DiffView::load(GitJobRunner *runner, const GitDiffTarget &target)
{
    m_runner = runner;
    m_target = target;
    m_hasTarget = true;
    updateTitle();
    request();
}

void DiffView::reload()
{
    if (m_hasTarget)
        request();
}

void DiffView::request()
{
    m_job.cancel();
    ++m_serial;

    if (m_target.side == GitDiffSide::Untracked && m_target.path.endsWith(QLatin1Char('/'))) {
        showMessage(QStringLiteral("Untracked folder. Open it in the file tree to see its files."));
        return;
    }
    if (!m_runner)
        return;

    QStringList paths = {m_target.path};
    if (!m_target.origPath.isEmpty())
        paths.prepend(m_target.origPath);
    const GitDiffSide side = m_target.side;
    using Doc = std::shared_ptr<const DiffDocument>;

    m_job = m_runner->submit(
        [paths, side](GitBackend &git, std::stop_token stop) -> GitResult<Doc> {
            GitResult<QByteArray> raw = git.diff(paths, side, stop);
            if (!raw)
                return raw.error();
            return Doc(DiffDocument::build(std::move(raw.value())));
        },
        this,
        [this, serial = m_serial](GitResult<Doc> result) {
            if (serial == m_serial)
                apply(std::move(result));
        });
}

void DiffView::apply(GitResult<std::shared_ptr<const DiffDocument>> result)
{
    if (!result) {
        if (result.error().kind == GitErrorKind::Cancelled)
            return;
        showMessage(QStringLiteral("Could not read the diff: %1").arg(result.error().message));
        updateTitle();
        return;
    }

    std::shared_ptr<const DiffDocument> doc = std::move(result.value());
    if (doc->raw.isEmpty()) {
        showMessage(QStringLiteral("No changes"));
        updateTitle();
        return;
    }
    // Nothing new: leave the selection and scroll position alone.
    if (m_doc && showsDiff() && m_shownTarget == m_target && m_doc->raw == doc->raw)
        return;

    const bool sameFile = m_doc && showsDiff() && m_shownTarget == m_target;
    const size_t scroll = sameFile ? m_text->firstVisibleLine() : 0;

    m_doc = doc;
    m_shownTarget = m_target;
    m_numberWidth = digitsIn(doc->parsed.maxNumber);
    m_hunks.clear();
    for (size_t f = 0; f < doc->parsed.files.size(); ++f) {
        for (size_t h = 0; h < doc->parsed.files[f].hunks.size(); ++h)
            m_hunks.push_back({doc->parsed.files[f].hunks[h].firstLine, f, h});
    }
    m_text->setMinimumGutterColumns(2 * m_numberWidth + 1);
    m_text->setRope(doc->text);
    m_text->scrollToLine(scroll);
    m_stack->setCurrentWidget(m_text);
    updateTitle();
}

const DiffView::HunkRef *DiffView::hunkAtLine(size_t line) const
{
    const auto it = std::lower_bound(m_hunks.begin(), m_hunks.end(), line,
                                     [](const HunkRef &ref, size_t value) { return ref.line < value; });
    return it != m_hunks.end() && it->line == line ? &*it : nullptr;
}

// The labels on each hunk. Untracked files, merge conflicts and cut diffs have none:
// their hunks cannot be applied one by one.
QStringList DiffView::actionsForHunks() const
{
    if (!m_doc || m_doc->truncated || m_shownTarget.side == GitDiffSide::Untracked)
        return {};
    if (m_shownTarget.side == GitDiffSide::Staged)
        return {QStringLiteral("Unstage hunk")};
    return {QStringLiteral("Stage hunk"), QStringLiteral("Discard hunk")};
}

void DiffView::triggerAction(size_t line, int index)
{
    const HunkRef *ref = hunkAtLine(line);
    const QStringList labels = actionsForHunks();
    if (!ref || index < 0 || index >= labels.size() || !m_doc)
        return;
    const diff::File &file = m_doc->parsed.files[ref->file];
    if (file.combined || file.binary)
        return;

    PatchAction action = PatchAction::Stage;
    if (m_shownTarget.side == GitDiffSide::Staged)
        action = PatchAction::Unstage;
    else if (index == 1)
        action = PatchAction::Discard;

    const std::string patch = diff::buildPatch(
        std::string_view(m_doc->raw.constData(), size_t(m_doc->raw.size())), file, {ref->hunk});
    if (!patch.empty())
        emit patchRequested(action, QByteArray::fromStdString(patch));
}

TextView::LineStyle DiffView::styleForLine(size_t line) const
{
    TextView::LineStyle style;
    style.gutter = QString(); // never the plain line number: it would mislead
    if (!m_doc || line >= m_doc->parsed.lines.size())
        return style;

    const diff::Line &info = m_doc->parsed.lines[line];
    const QPalette &pal = palette();
    switch (info.kind) {
    case diff::LineKind::Added:
        style.background = QColor(46, 160, 67, 60);
        break;
    case diff::LineKind::Removed:
        style.background = QColor(248, 81, 73, 60);
        break;
    case diff::LineKind::Hunk: {
        if (hunkAtLine(line) && !m_doc->parsed.files[hunkAtLine(line)->file].combined)
            style.actions = actionsForHunks();
        QColor color = pal.color(QPalette::Highlight);
        color.setAlpha(45);
        style.background = color;
        style.foreground = pal.color(QPalette::Highlight);
        break;
    }
    case diff::LineKind::Header: {
        QColor color = pal.color(QPalette::Mid);
        color.setAlpha(60);
        style.background = color;
        style.bold = true;
        break;
    }
    case diff::LineKind::Note:
        style.foreground = pal.color(QPalette::PlaceholderText);
        break;
    case diff::LineKind::Context:
        break;
    }

    if (info.oldNumber || info.newNumber) {
        const QString old = info.oldNumber ? QString::number(info.oldNumber) : QString();
        const QString current = info.newNumber ? QString::number(info.newNumber) : QString();
        style.gutter = old.rightJustified(m_numberWidth) + QLatin1Char(' ')
            + current.rightJustified(m_numberWidth);
    }
    return style;
}
