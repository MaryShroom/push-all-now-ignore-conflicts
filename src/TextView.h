#pragma once

#include "Rope.h"

#include <QAbstractScrollArea>
#include <QColor>
#include <QElapsedTimer>
#include <QPoint>
#include <QString>
#include <QStringList>
#include <QTimer>

#include <functional>
#include <vector>
#include <optional>

// A read-only view of text, drawn by us instead of by Qt's text engine. This
// is the first piece of the custom editor, and it is also what shows diffs.
//
// - Only the lines on screen are read and painted, so a huge file costs the
//   same to show as a small one. A rope snapshot is all it keeps, so setting
//   the text is O(1) (apart from one pass that finds the longest line).
// - The text is laid out on a grid of equal cells, see text/CellLayout.h:
//   wide characters take two cells, tabs go to the next tab stop, and control
//   characters are drawn as visible symbols.
// - It runs no timers while idle. The only timer is the autoscroll while you
//   drag a selection outside the view.
// - You can select with the mouse (drag, double click for a word, triple
//   click or click in the gutter for a line, shift+click to extend), select
//   all, and copy. Selecting also fills the X11 primary selection.
// - Line colors and gutter text come from a callback that is asked about the
//   visible lines only, so a diff viewer can color 100,000 lines for free.
//
// Offsets are bytes into the Rope, always on character boundaries.
class TextView : public QAbstractScrollArea
{
    Q_OBJECT

public:
    struct LineStyle {
        QColor background;        // invalid: none
        QColor foreground;        // invalid: the palette's text color
        std::optional<QString> gutter; // unset: the line number
        bool bold = false;
        // Clickable labels at the right edge of the line, like "Stage hunk".
        // A click on one sends lineActionTriggered(line, index).
        QStringList actions;
    };
    using LineStyler = std::function<LineStyle(size_t line)>;

    explicit TextView(QWidget *parent = nullptr);

    void setRope(const Rope &rope);
    const Rope &rope() const { return m_rope; }
    void setText(const QString &text);

    // Called for each visible line when painting. Call update() on the
    // viewport, or this function again, when its answers change.
    void setLineStyler(LineStyler styler);
    // The gutter is at least this many characters wide. It always fits the
    // line numbers. A diff viewer with two number columns raises it.
    void setMinimumGutterColumns(int columns);
    void setTabWidth(int tabWidth);
    int tabWidth() const { return m_tabWidth; }

    // Selection
    bool hasSelection() const { return m_anchor != m_cursor; }
    size_t selectionStart() const { return std::min(m_anchor, m_cursor); }
    size_t selectionEnd() const { return std::max(m_anchor, m_cursor); }
    QString selectedText() const;
    void select(size_t start, size_t end);
    void selectAll();
    void clearSelection();
    void copy() const;

    // Scrolling and geometry
    size_t firstVisibleLine() const;
    int visibleLineCount() const; // whole lines that fit
    void scrollToLine(size_t line);
    int lineHeight() const { return m_lineHeight; }
    qreal cellWidth() const { return m_cellWidth; }
    int gutterWidth() const;
    // Where a character cell is in viewport coordinates (its top-left corner).
    QPoint pointForCell(size_t line, size_t column) const;
    // The offset closest to a point in viewport coordinates.
    size_t offsetAt(const QPoint &point) const;

    // Where the action labels were last drawn, in viewport coordinates. For tests.
    QRect actionRect(size_t line, int index) const;

signals:
    void selectionChanged();
    void lineActionTriggered(size_t line, int index);

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void changeEvent(QEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    bool viewportEvent(QEvent *event) override;

private:
    void updateMetrics();
    void updateScrollBars();
    void computeLongestLine();
    void paintLine(QPainter &painter, size_t line, int y, int viewportWidth) const;
    std::string readLine(size_t line, size_t maxBytes, bool *truncated = nullptr) const;
    size_t textOriginX() const;
    void setSelection(size_t anchor, size_t cursor);
    void selectLineAt(size_t offset);
    void selectWordAt(size_t offset);
    void extendSelectionTo(const QPoint &point);
    void autoScrollTick();
    bool actionAt(const QPoint &point, size_t *line, int *index) const;

    Rope m_rope;
    LineStyler m_styler;
    int m_tabWidth = 4;
    int m_minGutterColumns = 3;

    int m_lineHeight = 16;
    int m_ascent = 12;
    qreal m_cellWidth = 8;
    size_t m_longestLine = 0; // in columns

    size_t m_anchor = 0;
    size_t m_cursor = 0;
    bool m_dragging = false;
    bool m_selectingLines = false; // a triple click or gutter click is being dragged
    QPoint m_lastMouse;
    QTimer m_autoScroll{this};
    QElapsedTimer m_doubleClickTimer; // to recognise a triple click
    QPoint m_doubleClickPoint;

    struct ActionHit {
        QRect rect;
        size_t line;
        int index;
    };
    mutable std::vector<ActionHit> m_actionHits; // filled while painting
};
