#include "FindBar.h"

#include <QColor>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSettings>
#include <QToolButton>
#include <QVBoxLayout>
#include <functional>

namespace {
QToolButton *toggle(const QString &text, const QString &tip, const QString &name, QWidget *parent)
{
    auto *b = new QToolButton(parent);
    b->setText(text);
    b->setToolTip(tip);
    b->setObjectName(name);
    b->setCheckable(true);
    b->setAutoRaise(true);
    b->setFocusPolicy(Qt::TabFocus);
    return b;
}

QSettings settings()
{
    return QSettings(QStringLiteral("PANIC"), QStringLiteral("panic"));
}

// Enter, Shift+Enter and Esc in a line edit of the bar.
class KeyFilter : public QObject
{
public:
    KeyFilter(FindBar *bar, std::function<void(QKeyEvent *)> handler) : QObject(bar), m_handler(std::move(handler)) {}
    bool eventFilter(QObject *, QEvent *event) override
    {
        if (event->type() != QEvent::KeyPress)
            return false;
        auto *key = static_cast<QKeyEvent *>(event);
        const bool enter = key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter;
        if (enter || key->key() == Qt::Key_Escape) {
            m_handler(key);
            return true;
        }
        return false;
    }

private:
    std::function<void(QKeyEvent *)> m_handler;
};
} // namespace

FindBar::FindBar(QWidget *parent) : QWidget(parent)
{
    setObjectName("findBar");
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(6, 3, 6, 3);
    outer->setSpacing(2);

    auto *findRow = new QHBoxLayout;
    findRow->setSpacing(3);
    auto *findLabel = new QLabel("Find:", this);
    m_pattern = new QLineEdit(this);
    m_pattern->setObjectName("findPattern");
    m_pattern->setClearButtonEnabled(true);
    findLabel->setBuddy(m_pattern);
    m_case = toggle("Aa", "Match case", "findCase", this);
    m_word = toggle("W", "Whole words only", "findWord", this);
    m_regex = toggle(".*", "Regular expression", "findRegex", this);
    m_previous = new QToolButton(this);
    m_previous->setText(QStringLiteral("\u25B2"));
    m_previous->setToolTip("Previous match (Shift+F3)");
    m_previous->setObjectName("findPrevious");
    m_previous->setAutoRaise(true);
    m_next = new QToolButton(this);
    m_next->setText(QStringLiteral("\u25BC"));
    m_next->setToolTip("Next match (F3)");
    m_next->setObjectName("findNext");
    m_next->setAutoRaise(true);
    m_status = new QLabel(this);
    m_status->setObjectName("findStatus");
    m_status->setMinimumWidth(110);
    m_close = new QToolButton(this);
    m_close->setText(QStringLiteral("\u2715"));
    m_close->setToolTip("Close (Esc)");
    m_close->setObjectName("findClose");
    m_close->setAutoRaise(true);
    findRow->addWidget(findLabel);
    findRow->addWidget(m_pattern, 1);
    findRow->addWidget(m_case);
    findRow->addWidget(m_word);
    findRow->addWidget(m_regex);
    findRow->addWidget(m_previous);
    findRow->addWidget(m_next);
    findRow->addWidget(m_status);
    findRow->addWidget(m_close);
    outer->addLayout(findRow);

    m_replaceRow = new QWidget(this);
    auto *replaceLayout = new QHBoxLayout(m_replaceRow);
    replaceLayout->setContentsMargins(0, 0, 0, 0);
    replaceLayout->setSpacing(3);
    auto *replaceLabel = new QLabel("Replace:", m_replaceRow);
    m_replacement = new QLineEdit(m_replaceRow);
    m_replacement->setObjectName("findReplacement");
    replaceLabel->setBuddy(m_replacement);
    m_replaceButton = new QPushButton("Replace", m_replaceRow);
    m_replaceButton->setObjectName("replaceOne");
    m_replaceAllButton = new QPushButton("Replace All", m_replaceRow);
    m_replaceAllButton->setObjectName("replaceAll");
    replaceLayout->addWidget(replaceLabel);
    replaceLayout->addWidget(m_replacement, 1);
    replaceLayout->addWidget(m_replaceButton);
    replaceLayout->addWidget(m_replaceAllButton);
    outer->addWidget(m_replaceRow);
    m_replaceRow->hide();

    // Keep the two label columns the same width so the fields line up.
    const int labelWidth = qMax(findLabel->sizeHint().width(), replaceLabel->sizeHint().width());
    findLabel->setMinimumWidth(labelWidth);
    replaceLabel->setMinimumWidth(labelWidth);

    QSettings s = settings();
    m_case->setChecked(s.value("find/matchCase", false).toBool());
    m_word->setChecked(s.value("find/wholeWord", false).toBool());
    m_regex->setChecked(s.value("find/regex", false).toBool());

    connect(m_pattern, &QLineEdit::textChanged, this, &FindBar::patternEdited);
    connect(m_case, &QToolButton::toggled, this, &FindBar::optionsChanged);
    connect(m_word, &QToolButton::toggled, this, &FindBar::optionsChanged);
    connect(m_regex, &QToolButton::toggled, this, &FindBar::optionsChanged);
    connect(m_next, &QToolButton::clicked, this, [this] { findNext(); });
    connect(m_previous, &QToolButton::clicked, this, [this] { findPrevious(); });
    connect(m_close, &QToolButton::clicked, this, &FindBar::closeBar);
    connect(m_replaceButton, &QPushButton::clicked, this, &FindBar::replaceOne);
    connect(m_replaceAllButton, &QPushButton::clicked, this, &FindBar::replaceEverything);

    m_pattern->installEventFilter(new KeyFilter(this, [this](QKeyEvent *key) {
        if (key->key() == Qt::Key_Escape)
            closeBar();
        else if (key->modifiers() & Qt::ShiftModifier)
            findPrevious();
        else
            findNext();
    }));
    m_replacement->installEventFilter(new KeyFilter(this, [this](QKeyEvent *key) {
        if (key->key() == Qt::Key_Escape)
            closeBar();
        else
            replaceOne();
    }));

    setTabOrder(m_pattern, m_replacement);
    hide();
}

