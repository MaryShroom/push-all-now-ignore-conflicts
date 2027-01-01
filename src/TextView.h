#pragma once

#include <memory>
#include <vector>

#include "FoldMap.h"
#include "Rope.h"
#include "RowIndex.h"
#include "ByteRange.h"
#include "SelectionSet.h"
#include "WrapLine.h"

#include <QAbstractScrollArea>
#include <QColor>
#include <QElapsedTimer>
#include <QPoint>
#include <QString>
#include <QStringList>
#include <QTimer>

#include <array>
#include <cstdint>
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

    // ---- folding ----
    // With folding on, the gutter has a column of arrows. The ranges that can be
    // folded are given by the owner (sorted by header; they may be nested);
    // which of them are folded is kept here. A folded range shows its header
    // line followed by a "..." label, and its other lines take no room: rows on
    // screen are not the same as lines of text. Everything that takes a line
    // (scrolling, painting, clicks, firstVisibleLine) goes through that mapping.
    // A caret is never left inside a folded range: moving it there unfolds it.
    void setFoldingEnabled(bool on);
    bool foldingEnabled() const { return m_foldColumn; }
    // Replaces the foldable ranges. Folds that no longer have a range starting on
    // their header are dropped, the others take the new end.
    void setFoldRanges(std::vector<FoldRange> ranges);
    const std::vector<FoldRange> &foldRanges() const { return m_foldable; }
    // The folds that are on, as the map uses them (nested ones are left out).
    const FoldMap &foldMap() const { return m_foldMap; }
    bool isFolded(size_t headerLine) const { return m_foldMap.startingAt(headerLine) != nullptr; }
    // Folds the innermost range around `line` that is not folded yet. True if
    // something was folded. Carets that were inside move to the end of the header.
    bool foldAt(size_t line);
    // Unfolds the fold that hides `line`, or that starts on it. True if any.
    bool unfoldAt(size_t line);
    // The arrow in the gutter: folds or unfolds the range that starts on `line`.
    bool toggleFold(size_t headerLine);
    void foldAll();
    void unfoldAll();
    // Whole lines to show on `line`'s account: the last line of text that is on screen.
    size_t lastVisibleLine() const;

    // ---- soft wrap ----
    // With wrap on, a line longer than the view is cut into several rows (see
    // text/WrapLine.h) and there is no horizontal scroll bar. The line number is
    // on the first row of a line only. Rows count from the top, so the vertical
    // scroll position is a row, as it is with folding. Wrapping is off for
    // documents over wrapLimitBytes(), and for those with a line of more than
    // wrapLimitLineColumns() cells: the rows of every line are counted each
    // time the width changes, and those of a line each time it is edited.
    // setWordWrap(true) returns false and stays off for such a document, and a
    // document set later that is too large turns it off (wordWrapChanged says so).
    bool setWordWrap(bool on);
    bool wordWrap() const { return m_wrap; }
    static constexpr size_t wrapLimitBytes() { return size_t(256) << 20; }
    static constexpr size_t wrapLimitLineColumns() { return 2000000; }
    bool wrapAllowed() const { return m_rope.size() <= wrapLimitBytes() && m_longestLine <= wrapLimitLineColumns(); }
    // Cells in a row when wrapping, for tests and for the owner's information.
    size_t wrapColumns() const { return m_wrapColumns; }
    // All rows on screen in total.
    size_t displayRowCount() const { return rowCount(); }

    // The row of text that has `offset`, or the one `rows` below it (above when
    // negative), as offsets: the first and the last place a caret can be on it,
    // and the column its first character is at in its line. `*moved` says whether
    // it is another row than the one with `offset`; it is not at the first and
    // last row. Folded lines take no row.
    struct RowSpan {
        size_t start = 0;
        size_t end = 0;
        size_t startColumn = 0;
        size_t indent = 0; // cells a continuation row is drawn in from the left edge
    };
    RowSpan rowAround(size_t offset, long rows, bool *moved = nullptr) const;

    explicit TextView(QWidget *parent = nullptr);

    void setRope(const Rope &rope);
    const Rope &rope() const { return m_rope; }
    void setText(const QString &text);

    // Places drawn with a background behind the text (search matches), in
    // ascending order. `current` is the index of the one drawn stronger, or -1.
    // The view keeps the list, so a long one is not copied.
    using MarkList = std::shared_ptr<const std::vector<ByteRange>>;
    void setMarkedRanges(MarkList ranges, long current = -1);

    // Two brackets that belong together, drawn with a box behind them; `second`
    // is SIZE_MAX for a bracket with no partner, which is drawn in red.
    // SIZE_MAX for `first` clears it.
    void setBracketMarks(size_t first, size_t second);
    std::pair<size_t, size_t> bracketMarks() const { return {m_bracketFirst, m_bracketSecond}; }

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
    void wordWrapChanged(bool on);
    void foldsChanged();
    void selectionChanged();
    void lineActionTriggered(size_t line, int index);

