#pragma once

#include "Screen.h"

#include <QAbstractScrollArea>
#include <QScrollBar>
#include <QKeySequence>
#include <QList>
#include <memory>
#include <vector>

class QTimer;
class QUrl;
namespace term {
class Pty;
}

// A terminal: a program on a pseudo-terminal, drawn from a term::Screen.
//
// Nothing runs while the program is quiet: output comes from the pty's socket
// notifier, a repaint is asked for only when the screen changed, and the cursor
// stops blinking about ten seconds after the last key or output, so an idle
// terminal costs no CPU.
//
// Ctrl+click opens what is under the mouse: an address (http, https, ftp, mailto),
// a link a program wrote (OSC 8), or the name of a file that exists, with an
// optional ":line:column" after it. The view only reports it (urlRequested,
// fileRequested); the window decides what opening means.
class TerminalView : public QAbstractScrollArea
{
    Q_OBJECT

public:
    explicit TerminalView(QWidget *parent = nullptr);
    ~TerminalView() override;

    // Starts `program` (a full path) in `workingDirectory`. False with `error`
    // set when it cannot be started.
    bool start(const QString &program, const QString &workingDirectory, QString *error = nullptr);

    // Shown in the tab: the title the program set, or empty.
    QString title() const { return QString::fromStdString(m_screen.title()); }
    bool isFinished() const { return m_finished; }
    term::Screen &screen() { return m_screen; }
    const term::Screen &screen() const { return m_screen; }
    term::Pty *pty() { return m_pty; }

    // Bytes as if the program had written them.
    void feed(const QByteArray &data);
    // Text as if typed; a paste when `paste` (brackets it when the program asked
    // for that, and turns line breaks into Enter).
    void sendText(const QString &text, bool paste = false);

    // Keys the application keeps for itself (the shortcut that hides the terminal).
    void setPassThroughShortcuts(const QList<QKeySequence> &shortcuts) { m_passThrough = shortcuts; }

    bool hasSelection() const { return m_hasSelection; }
    QString selectedText() const;
    void setSelection(size_t fromLine, int fromCol, size_t toLine, int toCol);
    void clearSelection();
    void selectAll();
    void copy();
    void paste();
    void clearScrollback();

    // The bytes to send for a key, or empty when it is not one the terminal
    // handles itself. `text` is what the key types.
    static QByteArray encodeKey(int key, Qt::KeyboardModifiers modifiers, const QString &text, bool appCursorKeys,
                                bool appKeypad);
    // A mouse report in the form the program asked for. `button`: 0 left, 1
    // middle, 2 right, 64 / 65 wheel up / down; `motion` for a move with a button held.
    static QByteArray encodeMouse(int button, bool release, bool motion, Qt::KeyboardModifiers modifiers, int col,
                                  int row, bool sgr);

    // Something to open.
    struct Link {
        bool valid = false;
        size_t startLine = 0; // the cells it covers, both ends included
        int startCol = 0;
        size_t endLine = 0;
        int endCol = 0;
        QString target;    // the address, or the absolute path of a file
        bool isFile = false;
        int line = 0;      // for a file: from 0, or 0 when none was given
        int column = 0;
        bool operator==(const Link &o) const {
            return valid == o.valid && startLine == o.startLine && startCol == o.startCol && target == o.target;
        }
    };
    // The link at a cell (line as in Screen::line), or an invalid one.
    Link linkAt(size_t line, int col) const;
    // The folder relative file names in the output are taken from: where the
    // shell is now, or where it started.
    QString currentDirectory() const;

    // The cursor blinks while the view has focus (a setting, shared by all
    // views, read again whenever one gets focus); it stops after `toggles` changes
    // without a key or output.
    bool cursorBlink() const { return m_blink; }
    // Programs may put text on the clipboard (OSC 52); on by default and shared by all terminals.
    bool allowClipboardWrite() const { return m_clipboardWrite; }
    void setAllowClipboardWrite(bool on);
    void setCursorBlink(bool on);
    bool isBlinking() const;                // the timer is running
    bool cursorShown() const { return m_blinkOn || !hasFocus(); }
    void setBlinkTiming(int intervalMs, int toggles);

