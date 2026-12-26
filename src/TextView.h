#pragma once

#include "Rope.h"
#include "SelectionSet.h"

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
// - It can hold any number of selections (see text/SelectionSet.h), all drawn,
//   and draw a caret at the end of each. Alone it only ever has one, made with
//   the mouse; EditView makes more.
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

    // Colors for parts of a line, for syntax highlighting. Offsets are in the
    // Rope. The provider appends the spans that overlap [from, to) to `out`,
    // sorted and without overlaps; text between spans has the line's own color.
    struct ColorSpan {
        size_t start = 0;
        size_t end = 0;
        QColor color;
        bool italic = false;
        bool bold = false;
    };
    using SpanProvider = std::function<void(size_t from, size_t to, std::vector<ColorSpan> &out)>;
    // Call update() on the viewport when its answers change.
    void setSpanProvider(SpanProvider provider);

    // A thin colored bar at the left edge of a line's gutter, with small red
    // triangles where lines were removed. Used for git change marks.
    struct GutterMark {
        QColor bar;                  // invalid: no bar
        bool deletedAbove = false;   // lines were removed just above this line
        bool deletedBelow = false;   // ... or just below it (the end of the text)
        QColor deletedColor;         // the triangles; invalid: red
    };
    using GutterMarkProvider = std::function<GutterMark(size_t line)>;
    // Call update() on the viewport when its answers change.
    void setGutterMarkProvider(GutterMarkProvider provider);

    explicit TextView(QWidget *parent = nullptr);

    void setRope(const Rope &rope);
    const Rope &rope() const { return m_rope; }
    void setText(const QString &text);

    // Tints the line of the primary caret and draws its number in the text color.
    // Off by default; a diff viewer has no caret.
    void setHighlightCurrentLine(bool on);

    // Called for each visible line when painting. Call update() on the
    // viewport, or this function again, when its answers change.
    void setLineStyler(LineStyler styler);
    // The gutter is at least this many characters wide. It always fits the
    // line numbers. A diff viewer with two number columns raises it.
    void setMinimumGutterColumns(int columns);
    void setTabWidth(int tabWidth);
    int tabWidth() const { return m_tabWidth; }

    // Selection. hasSelection() is true when any selection is more than a caret.
    // selectionStart() and selectionEnd() are those of the primary selection.
    bool hasSelection() const { return m_selections.hasRange(); }
    size_t selectionStart() const { return m_selections.primary().start(); }
    size_t selectionEnd() const { return m_selections.primary().end(); }
    // The selected text; several selections are joined with '\n'.
    QString selectedText() const;
    void select(size_t start, size_t end);
    void selectAll();
    void clearSelection();
    virtual void copy() const;

    const SelectionSet &selections() const { return m_selections; }
    // Replaces all selections. Offsets must be on character boundaries.
    void setSelections(const SelectionSet &selections);
    // Draw a caret at the head of every selection while the view has focus.
    void setCaretVisible(bool visible);
    // Let Alt+click add a caret, and Alt+drag a selection, to the existing ones.
    void setMultiCursorMouse(bool enabled) { m_multiCursorMouse = enabled; }

    // Scrolls just enough to show `offset`.
    void ensureOffsetVisible(size_t offset);

    // Text being composed by an input method. It is drawn inline at `offset`,
    // pushing the rest of the line to the right, but it is not in the Rope.
    // `formats` say how parts of it look (UTF-16 ranges into `text`); with none
    // the whole thing is underlined. `cursor` is a UTF-16 position in `text`
    // where a caret is drawn, or -1 for none. An empty text clears it.
    struct PreeditFormat {
        int start = 0;
        int length = 0;
        bool underline = true;
        QColor background; // invalid: none
    };
    void setPreedit(size_t offset, const QString &text, const std::vector<PreeditFormat> &formats, int cursor);
    void clearPreedit() { setPreedit(0, QString(), {}, -1); }
    bool hasPreedit() const { return !m_preedit.isEmpty(); }
    const QString &preeditText() const { return m_preedit; }
    size_t preeditOffset() const { return m_preeditOffset; }
    // Cell of `offset`, or of the cursor inside the preedit text, in viewport
    // coordinates. For input methods to place their candidate windows.
    QRect caretRect(size_t offset) const;
    QRect preeditCursorRect() const;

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
    // Shows `rope` after an edit, keeping the selections and the scroll
    // position. `longestLine` is the width in columns of the widest line the
    // edit touched; the scroll range only ever grows with edits and is exact
    // again after setRope().
    void setRopeAfterEdit(const Rope &rope, size_t longestLine);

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
    size_t anchorOffset() const { return m_selections.primary().anchor; }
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

    SelectionSet m_selections;
    SelectionSet m_baseSelections; // the selections an Alt+drag adds to
    bool m_additive = false;
    bool m_multiCursorMouse = false;
    bool m_caretVisible = false;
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

    SpanProvider m_spanProvider;
    GutterMarkProvider m_gutterMarks;
    bool m_highlightCurrentLine = false;

    QString m_preedit;
    std::string m_preeditUtf8;
    size_t m_preeditOffset = 0;
    std::vector<PreeditFormat> m_preeditFormats;
    int m_preeditCursor = -1;
};