protected:
    // Shows `rope` after an edit, keeping the selections and the scroll
    // position. `longestLine` is the width in columns of the widest line the
    // edit touched; the scroll range only ever grows with edits and is exact
    // again after setRope().
    void setRopeAfterEdit(const Rope &rope, size_t longestLine);

    // The exact width of the widest line of `rope` in columns: one pass over the
    // text, so not for the UI thread when the text is large.
    static size_t longestLineOf(const Rope &rope, int tabWidth);
    // Sets the scroll range to an exact width, wider or narrower than it was.
    void setLongestLine(size_t columns);

    // An edit happened at `line`, and the text got `delta` lines longer (or
    // shorter). Keeps folds on their lines; one that the edit reaches into is
    // unfolded. Call it before setRopeAfterEdit.
    void adjustFoldsForEdit(size_t line, long delta);
    // The same edit for the rows of wrapped lines. `after` is the text after this
    // one edit (m_rope is only replaced once the whole command is done), `offset`
    // and `newLength` say where the new text is, `lineDelta` how many lines the
    // text got longer. A no-op without wrap. Call it where adjustFoldsForEdit is.
    void wrapForEdit(const Rope &after, size_t offset, size_t newLength, long lineDelta);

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
    // One row of a line: bytes are counted from the start of the line, columns
    // from its first cell. Without wrap it is the whole line.
    struct RowSeg {
        size_t byteStart = 0;
        size_t byteEnd = 0;
        size_t colStart = 0;
        size_t colEnd = 0; // SIZE_MAX on the last row
        size_t indent = 0; // cells the text is drawn in from the left edge (not the first row)
        bool first = true;
        bool last = true;
    };
    RowSeg segmentOf(size_t line, size_t sub) const;
    const std::vector<wrap::Break> &breaksFor(size_t line) const;
    size_t indentFor(size_t line) const; // of the continuation rows of a wrapped line
    size_t rowsOfLine(size_t line) const { return m_wrap && line < m_rows.lines() ? m_rows.wrapCount(line) : 1; }
    // Which row of the line has this column (0 without wrap).
    size_t subRowOfColumn(size_t line, size_t column) const;
    size_t wrapColumnsNow() const;
    std::optional<size_t> syncWrap();
    void recountAll();
    uint32_t rowsForLine(const Rope &rope, size_t line) const;
    void paintLine(QPainter &painter, size_t line, const RowSeg &seg, int y, int viewportWidth) const;
    std::string readLine(size_t line, size_t maxBytes, bool *truncated = nullptr) const;
    size_t textOriginX() const;
    void setSelection(size_t anchor, size_t cursor);
    size_t anchorOffset() const { return m_selections.primary().anchor; }
    void selectLineAt(size_t offset);
    void selectWordAt(size_t offset);
    void extendSelectionTo(const QPoint &point);
    void autoScrollTick();
    bool actionAt(const QPoint &point, size_t *line, int *index) const;

    // The row of the first row of the line (a hidden line has its fold header's).
    size_t rowOfLine(size_t line) const;
    size_t lineOfRow(size_t row, size_t *sub = nullptr) const;
    size_t rowCount() const;
    int foldColumnWidth() const;
    const FoldRange *foldableAt(size_t line) const; // the range that starts on `line`
    void rebuildFolds();
    void foldsWereChanged();
    void pullSelectionsOutOfFolds();
    void revealSelections();
    bool placeholderAt(const QPoint &point, size_t *line) const;
    bool foldArrowAt(const QPoint &point, size_t *line) const;

    Rope m_rope;
    LineStyler m_styler;
    int m_tabWidth = 4;
    int m_minGutterColumns = 3;

    int m_lineHeight = 16;
    int m_ascent = 12;
    qreal m_cellWidth = 8;
    size_t m_longestLine = 0; // in columns

    SelectionSet m_selections;
    MarkList m_marks;
    long m_currentMark = -1;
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

    bool m_foldColumn = false;
    std::vector<FoldRange> m_foldable;  // sorted by header
    std::vector<FoldRange> m_collapsed; // folded, nested ones included
    FoldMap m_foldMap;                  // what m_collapsed comes to
    struct PlaceholderHit {
        QRect rect;
        size_t line;
    };
    mutable std::vector<PlaceholderHit> m_placeholderHits; // filled while painting

    bool m_wrap = false;
    bool m_wrapStale = false;      // the counts need a pass over all lines
    size_t m_wrapColumns = 0;
    RowIndex m_rows;               // only kept up to date while wrapping
    uint64_t m_wrapGeneration = 0; // changes whenever a cached break may be wrong
    struct CachedBreaks {
        uint64_t generation = 0;
        size_t line = 0;
        bool valid = false;
        size_t indent = 0; // of the rows after the first
        std::vector<wrap::Break> breaks;
    };
    mutable std::array<CachedBreaks, 6> m_breakCache;
    mutable size_t m_breakCacheNext = 0;

    SpanProvider m_spanProvider;
    GutterMarkProvider m_gutterMarks;
    bool m_highlightCurrentLine = false;
    size_t m_bracketFirst = SIZE_MAX;
    size_t m_bracketSecond = SIZE_MAX;

    QString m_preedit;
    std::string m_preeditUtf8;
    size_t m_preeditOffset = 0;
    std::vector<PreeditFormat> m_preeditFormats;
    int m_preeditCursor = -1;
};
