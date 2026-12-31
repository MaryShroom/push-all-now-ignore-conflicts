#include "TerminalPanel.h"

#include "TerminalView.h"

#include <QActionGroup>
#include <QDir>
#include <QFileInfo>
#include <QMenu>
#include <QMessageBox>
#include <QSettings>
#include <QTabBar>
#include <QTabWidget>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

namespace {
QString canonical(const QString &path)
{
    const QString real = QFileInfo(path).canonicalFilePath();
    return real.isEmpty() ? path : real;
}
const char *kShellKey = "terminal/shell";
} // namespace

TerminalPanel::TerminalPanel(QWidget *parent) : QWidget(parent)
{
    setObjectName("terminalPanel");
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    m_tabs = new QTabWidget(this);
    m_tabs->setObjectName("terminalTabs");
    m_tabs->setDocumentMode(true);
    m_tabs->setTabsClosable(true);
    m_tabs->setMovable(true);
    layout->addWidget(m_tabs);

    m_newButton = new QToolButton(m_tabs);
    m_newButton->setObjectName("newTerminalButton");
    m_newButton->setText(QStringLiteral("+"));
    m_newButton->setAutoRaise(true);
    m_newButton->setPopupMode(QToolButton::MenuButtonPopup);
    m_menu = new QMenu(m_newButton);
    m_newButton->setMenu(m_menu);
    m_tabs->setCornerWidget(m_newButton, Qt::TopLeftCorner);
    connect(m_newButton, &QToolButton::clicked, this, [this] { newTerminal(); });
    connect(m_menu, &QMenu::aboutToShow, this, &TerminalPanel::refreshMenu);
    connect(m_tabs, &QTabWidget::tabCloseRequested, this, &TerminalPanel::closeTerminal);
    connect(m_tabs, &QTabWidget::currentChanged, this, [this](int) { focusCurrent(); });
    m_tabs->tabBar()->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_tabs->tabBar(), &QWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        const int index = m_tabs->tabBar()->tabAt(pos);
        TerminalView *view = terminalAt(index);
        if (!view)
            return;
        QMenu menu(this);
        QAction *move = menu.addAction("Move to Editor Area");
        move->setObjectName("moveToEditorAction");
        connect(move, &QAction::triggered, this, [this, view] { emit moveToEditorRequested(view); });
        QAction *close = menu.addAction("Close");
        connect(close, &QAction::triggered, this, [this, view] { closeTerminal(m_tabs->indexOf(view)); });
        menu.exec(m_tabs->tabBar()->mapToGlobal(pos));
    });

    m_shells = term::installedShells();
    m_newButton->setToolTip(QString("New terminal (%1)").arg(shellName(defaultShell())));
}

QString TerminalPanel::shellName(const QString &path) const
{
    for (const term::ShellInfo &s : m_shells) {
        if (s.path == path)
            return s.name;
    }
    return path.mid(path.lastIndexOf('/') + 1);
}

QString TerminalPanel::defaultShell() const
{
    const QString saved = QSettings(QStringLiteral("PANIC"), QStringLiteral("panic")).value(kShellKey).toString();
    return term::chooseShell(m_shells, saved, qEnvironmentVariable("SHELL"), canonical);
}

void TerminalPanel::setDefaultShell(const QString &path)
{
    QSettings(QStringLiteral("PANIC"), QStringLiteral("panic")).setValue(kShellKey, path);
    m_newButton->setToolTip(QString("New terminal (%1)").arg(shellName(defaultShell())));
}

void TerminalPanel::refreshMenu()
{
    m_shells = term::installedShells(); // a shell installed since the last look shows up
    m_menu->clear();
    const QString def = defaultShell();
    for (const term::ShellInfo &shell : std::as_const(m_shells)) {
        QAction *open = m_menu->addAction(QString("New %1").arg(shell.name));
        open->setObjectName("newShell:" + shell.path);
        const QString path = shell.path;
        connect(open, &QAction::triggered, this, [this, path] { newTerminal(path); });
    }
    m_menu->addSeparator();
    QMenu *defaults = m_menu->addMenu("Default Shell");
    defaults->setObjectName("defaultShellMenu");
    auto *group = new QActionGroup(defaults);
    for (const term::ShellInfo &shell : std::as_const(m_shells)) {
        QAction *choose = defaults->addAction(shell.name);
        choose->setObjectName("defaultShell:" + shell.path);
        choose->setCheckable(true);
        choose->setChecked(shell.path == def);
        group->addAction(choose);
        const QString path = shell.path;
        connect(choose, &QAction::triggered, this, [this, path] { setDefaultShell(path); });
    }
}

