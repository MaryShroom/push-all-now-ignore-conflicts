#pragma once

#include "Screen.h"

#include <QAbstractScrollArea>
#include <QScrollBar>
#include <QKeySequence>
#include <QList>
#include <memory>

class QTimer;
namespace term {
class Pty;
}

// A terminal: a program on a pseudo-terminal, drawn from a term::Screen.
//
// Nothing runs while the program is quiet: output comes from the pty's socket
// notifier, a repaint is asked for only when the screen changed, and the cursor
// does not blink.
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

    QSize cellSize() const { return QSize(m_cellW, m_cellH); }
    // The top-left of a cell of the grid shown, in viewport coordinates (-1 rows: scrolled away).
    QPoint pointForCell(int row, int col) const;

signals:
    void titleChanged(const QString &title);
    // The program ended; the view stays, with a note, until Enter closes it.
    void finished(int exitCode);
    void closeRequested();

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
    Style styleOf(const term::Cell &cell, bool selected) const;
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
};