    QSize cellSize() const { return QSize(m_cellW, m_cellH); }
    // The top-left of a cell of the grid shown, in viewport coordinates (-1 rows: scrolled away).
    QPoint pointForCell(int row, int col) const;

signals:
    void titleChanged(const QString &title);
    // The program ended; the view stays, with a note, until Enter closes it.
    void finished(int exitCode);
    void closeRequested();
    // Ctrl+click on an address / on a file (line and column from 0, 0 when not given).
    void urlRequested(const QUrl &url);
    void fileRequested(const QString &path, int line, int column);

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void inputMethodEvent(QInputMethodEvent *event) override;
    QVariant inputMethodQuery(Qt::InputMethodQuery query) const override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void focusInEvent(QFocusEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    bool event(QEvent *event) override;
    bool focusNextPrevChild(bool) override { return false; } // Tab belongs to the program
    void changeEvent(QEvent *event) override;
    void keyReleaseEvent(QKeyEvent *event) override;
    bool viewportEvent(QEvent *event) override;

private:
    struct Style {
        QColor fg;
        QColor bg;
        uint16_t flags = 0;
        bool operator==(const Style &) const = default;
    };
    void applyFont();
    void updateGrid();
    void afterOutput();
    void syncScrollBar();
    int firstVisibleLine() const { return verticalScrollBar()->value(); }
    QColor resolve(const term::Color &c, bool foreground) const;
    Style styleOf(const term::Cell &cell, bool selected, bool hovered = false) const;
    bool inHover(size_t line, int col) const;
    void updateHover(const QPoint &pos, Qt::KeyboardModifiers modifiers);
    void clearHover();
    void activateLink(const Link &link);
    void restartBlink();
    void blinkTick();
    void loadBlinkSetting();
    void setClipboardFromProgram(const std::string &targets, const std::string &text);
    bool selected(size_t line, int col) const;
    void cellAt(const QPoint &p, size_t *line, int *col) const;
    void report(const QMouseEvent *event, bool release, bool motion);
    void startSelection(size_t line, int col);
    void extendSelection(size_t line, int col);
    void publishSelection();
    void selectWord(size_t line, int col);
    void selectLineAt(size_t line);
    void scrollToBottom();
    void dragScroll();
    bool mouseReporting(Qt::KeyboardModifiers modifiers) const;

    term::Screen m_screen;
    term::Pty *m_pty = nullptr;
    bool m_finished = false;
    bool m_darkTheme = true;
    QFont m_font;
    int m_cellW = 8;
    int m_cellH = 16;
    int m_ascent = 12;
    int m_cols = 80;
    int m_rows = 24;
    uint64_t m_seenGeneration = ~0ull;
    int m_seenCursor = -1;
    // What the last paint drew, row by row, so that output repaints only the
    // rows (and cursor cells) that really changed: holding an arrow key moves
    // the cursor a cell and should not redraw the whole screen.
    void invalidateChangedRows();
    std::vector<term::Line> m_painted;
    std::vector<char> m_paintedOk;
    size_t m_paintedFirst = 0;
    QRect m_paintedCursor;
    QList<QKeySequence> m_passThrough;

    bool m_hasSelection = false;
    bool m_selecting = false;
    size_t m_anchorLine = 0;
    int m_anchorCol = 0;
    size_t m_headLine = 0;
    int m_headCol = 0;
    int m_clickCount = 0;
    QTimer *m_dragTimer = nullptr;
    QPoint m_dragPoint;
    int m_buttonHeld = -1; // for mouse reports of motion
    int m_lastReportedCol = -1;
    int m_lastReportedRow = -1;

    Link m_hover;       // under the mouse with Ctrl held
    Link m_pressedLink; // Ctrl+pressed on, opened on release
    QString m_startDirectory;

    QTimer *m_blinkTimer = nullptr;
    bool m_blink = true;
    bool m_clipboardWrite = true;
    bool m_blinkOn = true;
    int m_blinkBudget = 0;
    int m_blinkToggles = 20;
};
