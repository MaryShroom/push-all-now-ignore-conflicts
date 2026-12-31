#include "DiffView.h"

#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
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
    case GitDiffSide::Commit: return QStringLiteral("Commit");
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

    m_lineBar = new QWidget(this);
    auto *bar = new QHBoxLayout(m_lineBar);
    bar->setContentsMargins(4, 0, 4, 2);
    m_stageLines = new QPushButton(this);
    m_discardLines = new QPushButton(QStringLiteral("Discard lines"), this);
    m_stageLines->setAutoDefault(false);
    m_discardLines->setAutoDefault(false);
    m_stageLines->setFocusPolicy(Qt::NoFocus); // clicking must not take the selection's focus
    m_discardLines->setFocusPolicy(Qt::NoFocus);
    bar->addWidget(m_stageLines);
    bar->addWidget(m_discardLines);
    bar->addStretch(1);
    m_lineBar->hide();
    connect(m_stageLines, &QPushButton::clicked, this, [this] {
        if (isPatchFile())
            triggerLineAction(PatchAction::Apply);
        else
            triggerLineAction(m_shownTarget.side == GitDiffSide::Staged ? PatchAction::Unstage : PatchAction::Stage);
    });
    connect(m_discardLines, &QPushButton::clicked, this, [this] {
        triggerLineAction(isPatchFile() ? PatchAction::Stage : PatchAction::Discard);
    });
    connect(m_text, &TextView::selectionChanged, this, [this] { updateLineButtons(); });

    m_patchBar = new QWidget(this);
    auto *patchLayout = new QHBoxLayout(m_patchBar);
    patchLayout->setContentsMargins(4, 0, 4, 2);
    auto makeTaskButton = [this, patchLayout](const char *name, const QString &text, const QString &tip) {
        auto *button = new QPushButton(text, m_patchBar);
        button->setObjectName(name);
        button->setToolTip(tip);
        button->setAutoDefault(false);
        button->setFocusPolicy(Qt::NoFocus);
        patchLayout->addWidget(button);
        return button;
    };
    m_patchCheck = makeTaskButton("patchCheck", QStringLiteral("Check"), QStringLiteral("See whether the patch applies, without changing anything"));
    m_patchApply = makeTaskButton("patchApply", QStringLiteral("Apply"), QStringLiteral("Change the files in the working tree"));
    m_patchApplyStage = makeTaskButton("patchApplyStage", QStringLiteral("Apply and Stage"), QStringLiteral("Change the files and stage the change"));
    m_patchRevert = makeTaskButton("patchRevert", QStringLiteral("Revert"), QStringLiteral("Take the patch's change out of the files again"));
    patchLayout->addStretch(1);
    m_patchEdit = makeTaskButton("patchEdit", QStringLiteral("Edit as Text"), QStringLiteral("Open the patch file in the text editor"));
    m_patchBar->hide();
    connect(m_patchCheck, &QPushButton::clicked, this, [this] { triggerTask(PatchTask::Check); });
    connect(m_patchApply, &QPushButton::clicked, this, [this] { triggerTask(PatchTask::Apply); });
    connect(m_patchApplyStage, &QPushButton::clicked, this, [this] { triggerTask(PatchTask::ApplyAndStage); });
    connect(m_patchRevert, &QPushButton::clicked, this, [this] { triggerTask(PatchTask::Revert); });
    connect(m_patchEdit, &QPushButton::clicked, this, [this] { emit editAsTextRequested(m_patchPath); });

    m_stack = new QStackedWidget(this);
    m_stack->addWidget(m_message);
    m_stack->addWidget(m_text);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(m_title);
    layout->addWidget(m_patchBar);
    layout->addWidget(m_lineBar);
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
    updateLineButtons();
    updatePatchBar();
}