TerminalView *TerminalPanel::createTerminal(const QString &shell)
{
    const QString path = shell.isEmpty() ? defaultShell() : shell;
    auto *view = new TerminalView;
    view->setPassThroughShortcuts(m_passThrough);
    const QString dir = QFileInfo(m_workingDirectory).isDir() ? m_workingDirectory : QDir::homePath();
    QString error;
    if (!view->start(path, dir, &error)) {
        delete view;
        QMessageBox::warning(this, "Terminal", QString("Cannot start %1: %2").arg(path, error));
        return nullptr;
    }
    view->setProperty("shellName", shellName(path));
    view->setProperty("shellPath", path);
    view->setProperty("number", ++m_started);
    return view;
}

TerminalView *TerminalPanel::newTerminal(const QString &shell)
{
    TerminalView *view = createTerminal(shell);
    if (view)
        adopt(view);
    return view;
}

void TerminalPanel::adopt(TerminalView *view)
{
    view->setPassThroughShortcuts(m_passThrough);
    const int index = m_tabs->addTab(view, QString());
    updateTab(view);
    m_tabs->setCurrentIndex(index);
    connect(view, &TerminalView::titleChanged, this, [this, view] { updateTab(view); });
    connect(view, &TerminalView::closeRequested, this, [this, view] { closeTerminal(m_tabs->indexOf(view)); });
    connect(view, &TerminalView::urlRequested, this, &TerminalPanel::urlRequested);
    connect(view, &TerminalView::fileRequested, this, &TerminalPanel::fileRequested);
    view->setFocus();
}

bool TerminalPanel::release(TerminalView *view)
{
    const int index = m_tabs->indexOf(view);
    if (index < 0)
        return false;
    disconnect(view, nullptr, this, nullptr);
    m_tabs->removeTab(index);
    if (m_tabs->count() == 0)
        emit allClosed();
    return true;
}

QString TerminalPanel::label(const TerminalView *view)
{
    const QString name = view->property("shellName").toString();
    QString title = view->title().trimmed();
    if (title.isEmpty())
        return name;
    if (title.size() > 28)
        title = title.left(27) + QStringLiteral("\u2026");
    return QString("%1: %2").arg(name, title);
}

void TerminalPanel::updateTab(TerminalView *view)
{
    const int index = m_tabs->indexOf(view);
    if (index < 0)
        return;
    m_tabs->setTabText(index, label(view));
    m_tabs->setTabToolTip(index, view->title().isEmpty() ? view->property("shellPath").toString() : view->title());
}

int TerminalPanel::count() const
{
    return m_tabs->count();
}

TerminalView *TerminalPanel::terminalAt(int index) const
{
    return qobject_cast<TerminalView *>(m_tabs->widget(index));
}

TerminalView *TerminalPanel::current() const
{
    return qobject_cast<TerminalView *>(m_tabs->currentWidget());
}

void TerminalPanel::focusCurrent()
{
    if (TerminalView *view = current())
        view->setFocus();
}

void TerminalPanel::closeTerminal(int index)
{
    TerminalView *view = terminalAt(index);
    if (!view)
        return;
    m_tabs->removeTab(index);
    view->deleteLater(); // hangs up its shell
    if (m_tabs->count() == 0)
        emit allClosed();
}

void TerminalPanel::setPassThroughShortcuts(const QList<QKeySequence> &shortcuts)
{
    m_passThrough = shortcuts;
    for (int i = 0; i < m_tabs->count(); ++i) {
        if (TerminalView *view = terminalAt(i))
            view->setPassThroughShortcuts(shortcuts);
    }
}