QString FindBar::pattern() const
{
    return m_pattern->text();
}

Editor::FindOptions FindBar::options() const
{
    return {m_case->isChecked(), m_word->isChecked(), m_regex->isChecked()};
}

bool FindBar::replaceRowVisible() const
{
    return !m_replaceRow->isHidden();
}

void FindBar::saveOptions() const
{
    QSettings s = settings();
    s.setValue("find/matchCase", m_case->isChecked());
    s.setValue("find/wholeWord", m_word->isChecked());
    s.setValue("find/regex", m_regex->isChecked());
}

void FindBar::setEditor(Editor *editor)
{
    if (m_editor == editor)
        return;
    if (m_editor) {
        disconnect(m_editor, nullptr, this, nullptr);
        m_editor->setFindQuery({}, {}); // its marks go away with the bar's attention
    }
    m_editor = editor;
    if (!m_editor) {
        updateStatus();
        return;
    }
    connect(m_editor, &Editor::findStatusChanged, this, &FindBar::updateStatus);
    connect(m_editor, &Editor::replaceFinished, this, &FindBar::replaceFinished);
    if (isVisible())
        applyQuery();
    updateStatus();
}

void FindBar::open(const QString &seed, bool replace)
{
    m_replaceRow->setVisible(replace);
    show();
    if (!seed.isEmpty() && !seed.contains(QLatin1Char('\n')) && seed.size() <= 200)
        m_pattern->setText(seed);
    applyQuery();
    m_pattern->setFocus();
    m_pattern->selectAll();
}

void FindBar::openFind(const QString &seed) { open(seed, false); }
void FindBar::openReplace(const QString &seed) { open(seed, true); }

void FindBar::showMatch(const QString &pattern, Editor::FindOptions o)
{
    {
        const QSignalBlocker a(m_pattern), b(m_case), c(m_word), d(m_regex);
        m_pattern->setText(pattern);
        m_case->setChecked(o.matchCase);
        m_word->setChecked(o.wholeWord);
        m_regex->setChecked(o.regex);
    }
    m_notice.clear();
    show();
    applyQuery();
    if (m_editor && !pattern.isEmpty())
        m_editor->findNext(true);
    updateStatus();
}

void FindBar::closeBar()
{
    if (m_editor) {
        m_editor->setFindQuery({}, {});
        if (m_editor->widget())
            m_editor->widget()->setFocus();
    }
    m_notice.clear();
    hide();
    emit closed();
}