void DiffView::updateTitle()
{
    if (!m_hasTarget) {
        m_title->clear();
        return;
    }
    if (isPatchFile()) {
        QString text = QStringLiteral("%1  \u00B7  Patch").arg(m_patchPath);
        if (m_doc && m_shownTarget == m_target) {
            const size_t files = m_doc->parsed.files.size();
            text += QStringLiteral("  \u00B7  %1 %2  \u00B7  +%3 \u2212%4")
                        .arg(files)
                        .arg(files == 1 ? QStringLiteral("file") : QStringLiteral("files"))
                        .arg(m_doc->added())
                        .arg(m_doc->removed());
            if (m_doc->truncated)
                text += QStringLiteral("  \u00B7  cut");
        }
        m_title->setText(text);
        m_title->setToolTip(text);
        return;
    }
    QString name = m_target.origPath.isEmpty()
        ? m_target.path
        : QStringLiteral("%1 \u2192 %2").arg(m_target.origPath, m_target.path);
    if (m_target.side == GitDiffSide::Commit) {
        const QString commit = m_target.revision.left(10);
        name = m_target.path.isEmpty() ? commit : QStringLiteral("%1 %2").arg(commit, name);
    }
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

void DiffView::showPatchFile(const QString &path)
{
    m_runner = nullptr;
    m_patchPath = path;
    m_target = GitDiffTarget{path, {}, GitDiffSide::Unstaged, {}};
    m_hasTarget = true;
    updateTitle();
    request();
}

void DiffView::setPatchApplyEnabled(bool enabled)
{
    if (m_patchApplyEnabled == enabled)
        return;
    m_patchApplyEnabled = enabled;
    updateLineButtons();
    updatePatchBar();
    if (m_doc && m_text) // the hunk buttons come and go
        m_text->viewport()->update();
}

// Reads the file here, not on the git thread: a patch file is read when it is opened
// and when its tab is shown again, and it is cut at kMaxBytes like any diff.
void DiffView::readPatchFile()
{
    QFile file(m_patchPath);
    if (!file.open(QIODevice::ReadOnly)) {
        showMessage(QStringLiteral("Cannot read %1: %2").arg(QFileInfo(m_patchPath).fileName(), file.errorString()));
        updateTitle();
        return;
    }
    QByteArray raw = file.read(DiffDocument::kMaxBytes + 1);
    apply(GitResult<std::shared_ptr<const DiffDocument>>(DiffDocument::build(std::move(raw))));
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

    if (isPatchFile()) {
        readPatchFile();
        return;
    }
    if (m_target.side == GitDiffSide::Untracked && m_target.path.endsWith(QLatin1Char('/'))) {
        showMessage(QStringLiteral("Untracked folder. Open it in the file tree to see its files."));
        return;
    }
    if (!m_runner)
        return;

    QStringList paths;
    if (!m_target.path.isEmpty())
        paths = {m_target.path};
    if (!m_target.origPath.isEmpty())
        paths.prepend(m_target.origPath);
    const GitDiffSide side = m_target.side;
    const QString revision = m_target.revision;
    using Doc = std::shared_ptr<const DiffDocument>;

    m_job = m_runner->submit(
        [paths, side, revision](GitBackend &git, std::stop_token stop) -> GitResult<Doc> {
            GitResult<QByteArray> raw = side == GitDiffSide::Commit ? git.commitDiff(revision, paths, stop)
                                                                    : git.diff(paths, side, stop);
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
    if (isPatchFile() && (doc->raw.isEmpty() || doc->parsed.files.empty())) {
        showMessage(doc->raw.isEmpty() ? QStringLiteral("The patch file is empty")
                                       : QStringLiteral("No diff found in this file. \"Edit as Text\" shows what is in it."));
        updateTitle();
        return;
    }
    if (doc->raw.isEmpty()) {
        showMessage(m_target.side == GitDiffSide::Commit ? QStringLiteral("This commit changes no files")
                                                         : QStringLiteral("No changes"));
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
    updateLineButtons();
    updatePatchBar();
}

// The patch buttons: shown for patch files, and usable when there is a repository to
// apply to and the file was read whole.
void DiffView::updatePatchBar()
{
    m_patchBar->setVisible(isPatchFile());
    if (!isPatchFile())
        return;
    const bool usable = m_patchApplyEnabled && m_doc && showsDiff() && !m_doc->truncated;
    const QString why = !m_patchApplyEnabled ? QStringLiteral("Open a folder with a git repository to apply patches")
                        : (m_doc && m_doc->truncated) ? QStringLiteral("This patch is too big to apply from here")
                                                      : QString();
    for (QPushButton *button : {m_patchCheck, m_patchApply, m_patchApplyStage, m_patchRevert}) {
        button->setEnabled(usable);
        if (!usable && !why.isEmpty())
            button->setToolTip(why);
    }
    if (usable) {
        m_patchCheck->setToolTip(QStringLiteral("See whether the patch applies, without changing anything"));
        m_patchApply->setToolTip(QStringLiteral("Change the files in the working tree"));
        m_patchApplyStage->setToolTip(QStringLiteral("Change the files and stage the change"));
        m_patchRevert->setToolTip(QStringLiteral("Take the patch's change out of the files again"));
    }
}

void DiffView::triggerTask(PatchTask task)
{
    if (!isPatchFile() || !m_doc || m_doc->truncated || !m_patchApplyEnabled)
        return;
    emit patchTaskRequested(task, m_doc->raw, QFileInfo(m_patchPath).fileName());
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
    if (isPatchFile()) {
        if (!m_doc || m_doc->truncated || !m_patchApplyEnabled)
            return {};
        return {QStringLiteral("Apply hunk"), QStringLiteral("Stage hunk")};
    }
    if (!m_doc || m_doc->truncated || m_shownTarget.side == GitDiffSide::Untracked
        || m_shownTarget.side == GitDiffSide::Commit)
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
    if (isPatchFile())
        action = index == 0 ? PatchAction::Apply : PatchAction::Stage;
    else if (m_shownTarget.side == GitDiffSide::Staged)
        action = PatchAction::Unstage;
    else if (index == 1)
        action = PatchAction::Discard;

    const std::string patch = diff::buildPatch(
        std::string_view(m_doc->raw.constData(), size_t(m_doc->raw.size())), file, {ref->hunk});
    if (!patch.empty())
        emit patchRequested(action, QByteArray::fromStdString(patch), QStringLiteral("hunk"));
}

std::vector<size_t> DiffView::selectedChangedLines() const
{
    std::vector<size_t> lines;
    if (!m_doc || !showsDiff() || !m_text->hasSelection())
        return lines;
    const Rope &rope = m_doc->text;
    const size_t start = m_text->selectionStart();
    const size_t end = m_text->selectionEnd();
    const size_t first = rope.lineOfOffset(start);
    size_t last = rope.lineOfOffset(end);
    if (last > first && end == rope.lineStart(last))
        --last; // the selection ends at the very start of a line: that line is not in it
    for (size_t l = first; l <= last && l < m_doc->parsed.lines.size(); ++l) {
        const diff::LineKind kind = m_doc->parsed.lines[l].kind;
        if (kind == diff::LineKind::Added || kind == diff::LineKind::Removed)
            lines.push_back(l);
    }
    return lines;
}

void DiffView::updateLineButtons()
{
    const QStringList hunkActions = actionsForHunks();
    bool usable = !hunkActions.isEmpty() && showsDiff();
    if (usable) {
        for (const diff::File &file : m_doc->parsed.files)
            usable = usable && !file.combined && !file.binary;
    }
    m_lineBar->setVisible(usable);
    if (!usable)
        return;

    const bool patch = isPatchFile();
    const bool staged = !patch && m_shownTarget.side == GitDiffSide::Staged;
    const size_t count = selectedChangedLines().size();
    const QString noun = count == 1 ? QStringLiteral("line") : QStringLiteral("lines");
    const QString number = count ? QStringLiteral("%1 ").arg(count) : QString();
    m_stageLines->setText(QStringLiteral("%1 %2%3").arg(patch ? "Apply" : staged ? "Unstage" : "Stage", number, noun));
    m_discardLines->setText(QStringLiteral("%1 %2%3").arg(patch ? "Stage" : "Discard", number, noun));
    m_discardLines->setVisible(!staged);
    m_stageLines->setEnabled(count > 0);
    m_discardLines->setEnabled(count > 0);
    const QString hint = count ? QString() : QStringLiteral("Select some changed lines in the diff first");
    m_stageLines->setToolTip(hint);
    m_discardLines->setToolTip(hint);
}

void DiffView::triggerLineAction(PatchAction action)
{
    if (actionsForHunks().isEmpty())
        return; // a commit, an untracked file or a cut diff cannot be applied
    const std::vector<size_t> lines = selectedChangedLines();
    if (lines.empty() || !m_doc)
        return;
    // Every file with chosen lines gets its own patch, but a target is one file.
    const diff::File *chosen = nullptr;
    for (const diff::File &file : m_doc->parsed.files) {
        if (lines.front() >= file.firstLine && lines.front() < file.firstLine + file.lineCount)
            chosen = &file;
    }
    if (!chosen)
        return;
    // Stage and Apply work on the old side, Unstage and Discard on the new side.
    const std::string patch = diff::buildLinePatch(
        std::string_view(m_doc->raw.constData(), size_t(m_doc->raw.size())), *chosen, lines,
        action == PatchAction::Unstage || action == PatchAction::Discard);
    if (patch.empty()) {
        m_title->setToolTip(QStringLiteral("This file can only be taken whole: use the hunk button."));
        return;
    }
    const QString what = lines.size() == 1 ? QStringLiteral("1 line") : QStringLiteral("%1 lines").arg(lines.size());
    emit patchRequested(action, QByteArray::fromStdString(patch), what);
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
