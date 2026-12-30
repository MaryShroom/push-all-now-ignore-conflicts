#pragma once

#include "Shells.h"

#include <QKeySequence>
#include <QList>
#include <QWidget>

class QTabWidget;
class QToolButton;
class QMenu;
class TerminalView;

// The terminals of the window: tabs, each a shell of its own, and a "+" button
// that opens another (a menu on it picks which of the installed shells).
class TerminalPanel : public QWidget
{
    Q_OBJECT

public:
    explicit TerminalPanel(QWidget *parent = nullptr);

    // The folder new terminals start in.
    void setWorkingDirectory(const QString &path) { m_workingDirectory = path; }
    // A new terminal in a new tab; `shell` is a path from installedShells(), or
    // empty for the default one. Null (with a message shown) when it did not start.
    TerminalView *newTerminal(const QString &shell = {});
    int count() const;
    TerminalView *terminalAt(int index) const;
    TerminalView *current() const;
    void focusCurrent();
    void closeTerminal(int index);
    void setPassThroughShortcuts(const QList<QKeySequence> &shortcuts);

    // The shell "+" opens: the saved choice, or the login shell.
    QString defaultShell() const;
    void setDefaultShell(const QString &path);

signals:
    void allClosed();

private:
    void refreshMenu();
    void updateTab(TerminalView *view);
    QString shellName(const QString &path) const;

    QTabWidget *m_tabs = nullptr;
    QToolButton *m_newButton = nullptr;
    QMenu *m_menu = nullptr;
    QString m_workingDirectory;
    QList<QKeySequence> m_passThrough;
    QList<term::ShellInfo> m_shells;
    int m_started = 0; // numbers the tabs
};