void FindBar::applyQuery()
{
    if (!m_editor)
        return;
    m_editor->setFindQuery(m_pattern->text(), options());
    updateStatus();
}

void FindBar::patternEdited()
{
    m_notice.clear();
    applyQuery();
    // Keep a match that still fits; otherwise move to the first one from the caret.
    if (m_editor && !m_pattern->text().isEmpty())
        m_editor->findNext(true);
    updateStatus();
}

void FindBar::optionsChanged()
{
    saveOptions();
    m_notice.clear();
    applyQuery();
    if (m_editor && !m_pattern->text().isEmpty())
        m_editor->findNext(true);
    updateStatus();
}

void FindBar::findNext()
{
    if (!m_editor)
        return;
    if (isHidden()) {
        // The bar is closed: F3 still goes on with the last pattern.
        if (m_pattern->text().isEmpty()) {
            openFind(m_editor->selectedText());
            return;
        }
        m_editor->setFindQuery(m_pattern->text(), options());
    }
    m_notice.clear();
    m_editor->findNext(false);
    updateStatus();
}

void FindBar::findPrevious()
{
    if (!m_editor)
        return;
    if (isHidden()) {
        if (m_pattern->text().isEmpty()) {
            openFind(m_editor->selectedText());
            return;
        }
        m_editor->setFindQuery(m_pattern->text(), options());
    }
    m_notice.clear();
    m_editor->findPrevious();
    updateStatus();
}

void FindBar::replaceOne()
{
    if (!m_editor || m_pattern->text().isEmpty())
        return;
    m_notice.clear();
    m_editor->replaceCurrent(m_replacement->text());
    updateStatus();
}

void FindBar::replaceEverything()
{
    if (!m_editor || m_pattern->text().isEmpty())
        return;
    m_notice = "Replacing...";
    m_replaceAllButton->setEnabled(false);
    m_editor->replaceAll(m_replacement->text());
    updateStatus();
}

void FindBar::replaceFinished(int count)
{
    m_replaceAllButton->setEnabled(true);
    if (count < 0)
        m_notice = m_editor && m_editor->isReadOnly() ? "Read-only" : "Could not replace";
    else if (count == 0)
        m_notice = "No matches";
    else
        m_notice = count == 1 ? QStringLiteral("Replaced 1 match") : QStringLiteral("Replaced %1 matches").arg(count);
    updateStatus();
}

void FindBar::setFieldError(bool error)
{
    QPalette p = m_pattern->palette();
    if (error) {
        p.setColor(QPalette::Base, QColor(255, 80, 80, 90));
    } else {
        p = QPalette();
    }
    m_pattern->setPalette(p);
}

void FindBar::updateStatus()
{
    const bool haveEditor = m_editor != nullptr;
    const bool haveText = !m_pattern->text().isEmpty();
    m_replaceButton->setEnabled(haveEditor && haveText);
    m_next->setEnabled(haveEditor && haveText);
    m_previous->setEnabled(haveEditor && haveText);
    if (!haveEditor || !haveText) {
        m_status->setText(m_notice);
        setFieldError(false);
        m_status->setToolTip({});
        return;
    }
    const Editor::FindStatus st = m_editor->findStatus();
    m_replaceAllButton->setEnabled(!m_editor->isReadOnly() && st.valid && m_notice != "Replacing...");
    m_replaceButton->setEnabled(!m_editor->isReadOnly() && st.valid);
    if (!st.valid) {
        m_status->setText("Invalid pattern");
        m_status->setToolTip(st.error);
        setFieldError(true);
        return;
    }
    m_status->setToolTip({});
    QString text;
    bool none = false;
    if (!m_notice.isEmpty()) {
        text = m_notice;
    } else if (st.searching) {
        text = "Searching...";
    } else if (st.total == 0) {
        text = "No matches";
        none = true;
    } else {
        const QString total = st.limited ? QStringLiteral("%1+").arg(st.total) : QString::number(st.total);
        text = st.current > 0 ? QStringLiteral("%1 of %2").arg(st.current).arg(total)
                              : QStringLiteral("%1 matches").arg(total);
    }
    m_status->setText(text);
    setFieldError(none);
}
