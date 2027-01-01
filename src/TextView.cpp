#include "TextView.h"

#include "CellLayout.h"
#include "RopeCells.h"

#include <QApplication>
#include <QClipboard>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QScrollBar>

#include <algorithm>
#include <climits>

namespace {
constexpr int kGutterPadding = 6;
constexpr int kMarkWidth = 3; // the git change bar, inside the left padding
constexpr int kTextPadding = 4;
constexpr int kAutoScrollMs = 40;
constexpr size_t kLongLineBytes = 4096; // lines longer than this are read in windows

void appendCodePoint(QString &out, char32_t codePoint)
{
    if (codePoint > 0xFFFF) {
        out += QChar(QChar::highSurrogate(codePoint));
        out += QChar(QChar::lowSurrogate(codePoint));
    } else {
        out += QChar(static_cast<char16_t>(codePoint));
    }
}

int digitsIn(size_t number)
{
    int digits = 1;
    for (; number >= 10; number /= 10)
        ++digits;
    return digits;
}
} // namespace

TextView::TextView(QWidget *parent) : QAbstractScrollArea(parent)
{
    setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    setFocusPolicy(Qt::StrongFocus);
    viewport()->setCursor(Qt::IBeamCursor);
    viewport()->setMouseTracking(true); // to show a hand over an action label
    viewport()->setAutoFillBackground(false);

    m_autoScroll.setInterval(kAutoScrollMs);
    connect(&m_autoScroll, &QTimer::timeout, this, &TextView::autoScrollTick);

    connect(verticalScrollBar(), &QScrollBar::valueChanged, this, [this] { viewport()->update(); });
    connect(horizontalScrollBar(), &QScrollBar::valueChanged, this, [this] { viewport()->update(); });

    updateMetrics();
}

void TextView::updateMetrics()
{
    const QFontMetricsF metrics(font());
    m_lineHeight = std::max(1, qCeil(metrics.height()));
    m_ascent = qRound(metrics.ascent());
    m_cellWidth = std::max<qreal>(1, metrics.horizontalAdvance(QLatin1Char('M')));
    updateScrollBars();
    viewport()->update();
}

void TextView::changeEvent(QEvent *event)
{
    QAbstractScrollArea::changeEvent(event);
    if (event->type() == QEvent::FontChange)
        updateMetrics();
    else if (event->type() == QEvent::PaletteChange)
        viewport()->update();
}

void TextView::setRope(const Rope &rope)
{
    m_rope = rope;
    m_collapsed.clear();
    m_foldable.clear();
    m_foldMap.set({});
    ++m_wrapGeneration;
    m_wrapStale = true;
    m_selections = SelectionSet();
    m_additive = false;
    m_preedit.clear();
    m_preeditUtf8.clear();
    computeLongestLine();
    if (m_wrap && !wrapAllowed())
        setWordWrap(false);
    updateScrollBars();
    viewport()->update();
    emit selectionChanged();
}

void TextView::setRopeAfterEdit(const Rope &rope, size_t longestLine)
{
    m_rope = rope;
    m_longestLine = std::max(m_longestLine, longestLine);
    ++m_wrapGeneration;
    if (m_wrap && !wrapAllowed())
        setWordWrap(false);
    rebuildFolds();
    updateScrollBars();
    viewport()->update();
}

void TextView::setCaretVisible(bool visible)
{
    m_caretVisible = visible;
    viewport()->update();
}

void TextView::setSelections(const SelectionSet &selections)
{
    if (selections == m_selections)
        return;
    m_selections = selections;
    revealSelections();
    viewport()->update();
    emit selectionChanged();
}

void TextView::ensureOffsetVisible(size_t offset)
{
    const size_t line = m_rope.lineOfOffset(std::min(offset, m_rope.size()));
    QScrollBar *vertical = verticalScrollBar();
    const size_t first = size_t(vertical->value()); // a row
    size_t column = cell::columnOfOffset(m_rope, m_rope.lineStart(line), offset, m_tabWidth);
    const size_t row = rowOfLine(line) + (m_wrap ? subRowOfColumn(line, column) : 0);
    const size_t visible = size_t(visibleLineCount());
    if (row < first)
        vertical->setValue(int(row));
    else if (row >= first + visible)
        vertical->setValue(int(row - visible + 1));

    if (m_wrap)
        return; // no horizontal scrolling
    if (hasPreedit() && offset == m_preeditOffset) { // keep the end of what is being composed in view
        const QByteArray utf8 = m_preedit.toUtf8();
        column += cell::lineColumns(std::string_view(utf8.constData(), size_t(utf8.size())), m_tabWidth);
    }
    QScrollBar *horizontal = horizontalScrollBar();
    const int textWidth = std::max(1, viewport()->width() - int(textOriginX()));
    const int x = qRound(double(column) * m_cellWidth);
    if (x < horizontal->value())
        horizontal->setValue(x);
    else if (x + qCeil(m_cellWidth) + 2 > horizontal->value() + textWidth)
        horizontal->setValue(x + qCeil(m_cellWidth) + 2 - textWidth);
}

void TextView::setHighlightCurrentLine(bool on)
{
    m_highlightCurrentLine = on;
    viewport()->update();
}

void TextView::setSpanProvider(SpanProvider provider)
{
    m_spanProvider = std::move(provider);
    viewport()->update();
}

void TextView::setPreedit(size_t offset, const QString &text, const std::vector<PreeditFormat> &formats, int cursor)
{
    if (text.isEmpty() && m_preedit.isEmpty())
        return;
    m_preedit = text;
    const QByteArray utf8 = text.toUtf8();
    m_preeditUtf8.assign(utf8.constData(), static_cast<size_t>(utf8.size()));
    m_preeditOffset = std::min(offset, m_rope.size());
    m_preeditFormats = formats;
    m_preeditCursor = cursor < 0 ? -1 : std::min<int>(cursor, int(text.size()));
    if (!text.isEmpty()) {
        // Make room to scroll to the end of the line, as an edit would.
        const size_t line = m_rope.lineOfOffset(m_preeditOffset);
        m_longestLine = std::max(m_longestLine, cell::lineColumnsOf(m_rope, line, m_tabWidth) + cell::lineColumns(m_preeditUtf8, m_tabWidth));
        updateScrollBars();
    }
    viewport()->update();
}

QRect TextView::caretRect(size_t offset) const
{
    offset = std::min(offset, m_rope.size());
    const size_t line = m_rope.lineOfOffset(offset);
    const size_t start = m_rope.lineStart(line);
    const size_t column = cell::columnOfOffset(m_rope, start, offset, m_tabWidth);
    return QRect(pointForCell(line, column), QSize(2, m_lineHeight));
}

QRect TextView::preeditCursorRect() const
{
    QRect rect = caretRect(m_preeditOffset);
    const QString upToCursor = m_preedit.left(m_preeditCursor < 0 ? int(m_preedit.size()) : m_preeditCursor);
    const QByteArray utf8 = upToCursor.toUtf8();
    const size_t columns = cell::lineColumns(std::string_view(utf8.constData(), size_t(utf8.size())), m_tabWidth);
    rect.translate(qRound(double(columns) * m_cellWidth), 0);
    return rect;
}

void TextView::setText(const QString &text)
{
    const QByteArray utf8 = text.toUtf8();
    setRope(Rope(std::string_view(utf8.constData(), static_cast<size_t>(utf8.size()))));
}

void TextView::setLineStyler(LineStyler styler)
{
    m_styler = std::move(styler);
    viewport()->update();
}

void TextView::setGutterMarkProvider(GutterMarkProvider provider)
{
    m_gutterMarks = std::move(provider);
    viewport()->update();
}

void TextView::setMinimumGutterColumns(int columns)
{
    m_minGutterColumns = std::max(0, columns);
    updateScrollBars();
    viewport()->update();
}

void TextView::setTabWidth(int tabWidth)
{
    m_tabWidth = std::max(1, tabWidth);
    ++m_wrapGeneration;
    m_wrapStale = true;
    computeLongestLine();
    updateScrollBars();
    viewport()->update();
}

void TextView::computeLongestLine()
{
    m_longestLine = longestLineOf(m_rope, m_tabWidth);
}

void TextView::setLongestLine(size_t columns)
{
    if (columns == m_longestLine)
        return;
    m_longestLine = columns;
    updateScrollBars();
    viewport()->update();
}

// One pass over the text to find how wide it is, for the horizontal scroll bar.
size_t TextView::longestLineOf(const Rope &rope, int tabWidth)
{
    size_t longest = 0;
    size_t column = 0;
    rope.forEachChunk(0, rope.size(), [&](std::string_view chunk) {
        while (!chunk.empty()) {
            const size_t newline = chunk.find('\n');
            const std::string_view piece = chunk.substr(0, newline);
            column = cell::lineColumns(piece, tabWidth, column);
            if (newline == std::string_view::npos)
                break;
            longest = std::max(longest, column);
            column = 0;
            chunk.remove_prefix(newline + 1);
        }
    });
    return std::max(longest, column);
}

int TextView::gutterWidth() const
{
    const int columns = std::max(m_minGutterColumns, digitsIn(m_rope.lineCount()));
    return 2 * kGutterPadding + qCeil(columns * m_cellWidth) + foldColumnWidth();
}

int TextView::foldColumnWidth() const
{
    return m_foldColumn ? m_lineHeight : 0;
}

size_t TextView::textOriginX() const
{
    return static_cast<size_t>(gutterWidth() + kTextPadding);
}

int TextView::visibleLineCount() const
{
    return std::max(1, viewport()->height() / m_lineHeight);
}

size_t TextView::firstVisibleLine() const
{
    return lineOfRow(static_cast<size_t>(verticalScrollBar()->value()));
}

size_t TextView::lastVisibleLine() const
{
    const size_t rows = rowCount();
    const size_t row = std::min(size_t(verticalScrollBar()->value()) + size_t(visibleLineCount()) - 1, rows - 1);
    return lineOfRow(row);
}

void TextView::updateScrollBars()
{
    const std::optional<size_t> anchor = syncWrap();
    const size_t lines = rowCount();
    const int visible = visibleLineCount();
    QScrollBar *vertical = verticalScrollBar();
    vertical->setRange(0, static_cast<int>(std::min<size_t>(INT_MAX, lines > size_t(visible) ? lines - visible : 0)));
    vertical->setPageStep(visible);
    vertical->setSingleStep(1);

    if (anchor)
        vertical->setValue(int(std::min<size_t>(*anchor, INT_MAX)));

    const int textWidth = std::max(0, viewport()->width() - int(textOriginX()));
    const qreal contentWidth = (m_longestLine + 1) * m_cellWidth;
    QScrollBar *horizontal = horizontalScrollBar();
    horizontal->setRange(0, m_wrap ? 0 : std::max(0, qCeil(contentWidth) - textWidth));
    horizontal->setPageStep(textWidth);
    horizontal->setSingleStep(std::max(1, qRound(m_cellWidth)));
}

void TextView::resizeEvent(QResizeEvent *event)
{
    QAbstractScrollArea::resizeEvent(event);
    updateScrollBars();
}

bool TextView::viewportEvent(QEvent *event)
{
    return QAbstractScrollArea::viewportEvent(event);
}

void TextView::scrollToLine(size_t line)
{
    verticalScrollBar()->setValue(static_cast<int>(std::min<size_t>(rowOfLine(line), INT_MAX)));
}

// Reads at most maxBytes of a line, cut on a character boundary.
std::string TextView::readLine(size_t line, size_t maxBytes, bool *truncated) const
{
    const size_t start = m_rope.lineStart(line);
    const size_t end = m_rope.lineEnd(line);
    size_t length = end - start;
    bool cut = false;
    if (length > maxBytes) {
        length = maxBytes;
        while (length > 0 && !m_rope.isCharBoundary(start + length))
            --length;
        cut = true;
    }
    if (truncated)
        *truncated = cut;
    return m_rope.substr(start, length);
}

QPoint TextView::pointForCell(size_t line, size_t column) const
{
    size_t sub = 0;
    qreal startColumn = 0;
    if (m_wrap) {
        sub = subRowOfColumn(line, column);
        if (sub > 0)
            startColumn = double(breaksFor(line)[sub - 1].column) - double(indentFor(line));
    }
    const int x = int(textOriginX()) + qRound((double(column) - startColumn) * m_cellWidth) - horizontalScrollBar()->value();
    const int y = (int(rowOfLine(line) + sub) - verticalScrollBar()->value()) * m_lineHeight;
    return {x, y};
}

size_t TextView::offsetAt(const QPoint &point) const
{
    const size_t rows = rowCount();
    const long long row = std::floor(double(point.y()) / m_lineHeight);
    const long long wanted = static_cast<long long>(verticalScrollBar()->value()) + row;
    size_t sub = 0;
    const size_t line = lineOfRow(static_cast<size_t>(std::clamp<long long>(wanted, 0, static_cast<long long>(rows) - 1)), &sub);
    const size_t start = m_rope.lineStart(line);
    const size_t end = m_rope.lineEnd(line);

    const double x = point.x() - double(textOriginX()) + horizontalScrollBar()->value();
    if (m_wrap) {
        const RowSeg seg = segmentOf(line, sub);
        const size_t segStart = start + seg.byteStart;
        const size_t segEnd = start + seg.byteEnd;
        const double rowX = x - double(seg.indent) * m_cellWidth; // from where the text begins
        if (rowX <= 0)
            return segStart;
        const size_t column = seg.colStart + static_cast<size_t>(std::floor(rowX / m_cellWidth + 0.5));
        const std::string text = m_rope.substr(segStart, segEnd - segStart);
        size_t at = segStart + cell::byteOfColumn(text, column, m_tabWidth, seg.colStart);
        // The end of a row that goes on is the start of the next one; stay on this row.
        if (!seg.last && at >= segEnd && segEnd > segStart)
            at = m_rope.prevCharBoundary(segEnd);
        return at;
    }
    if (x <= 0)
        return start;
    // The nearest cell boundary, so a click on the right half of a character lands after it.
    const size_t column = static_cast<size_t>(std::floor(x / m_cellWidth + 0.5));
    if (column > (end - start) * size_t(std::max(2, m_tabWidth)) + 8)
        return end; // far beyond any text on this line
    return cell::offsetOfColumn(m_rope, start, end, column, m_tabWidth);
}

void TextView::paintEvent(QPaintEvent *event)
{
    QPainter painter(viewport());
    painter.setFont(font());
    const QRect dirty = event->rect();
    painter.fillRect(dirty, palette().color(QPalette::Base));
    // Hits for the lines drawn now replace the old ones. Lines outside the
    // dirty area keep theirs.
    std::erase_if(m_actionHits, [&](const ActionHit &hit) { return hit.rect.intersects(dirty); });
    std::erase_if(m_placeholderHits, [&](const PlaceholderHit &hit) { return hit.rect.intersects(dirty); });

    const size_t first = size_t(verticalScrollBar()->value());
    const size_t rows = rowCount();
    const int rowFrom = std::max(0, dirty.top() / m_lineHeight);
    const int rowTo = dirty.bottom() / m_lineHeight;
    // Walking down from the first row, so a screenful costs one search, not one per line.
    size_t sub = 0;
    size_t line = lineOfRow(first + size_t(rowFrom), &sub);
    for (int row = rowFrom; row <= rowTo; ++row) {
        if (first + size_t(row) >= rows || line >= m_rope.lineCount())
            break;
        paintLine(painter, line, segmentOf(line, sub), row * m_lineHeight, viewport()->width());
        if (sub + 1 < rowsOfLine(line)) {
            ++sub;
        } else {
            sub = 0;
            const FoldRange *fold = m_foldMap.startingAt(line);
            line = fold ? fold->last + 1 : line + 1;
        }
    }
}

void TextView::setMarkedRanges(MarkList ranges, long current)
{
    m_marks = std::move(ranges);
    m_currentMark = current;
    viewport()->update();
}

void TextView::setBracketMarks(size_t first, size_t second)
{
    if (first == m_bracketFirst && second == m_bracketSecond)
        return;
    m_bracketFirst = first;
    m_bracketSecond = second;
    viewport()->update();
}

void TextView::paintLine(QPainter &painter, size_t line, const RowSeg &seg, int y, int viewportWidth) const
{
    const QPalette &pal = palette();
    const LineStyle style = m_styler ? m_styler(line) : LineStyle();
    const int gutter = gutterWidth();
    const int scrollX = horizontalScrollBar()->value();
    // With wrap a row starts at `seg.colStart`, drawn at the left edge of the text.
    const qreal originX = double(textOriginX()) - scrollX
                          - (m_wrap ? double(seg.colStart) * m_cellWidth - double(seg.indent) * m_cellWidth : 0.0);
    const size_t firstColumn = m_wrap ? seg.colStart : static_cast<size_t>(std::max(0.0, std::floor(scrollX / m_cellWidth)));
    const size_t lastColumn = firstColumn + static_cast<size_t>((viewportWidth) / m_cellWidth) + 3;

    // Everything in the text area is clipped to it, so scrolled text never covers the gutter.
    painter.save();
    painter.setClipRect(QRect(gutter, y, viewportWidth - gutter, m_lineHeight));

    if (style.background.isValid())
        painter.fillRect(QRect(gutter, y, viewportWidth - gutter, m_lineHeight), style.background);
    const bool currentLine = m_highlightCurrentLine && m_rope.lineOfOffset(m_selections.primary().head) == line;
    if (currentLine) {
        QColor tint = pal.color(QPalette::Highlight);
        tint.setAlpha(40);
        painter.fillRect(QRect(gutter, y, viewportWidth - gutter, m_lineHeight), tint);
    }

    // From here on "line" start and end are those of this row. (Without wrap a
    // very long line scrolled to the right starts at the part that is on screen.)
    const size_t lineStart = m_rope.lineStart(line) + seg.byteStart;
    const size_t lineEnd = m_rope.lineStart(line) + seg.byteEnd;
    // Enough bytes to cover every visible cell: a cell is at least one byte.
    // (A wrapped row is short, and is read whole.)
    size_t readLength = lineEnd - lineStart;
    if (!m_wrap) {
        const size_t most = (lastColumn - seg.colStart + 4) * 4;
        if (readLength > most) {
            readLength = most;
            while (readLength > 0 && !m_rope.isCharBoundary(lineStart + readLength))
                --readLength;
        }
    }
    std::string text = m_rope.substr(lineStart, readLength);
    const size_t readSize = text.size();
    const bool textCut = readSize < lineEnd - lineStart;
    // A place between two rows belongs to the second.
    auto ownsOffset = [&](size_t p) { return p >= lineStart && (p < lineEnd || (seg.last && p == lineEnd)); };

    // Text being composed is put into the line for drawing only.
    const size_t preBytes = m_preeditUtf8.size();
    size_t prePos = 0;
    bool hasPre = false;
    if (!m_preedit.isEmpty() && ownsOffset(m_preeditOffset) && m_preeditOffset - lineStart <= readSize) {
        prePos = m_preeditOffset - lineStart;
        text.insert(prePos, m_preeditUtf8);
        hasPre = true;
    }

    // Columns of offsets on this line, for the selections and the carets.
    auto columnOf = [&](size_t offset) -> size_t {
        size_t inLine = offset - lineStart;
        if (inLine > readSize)
            return SIZE_MAX / 2; // beyond what we read, so beyond the screen
        if (hasPre && inLine > prePos)
            inLine += preBytes;
        return cell::columnOfByte(text, inLine, m_tabWidth, seg.colStart);
    };
    const size_t firstSelection = m_selections.firstEndingAtOrAfter(lineStart);

    // Search matches, under the selections
    if (m_marks && !m_marks->empty()) {
        const auto &marks = *m_marks;
        auto it = std::upper_bound(marks.begin(), marks.end(), lineStart,
                                   [](size_t value, const ByteRange &r) { return value < r.end; });
        for (; it != marks.end() && it->start < lineEnd; ++it) {
            const size_t startColumn = it->start <= lineStart ? seg.colStart : columnOf(it->start);
            const size_t endColumn = it->end >= lineEnd ? columnOf(lineEnd) : columnOf(it->end);
            if (endColumn <= startColumn)
                continue;
            const double left = originX + double(startColumn) * m_cellWidth;
            const double right = endColumn > lastColumn + 8 ? double(viewportWidth)
                                                            : originX + double(endColumn) * m_cellWidth;
            const bool current = long(it - marks.begin()) == m_currentMark;
            QColor color = current ? QColor(255, 140, 0, 150) : QColor(255, 200, 0, 80);
            painter.fillRect(QRectF(left, y, right - left, m_lineHeight), color);
        }
    }

    // A bracket and its partner
    if (m_bracketFirst != SIZE_MAX) {
        const bool matched = m_bracketSecond != SIZE_MAX;
        for (const size_t offset : {m_bracketFirst, m_bracketSecond}) {
            if (offset == SIZE_MAX || offset < lineStart || offset >= lineEnd)
                continue;
            const size_t startColumn = columnOf(offset);
            const size_t endColumn = columnOf(offset + 1);
            if (endColumn <= startColumn || startColumn >= lastColumn + 1)
                continue;
            const QRectF cellRect(originX + double(startColumn) * m_cellWidth, y, double(endColumn - startColumn) * m_cellWidth,
                                  m_lineHeight);
            if (matched) {
                QColor fill = pal.color(QPalette::Highlight);
                fill.setAlpha(70);
                painter.fillRect(cellRect, fill);
                QColor edge = pal.color(QPalette::Text);
                edge.setAlpha(130);
                painter.setPen(edge);
                painter.drawRect(cellRect.adjusted(0.5, 0.5, -0.5, -0.5));
            } else {
                painter.fillRect(cellRect, QColor(255, 60, 60, 120));
            }
        }
    }

    // Selections
    for (size_t index = firstSelection; index < m_selections.size(); ++index) {
        const Selection &sel = m_selections[index];
        if (sel.start() > lineEnd)
            break;
        if (sel.empty() || sel.end() <= lineStart)
            continue;
        const size_t startColumn = sel.start() <= lineStart ? seg.colStart : columnOf(sel.start());
        // A selection that runs past the end of the line includes its newline,
        // drawn as one extra cell.
        size_t endColumn;
        if (sel.end() > lineEnd && seg.last)
            endColumn = (textCut ? SIZE_MAX / 2 : cell::lineColumns(text, m_tabWidth, seg.colStart)) + 1;
        else if (sel.end() > lineEnd) // the row goes on: the selection to its edge
            endColumn = columnOf(lineEnd);
        else
            endColumn = columnOf(sel.end());
        if (endColumn > startColumn) {
            const double left = originX + double(startColumn) * m_cellWidth;
            const double right = endColumn > lastColumn + 8 ? double(viewportWidth)
                                                            : originX + double(endColumn) * m_cellWidth;
            QColor color = pal.color(QPalette::Highlight);
            color.setAlpha(110);
            painter.fillRect(QRectF(left, y, right - left, m_lineHeight), color);
        }
    }

    // Backgrounds of the parts of the composed text that have one.
    auto preeditColumn = [&](int unit) {
        const QByteArray head = m_preedit.left(unit).toUtf8();
        return cell::columnOfByte(text, prePos + size_t(head.size()), m_tabWidth, seg.colStart);
    };
    if (hasPre) {
        for (const PreeditFormat &f : m_preeditFormats) {
            if (!f.background.isValid() || f.length <= 0)
                continue;
            const double left = originX + double(preeditColumn(f.start)) * m_cellWidth;
            const double right = originX + double(preeditColumn(f.start + f.length)) * m_cellWidth;
            painter.fillRect(QRectF(left, y, right - left, m_lineHeight), f.background);
        }
    }

    // Text, drawn in runs of ordinary characters. A run starts at its own cell,
    // so glyph widths that are not exactly one cell cannot add up to a drift.
    // A run has one color: it ends where a colored span starts or ends.
    std::vector<ColorSpan> colors;
    if (m_spanProvider)
        m_spanProvider(lineStart, lineEnd, colors);
    size_t nextColor = 0;
    // The document offset of a byte of the line as drawn, or none inside the composed text.
    auto documentOffset = [&](size_t index) -> size_t {
        if (!hasPre || index < prePos)
            return lineStart + index;
        if (index < prePos + preBytes)
            return SIZE_MAX;
        return lineStart + index - preBytes;
    };
    struct RunStyle {
        QColor color;
        bool italic = false;
        bool bold = false;
        bool operator==(const RunStyle &o) const { return color == o.color && italic == o.italic && bold == o.bold; }
    };
    const QColor lineColor = style.foreground.isValid() ? style.foreground : pal.color(QPalette::Text);
    auto styleAt = [&](size_t index) {
        RunStyle result{lineColor, false, style.bold};
        const size_t offset = documentOffset(index);
        if (offset == SIZE_MAX)
            return result;
        while (nextColor < colors.size() && colors[nextColor].end <= offset)
            ++nextColor;
        if (nextColor < colors.size() && colors[nextColor].start <= offset) {
            const ColorSpan &span = colors[nextColor];
            result.color = span.color.isValid() ? span.color : lineColor;
            result.italic = span.italic;
            result.bold = result.bold || span.bold;
        }
        return result;
    };
    QFont drawFont = font();
    auto applyStyle = [&](const RunStyle &runStyle) {
        drawFont.setBold(runStyle.bold);
        drawFont.setItalic(runStyle.italic);
        painter.setFont(drawFont);
        painter.setPen(runStyle.color);
    };

    const double baseline = y + m_ascent;
    QString run;
    size_t runColumn = 0;
    RunStyle runStyle;
    auto flush = [&] {
        if (!run.isEmpty()) {
            applyStyle(runStyle);
            painter.drawText(QPointF(originX + double(runColumn) * m_cellWidth, baseline), run);
        }
        run.clear();
    };

    size_t column = seg.colStart;
    for (size_t i = 0; i < text.size();) {
        const size_t charIndex = i;
        const cell::Decoded d = cell::decode(text, i);
        i += d.length;
        if (d.codePoint == '\t') {
            flush();
            column += cell::advance('\t', column, m_tabWidth);
            continue;
        }
        const int cells = cell::width(d.codePoint);
        if (cells == 0) {
            if (!run.isEmpty()) // a combining mark belongs to the character before it
                appendCodePoint(run, d.codePoint);
            continue;
        }
        if (column + size_t(cells) <= firstColumn) {
            column += size_t(cells);
            continue;
        }
        if (column >= lastColumn)
            break;
        const RunStyle here = styleAt(charIndex);
        if (cells == 2) {
            flush();
            QString wide;
            appendCodePoint(wide, d.codePoint);
            applyStyle(here);
            painter.drawText(QPointF(originX + double(column) * m_cellWidth, baseline), wide);
        } else {
            if (!run.isEmpty() && !(here == runStyle))
                flush();
            if (run.isEmpty()) {
                runColumn = column;
                runStyle = here;
            }
            appendCodePoint(run, cell::displayCharacter(d.codePoint));
        }
        column += size_t(cells);
    }
    flush();
    applyStyle(RunStyle{lineColor, false, style.bold}); // what the rest of painting expects

    // The label that stands for the lines a fold hides.
    if (const FoldRange *fold = m_foldMap.startingAt(line); fold && seg.last && !textCut && column < lastColumn) {
        QString closer = QString::fromUtf8(readLine(fold->last, 24).c_str()).trimmed();
        const bool closing = closer.size() <= 3 && !closer.isEmpty() &&
                             (closer.startsWith(QLatin1Char('}')) || closer.startsWith(QLatin1Char(')')) ||
                              closer.startsWith(QLatin1Char(']')) || closer == QLatin1String("*/"));
        const QString label = closing ? QStringLiteral("\u2026") + closer : QStringLiteral("\u2026");
        const size_t cells = size_t(label.size()) + 2;
        const QRectF box(originX + double(column + 1) * m_cellWidth, y + 2, double(cells) * m_cellWidth, m_lineHeight - 4);
        QColor fill = pal.color(QPalette::Text);
        fill.setAlpha(28);
        painter.setPen(Qt::NoPen);
        painter.setBrush(fill);
        painter.drawRoundedRect(box, 3, 3);
        painter.setPen(pal.color(QPalette::PlaceholderText));
        painter.setFont(font());
        painter.drawText(QPointF(box.left() + m_cellWidth, baseline), label);
        m_placeholderHits.push_back({box.toAlignedRect().intersected(QRect(gutter, y, viewportWidth - gutter, m_lineHeight)), line});
    }

    // Underlines of the composed text, and its own caret.
    if (hasPre) {
        painter.setPen(QPen(pal.color(QPalette::Text), 1));
        const double underlineY = y + m_ascent + 2;
        auto underline = [&](int from, int to) {
            const double left = originX + double(preeditColumn(from)) * m_cellWidth;
            const double right = originX + double(preeditColumn(to)) * m_cellWidth;
            painter.drawLine(QPointF(left, underlineY), QPointF(right, underlineY));
        };
        if (m_preeditFormats.empty()) {
            underline(0, int(m_preedit.size()));
        } else {
            for (const PreeditFormat &f : m_preeditFormats) {
                if (f.underline && f.length > 0)
                    underline(f.start, f.start + f.length);
            }
        }
        if (m_caretVisible && hasFocus() && m_preeditCursor >= 0) {
            painter.fillRect(QRectF(originX + double(preeditColumn(m_preeditCursor)) * m_cellWidth, y, 2, m_lineHeight),
                             pal.color(QPalette::Text));
        }
    }

    // Carets, over the text.
    if (m_caretVisible && hasFocus()) {
        for (size_t index = firstSelection; index < m_selections.size(); ++index) {
            const Selection &sel = m_selections[index];
            if (sel.start() > lineEnd)
                break;
            if (!ownsOffset(sel.head))
                continue;
            if (hasPre && sel.head == m_preeditOffset)
                continue; // the composed text has the caret
            const size_t column = columnOf(sel.head);
            if (column > lastColumn + 8)
                continue;
            painter.fillRect(QRectF(originX + double(column) * m_cellWidth, y, 2, m_lineHeight),
                             pal.color(QPalette::Text));
        }
    }
    painter.restore();

    // Gutter
    QColor gutterColor = pal.color(QPalette::Window);
    painter.fillRect(QRect(0, y, gutter, m_lineHeight), gutterColor);
    if (style.background.isValid()) {
        QColor tint = style.background;
        tint.setAlpha(std::min(255, tint.alpha() * 2 / 3));
        painter.fillRect(QRect(0, y, gutter, m_lineHeight), tint);
    }
    painter.setFont(font());
    painter.setPen(pal.color(currentLine ? QPalette::Text : QPalette::PlaceholderText));
    if (seg.first) {
        const QString number = style.gutter ? *style.gutter : QString::number(line + 1);
        painter.drawText(QRect(0, y, gutter - kGutterPadding - foldColumnWidth(), m_lineHeight),
                         Qt::AlignRight | Qt::AlignVCenter, number);
    }

    if (m_foldColumn && seg.first) {
        const bool folded = m_foldMap.startingAt(line) != nullptr;
        if (folded || foldableAt(line)) {
            const double size = std::max(4, m_lineHeight / 3);
            const double cx = gutter - foldColumnWidth() / 2.0;
            const double cy = y + m_lineHeight / 2.0;
            painter.setPen(Qt::NoPen);
            painter.setBrush(pal.color(folded ? QPalette::Text : QPalette::PlaceholderText));
            painter.setRenderHint(QPainter::Antialiasing, true);
            if (folded) { // pointing right
                const QPointF points[3] = {QPointF(cx - size / 2, cy - size), QPointF(cx + size / 2 + 1, cy),
                                           QPointF(cx - size / 2, cy + size)};
                painter.drawPolygon(points, 3);
            } else { // pointing down
                const QPointF points[3] = {QPointF(cx - size, cy - size / 2), QPointF(cx + size, cy - size / 2),
                                           QPointF(cx, cy + size / 2 + 1)};
                painter.drawPolygon(points, 3);
            }
            painter.setRenderHint(QPainter::Antialiasing, false);
        }
    }

    if (m_gutterMarks) {
        const GutterMark mark = m_gutterMarks(line);
        if (mark.bar.isValid())
            painter.fillRect(QRect(0, y, kMarkWidth, m_lineHeight), mark.bar);
        if ((mark.deletedAbove && seg.first) || (mark.deletedBelow && seg.last)) {
            const QColor color = mark.deletedColor.isValid() ? mark.deletedColor : QColor(0xe5, 0x39, 0x35);
            const int size = std::clamp(m_lineHeight / 4, 3, 6);
            painter.setPen(Qt::NoPen);
            painter.setBrush(color);
            painter.setRenderHint(QPainter::Antialiasing, false);
            if (mark.deletedAbove && seg.first) { // pointing right, at the boundary
                const QPoint points[3] = {{0, y}, {size + 1, y + size / 2}, {0, y + size + 1}};
                painter.drawPolygon(points, 3);
            }
            if (mark.deletedBelow && seg.last) {
                const int bottom = y + m_lineHeight;
                const QPoint points[3] = {{0, bottom}, {size + 1, bottom - size / 2 - 1}, {0, bottom - size - 2}};
                painter.drawPolygon(points, 3);
            }
        }
    }

    // Action labels, right-aligned, drawn over the text.
    if (!style.actions.isEmpty() && seg.first) {
        const QFontMetricsF metrics(font());
        constexpr int kPad = 8;
        constexpr int kGap = 4;
        int right = viewportWidth - kGap;
        QFont linkFont = font();
        linkFont.setUnderline(true);
        painter.setFont(linkFont);
        for (int i = int(style.actions.size()) - 1; i >= 0; --i) {
            const int width = qCeil(metrics.horizontalAdvance(style.actions[i])) + 2 * kPad;
            const QRect rect(right - width, y + 1, width, m_lineHeight - 2);
            painter.fillRect(rect, pal.color(QPalette::Base));
            QColor tint = pal.color(QPalette::Highlight);
            tint.setAlpha(40);
            painter.fillRect(rect, tint);
            painter.setPen(pal.color(QPalette::Highlight));
            painter.drawText(rect, Qt::AlignCenter, style.actions[i]);
            m_actionHits.push_back({rect, line, i});
            right -= width + kGap;
        }
        painter.setFont(font());
    }
}

bool TextView::actionAt(const QPoint &point, size_t *line, int *index) const
{
    for (const ActionHit &hit : m_actionHits) {
        if (hit.rect.contains(point)) {
            if (line)
                *line = hit.line;
            if (index)
                *index = hit.index;
            return true;
        }
    }
    return false;
}

QRect TextView::actionRect(size_t line, int index) const
{
    for (const ActionHit &hit : m_actionHits) {
        if (hit.line == line && hit.index == index)
            return hit.rect;
    }
    return {};
}

// Soft wrap ------------------------------------------------------------------------

size_t TextView::rowOfLine(size_t line) const
{
    if (!m_wrap)
        return m_foldMap.displayOfLine(line);
    if (const FoldRange *fold = m_foldMap.hiddenBy(line))
        line = fold->header;
    return m_rows.firstRow(std::min(line, m_rows.lines() ? m_rows.lines() - 1 : 0));
}

size_t TextView::lineOfRow(size_t row, size_t *sub) const
{
    if (!m_wrap) {
        if (sub)
            *sub = 0;
        return m_foldMap.lineOfDisplay(row);
    }
    return m_rows.lineOfRow(row, sub);
}

size_t TextView::rowCount() const
{
    return m_wrap ? m_rows.rows() : m_foldMap.displayCount(m_rope.lineCount());
}

size_t TextView::wrapColumnsNow() const
{
    const int textWidth = std::max(0, viewport()->width() - int(textOriginX()));
    const int cells = int(double(textWidth) / m_cellWidth) - 1; // one cell for a caret at the end
    return size_t(std::max(8, cells));
}

// How many rows a line takes in `rope`.
uint32_t TextView::rowsForLine(const Rope &rope, size_t line) const
{
    const size_t start = rope.lineStart(line);
    const size_t length = rope.lineEnd(line) - start;
    // A character takes at most max(2, tab width) cells per byte.
    if (length * size_t(std::max(2, m_tabWidth)) <= m_wrapColumns)
        return 1;
    return uint32_t(std::min<size_t>(UINT32_MAX, wrap::rowCount(rope.substr(start, length), m_wrapColumns, m_tabWidth)));
}

void TextView::recountAll()
{
    const size_t lines = m_rope.lineCount();
    std::vector<uint32_t> counts(lines);
    for (size_t line = 0; line < lines; ++line)
        counts[line] = rowsForLine(m_rope, line);
    m_rows.assign(std::move(counts));
    m_rows.setHidden(m_foldMap.folds());
    m_wrapStale = false;
}

// Brings the rows up to date with the width and the text. When the width changed
// it returns the row to scroll to, so the same text stays at the top.
std::optional<size_t> TextView::syncWrap()
{
    if (!m_wrap)
        return std::nullopt;
    const size_t columns = wrapColumnsNow();
    const bool widthChanged = columns != m_wrapColumns;
    if (!widthChanged && !m_wrapStale && m_rows.lines() == m_rope.lineCount())
        return std::nullopt;
    std::optional<size_t> anchor;
    size_t topLine = 0;
    size_t topSub = 0;
    const bool keepTop = widthChanged && !m_wrapStale && m_rows.lines() == m_rope.lineCount() && m_rows.lines() > 0;
    if (keepTop)
        topLine = m_rows.lineOfRow(size_t(std::max(0, verticalScrollBar()->value())), &topSub);
    m_wrapColumns = columns;
    ++m_wrapGeneration;
    recountAll();
    if (keepTop)
        anchor = m_rows.firstRow(topLine) + std::min<size_t>(topSub, m_rows.wrapCount(topLine) - 1);
    return anchor;
}

bool TextView::setWordWrap(bool on)
{
    if (on == m_wrap)
        return true;
    if (on && !wrapAllowed())
        return false;
    const bool consistent = !m_wrap || (m_rows.lines() == m_rope.lineCount() && !m_wrapStale);
    const size_t top = consistent ? firstVisibleLine() : 0;
    m_wrap = on;
    m_wrapStale = true;
    m_wrapColumns = 0;
    ++m_wrapGeneration;
    verticalScrollBar()->setValue(0); // the range changes; the top line is put back below
    horizontalScrollBar()->setValue(0);
    setVerticalScrollBarPolicy(on ? Qt::ScrollBarAlwaysOn : Qt::ScrollBarAsNeeded);
    setHorizontalScrollBarPolicy(on ? Qt::ScrollBarAlwaysOff : Qt::ScrollBarAsNeeded);
    updateScrollBars();
    scrollToLine(top);
    viewport()->update();
    emit wordWrapChanged(on);
    return true;
}

const std::vector<wrap::Break> &TextView::breaksFor(size_t line) const
{
    for (const CachedBreaks &entry : m_breakCache) {
        if (entry.valid && entry.generation == m_wrapGeneration && entry.line == line)
            return entry.breaks;
    }
    CachedBreaks &slot = m_breakCache[m_breakCacheNext];
    m_breakCacheNext = (m_breakCacheNext + 1) % m_breakCache.size();
    const size_t start = m_rope.lineStart(line);
    const std::string text = m_rope.substr(start, m_rope.lineEnd(line) - start);
    slot.breaks = wrap::breaksOf(text, m_wrapColumns, m_tabWidth);
    slot.indent = wrap::indentOf(text, m_wrapColumns, m_tabWidth);
    slot.generation = m_wrapGeneration;
    slot.line = line;
    slot.valid = true;
    return slot.breaks;
}

size_t TextView::indentFor(size_t line) const
{
    breaksFor(line); // makes sure the line is in the cache
    for (const CachedBreaks &entry : m_breakCache) {
        if (entry.valid && entry.generation == m_wrapGeneration && entry.line == line)
            return entry.indent;
    }
    return 0;
}

TextView::RowSeg TextView::segmentOf(size_t line, size_t sub) const
{
    RowSeg seg;
    seg.byteEnd = m_rope.lineEnd(line) - m_rope.lineStart(line);
    seg.colEnd = SIZE_MAX;
    if (!m_wrap) {
        // A long line scrolled to the right: start at what is on screen, so
        // painting does not copy and decode everything to its left.
        const int scrollX = horizontalScrollBar()->value();
        if (seg.byteEnd > kLongLineBytes && scrollX > 0) {
            const size_t start = m_rope.lineStart(line);
            const size_t firstColumn = static_cast<size_t>(std::floor(scrollX / m_cellWidth));
            const size_t at = cell::offsetOfColumn(m_rope, start, start + seg.byteEnd, firstColumn, m_tabWidth);
            seg.byteStart = at - start;
            seg.colStart = cell::columnOfOffset(m_rope, start, at, m_tabWidth);
        }
        return seg;
    }
    // A line that fits (the common case) needs no breaks.
    if (line >= m_rows.lines() || m_rows.wrapCount(line) <= 1)
        return seg;
    const std::vector<wrap::Break> &breaks = breaksFor(line);
    sub = std::min(sub, breaks.size());
    if (sub > 0) {
        seg.byteStart = breaks[sub - 1].byte;
        seg.colStart = breaks[sub - 1].column;
        seg.indent = indentFor(line);
        seg.first = false;
    }
    if (sub < breaks.size()) {
        seg.byteEnd = breaks[sub].byte;
        seg.colEnd = breaks[sub].column;
        seg.last = false;
    }
    return seg;
}

size_t TextView::subRowOfColumn(size_t line, size_t column) const
{
    if (!m_wrap || line >= m_rows.lines() || m_rows.wrapCount(line) <= 1)
        return 0;
    const std::vector<wrap::Break> &breaks = breaksFor(line);
    size_t sub = 0;
    while (sub < breaks.size() && breaks[sub].column <= column)
        ++sub;
    return sub;
}

void TextView::wrapForEdit(const Rope &after, size_t offset, size_t newLength, long lineDelta)
{
    if (!m_wrap)
        return;
    ++m_wrapGeneration;
    if (m_wrapStale)
        return;
    const size_t line = after.lineOfOffset(std::min(offset, after.size()));
    const size_t lastLine = after.lineOfOffset(std::min(offset + newLength, after.size()));
    const size_t newSpan = lastLine - line + 1;
    const long oldSpan = long(newSpan) - lineDelta;
    if (oldSpan < 1 || line + size_t(oldSpan) > m_rows.lines()) {
        m_wrapStale = true; // not what we expected: count everything again
        return;
    }
    std::vector<uint32_t> counts;
    counts.reserve(newSpan);
    for (size_t l = line; l <= lastLine; ++l)
        counts.push_back(rowsForLine(after, l));
    m_rows.replace(line, size_t(oldSpan), counts);
}

TextView::RowSpan TextView::rowAround(size_t offset, long rows, bool *moved) const
{
    offset = std::min(offset, m_rope.size());
    const size_t line = m_rope.lineOfOffset(offset);
    const size_t total = rowCount();
    size_t sub = 0;
    if (m_wrap) {
        const size_t start = m_rope.lineStart(line);
        sub = subRowOfColumn(line, cell::columnOfOffset(m_rope, start, offset, m_tabWidth));
    }
    const long current = long(rowOfLine(line) + sub);
    const long target = std::clamp(current + rows, 0L, long(total) - 1);
    if (moved)
        *moved = target != current;
    size_t targetSub = 0;
    const size_t targetLine = lineOfRow(size_t(target), &targetSub);
    const size_t start = m_rope.lineStart(targetLine);
    const RowSeg seg = segmentOf(targetLine, targetSub);
    RowSpan span;
    span.start = start + seg.byteStart;
    span.startColumn = seg.colStart;
    span.indent = seg.indent;
    span.end = seg.last ? m_rope.lineEnd(targetLine) : m_rope.prevCharBoundary(start + seg.byteEnd);
    span.end = std::max(span.end, span.start);
    return span;
}

// Folding ------------------------------------------------------------------------

void TextView::setFoldingEnabled(bool on)
{
    if (m_foldColumn == on)
        return;
    m_foldColumn = on;
    updateScrollBars();
    viewport()->update();
}

const FoldRange *TextView::foldableAt(size_t line) const
{
    const auto it = std::lower_bound(m_foldable.begin(), m_foldable.end(), line,
                                     [](const FoldRange &f, size_t l) { return f.header < l; });
    return it != m_foldable.end() && it->header == line ? &*it : nullptr;
}

// Applies m_collapsed: clamps it to the text, and rebuilds the line mapping.
void TextView::rebuildFolds()
{
    const size_t lines = m_rope.lineCount();
    std::erase_if(m_collapsed, [&](FoldRange &f) {
        if (f.header >= lines)
            return true;
        f.last = std::min(f.last, lines - 1);
        return f.last <= f.header;
    });
    m_foldMap.set(m_collapsed);
    if (m_wrap && m_rows.lines() == lines)
        m_rows.setHidden(m_foldMap.folds());
}

// After the folds changed by the user's doing: the scroll range, the screen,
// and carets that ended up on hidden lines.
void TextView::foldsWereChanged()
{
    rebuildFolds();
    // Keep the same first line on screen if it is still there.
    updateScrollBars();
    pullSelectionsOutOfFolds();
    viewport()->update();
    emit foldsChanged();
}

void TextView::setFoldRanges(std::vector<FoldRange> ranges)
{
    std::sort(ranges.begin(), ranges.end(), [](const FoldRange &a, const FoldRange &b) {
        return a.header != b.header ? a.header < b.header : a.last > b.last;
    });
    ranges.erase(std::unique(ranges.begin(), ranges.end(),
                             [](const FoldRange &a, const FoldRange &b) { return a.header == b.header; }),
                 ranges.end());
    m_foldable = std::move(ranges);
    const std::vector<FoldRange> before = m_collapsed;
    std::erase_if(m_collapsed, [&](FoldRange &f) {
        const FoldRange *range = foldableAt(f.header);
        if (!range)
            return true;
        f.last = range->last;
        return false;
    });
    const FoldMap previous = m_foldMap;
    rebuildFolds();
    if (m_collapsed != before || previous.folds() != m_foldMap.folds()) {
        updateScrollBars();
        pullSelectionsOutOfFolds();
        emit foldsChanged();
    }
    viewport()->update();
}

bool TextView::foldAt(size_t line)
{
    // The innermost range around the line that is not folded yet.
    auto it = std::upper_bound(m_foldable.begin(), m_foldable.end(), line,
                               [](size_t l, const FoldRange &f) { return l < f.header; });
    while (it != m_foldable.begin()) {
        --it;
        if (it->last < line || it->last <= it->header)
            continue;
        const bool already = std::any_of(m_collapsed.begin(), m_collapsed.end(),
                                         [&](const FoldRange &c) { return c.header == it->header; });
        if (already)
            continue;
        m_collapsed.push_back(*it);
        foldsWereChanged();
        return true;
    }
    return false;
}

bool TextView::unfoldAt(size_t line)
{
    // The fold that hides the line, else the one that starts on it.
    const FoldRange *fold = m_foldMap.hiddenBy(line);
    if (!fold)
        fold = m_foldMap.startingAt(line);
    if (!fold)
        return false;
    const size_t header = fold->header;
    std::erase_if(m_collapsed, [&](const FoldRange &c) { return c.header == header; });
    foldsWereChanged();
    return true;
}

bool TextView::toggleFold(size_t headerLine)
{
    if (isFolded(headerLine))
        return unfoldAt(headerLine);
    const FoldRange *range = foldableAt(headerLine);
    if (!range || range->last <= range->header)
        return false;
    m_collapsed.push_back(*range);
    foldsWereChanged();
    return true;
}

void TextView::foldAll()
{
    m_collapsed.clear();
    for (const FoldRange &range : m_foldable) {
        if (range.last > range.header)
            m_collapsed.push_back(range);
    }
    foldsWereChanged();
}

void TextView::unfoldAll()
{
    if (m_collapsed.empty())
        return;
    m_collapsed.clear();
    foldsWereChanged();
}

// A caret on a hidden line cannot be seen: open the folds around it.
void TextView::revealSelections()
{
    if (m_foldMap.empty())
        return;
    bool changed = false;
    for (const Selection &s : m_selections.items()) {
        const size_t line = m_rope.lineOfOffset(std::min(s.head, m_rope.size()));
        while (const FoldRange *fold = m_foldMap.hiddenBy(line)) {
            const size_t header = fold->header;
            std::erase_if(m_collapsed, [&](const FoldRange &c) { return c.header == header; });
            m_foldMap.set(m_collapsed);
            changed = true;
        }
    }
    if (changed) {
        rebuildFolds();
        updateScrollBars();
        emit foldsChanged();
    }
}

// Folding hides what a caret is in: it goes to the end of the header instead.
void TextView::pullSelectionsOutOfFolds()
{
    if (m_foldMap.empty())
        return;
    std::vector<Selection> items = m_selections.items();
    bool changed = false;
    for (Selection &s : items) {
        const size_t line = m_rope.lineOfOffset(std::min(s.head, m_rope.size()));
        if (const FoldRange *fold = m_foldMap.hiddenBy(line)) {
            s.head = m_rope.lineEnd(fold->header);
            if (s.anchor != s.head && m_foldMap.isHidden(m_rope.lineOfOffset(std::min(s.anchor, m_rope.size()))))
                s.anchor = s.head;
            s.goalColumn = std::nullopt;
            changed = true;
        }
    }
    if (changed) {
        m_selections = SelectionSet(std::move(items), m_selections.primaryIndex());
        emit selectionChanged();
    }
}

bool TextView::placeholderAt(const QPoint &point, size_t *line) const
{
    for (const PlaceholderHit &hit : m_placeholderHits) {
        if (hit.rect.contains(point)) {
            if (line)
                *line = hit.line;
            return true;
        }
    }
    return false;
}

bool TextView::foldArrowAt(const QPoint &point, size_t *line) const
{
    if (!m_foldColumn || point.x() >= gutterWidth() || point.x() < gutterWidth() - foldColumnWidth())
        return false;
    const long long row = std::floor(double(point.y()) / m_lineHeight);
    const size_t rowIndex = size_t(verticalScrollBar()->value()) + size_t(std::max(0LL, row));
    if (point.y() < 0 || rowIndex >= rowCount())
        return false;
    size_t sub = 0;
    const size_t at = lineOfRow(rowIndex, &sub);
    if (sub != 0 || (!isFolded(at) && !foldableAt(at)))
        return false;
    if (line)
        *line = at;
    return true;
}

// Moves what folds remember along with an edit that added or removed lines.
void TextView::adjustFoldsForEdit(size_t line, long delta)
{
    if (delta == 0 && m_collapsed.empty())
        return;
    // Lines [line + 1, line - delta] are gone when delta < 0.
    const size_t gone = delta < 0 ? line + size_t(-delta) : line;
    auto shift = [&](size_t value) { return size_t(long(value) + delta); };
    bool foldsChangedByEdit = false;
    std::erase_if(m_collapsed, [&](FoldRange &f) {
        if (line < f.header) {
            if (delta < 0 && f.header <= gone)
                return foldsChangedByEdit = true;
            f.header = shift(f.header);
            f.last = shift(f.last);
            return false;
        }
        if (line == f.header && delta == 0)
            return false;
        if (line <= f.last) // inside it, or a line break in its header: open it
            return foldsChangedByEdit = true;
        return false;
    });
    std::erase_if(m_foldable, [&](FoldRange &f) {
        if (line < f.header) {
            if (delta < 0 && f.header <= gone)
                return true;
            f.header = shift(f.header);
            f.last = shift(f.last);
            return false;
        }
        if (line <= f.last) {
            if (delta < 0 && f.last <= gone)
                f.last = f.header; // the end was removed: gone, the next parse brings it back
            else
                f.last = shift(f.last);
            return f.last <= f.header;
        }
        return false;
    });
    if (foldsChangedByEdit)
        emit foldsChanged();
}

// Selection ------------------------------------------------------------------

QString TextView::selectedText() const
{
    QString text;
    bool first = true;
    for (const Selection &s : m_selections.items()) {
        if (s.empty())
            continue;
        const std::string bytes = m_rope.substr(s.start(), s.end() - s.start());
        if (!first)
            text += QLatin1Char('\n');
        first = false;
        text += QString::fromUtf8(bytes.data(), static_cast<qsizetype>(bytes.size()));
    }
    return text;
}

// Sets the selection the mouse is working on. Normally it is the only one; during an
// Alt+drag it is added to the ones that were there when the drag began.
void TextView::setSelection(size_t anchor, size_t cursor)
{
    if (m_additive) {
        SelectionSet next = m_baseSelections;
        next.add({anchor, cursor, std::nullopt}, true);
        setSelections(next);
        return;
    }
    setSelections(SelectionSet(Selection{anchor, cursor, std::nullopt}));
}

void TextView::select(size_t start, size_t end)
{
    const size_t size = m_rope.size();
    start = std::min(start, size);
    end = std::min(end, size);
    // Never start or end inside a character.
    while (start > 0 && !m_rope.isCharBoundary(start))
        --start;
    while (end > 0 && !m_rope.isCharBoundary(end))
        --end;
    setSelection(start, end);
}

void TextView::selectAll()
{
    setSelection(0, m_rope.size());
}

void TextView::clearSelection()
{
    const size_t head = m_selections.primary().head;
    setSelection(head, head);
}

void TextView::copy() const
{
    if (!hasSelection())
        return;
    QApplication::clipboard()->setText(selectedText());
}

void TextView::selectLineAt(size_t offset)
{
    const size_t line = m_rope.lineOfOffset(offset);
    const size_t start = m_rope.lineStart(line);
    // The newline is part of the selection, so copying a line copies its end too.
    const FoldRange *fold = m_foldMap.startingAt(line);
    const size_t last = fold ? fold->last : line; // a folded block is one line to the eye
    const size_t end = last + 1 < m_rope.lineCount() ? m_rope.lineStart(last + 1) : m_rope.lineEnd(last);
    setSelection(start, end);
}

void TextView::selectWordAt(size_t offset)
{
    const size_t line = m_rope.lineOfOffset(offset);
    const size_t start = m_rope.lineStart(line);
    const std::string text = m_rope.substr(start, m_rope.lineEnd(line) - start);
    if (text.empty()) {
        setSelection(offset, offset);
        return;
    }

    struct Piece {
        size_t begin;
        size_t end;
        int kind; // 0 space, 1 word, 2 other
    };
    std::vector<Piece> pieces;
    for (size_t i = 0; i < text.size();) {
        const cell::Decoded d = cell::decode(text, i);
        int kind = 2;
        if (d.codePoint == ' ' || d.codePoint == '\t')
            kind = 0;
        else if (d.codePoint == '_' || QChar::isLetterOrNumber(d.codePoint))
            kind = 1;
        pieces.push_back({i, i + d.length, kind});
        i += d.length;
    }

    const size_t at = offset - start;
    size_t index = 0;
    while (index + 1 < pieces.size() && pieces[index].end <= at)
        ++index;
    if (at >= text.size() && !pieces.empty()) // at the end of the line: the last character
        index = pieces.size() - 1;

    size_t from = index;
    size_t to = index;
    while (from > 0 && pieces[from - 1].kind == pieces[index].kind)
        --from;
    while (to + 1 < pieces.size() && pieces[to + 1].kind == pieces[index].kind)
        ++to;
    setSelection(start + pieces[from].begin, start + pieces[to].end);
}

// Mouse and keyboard ------------------------------------------------------------

void TextView::mousePressEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton) {
        QAbstractScrollArea::mousePressEvent(event);
        return;
    }
    setFocus(Qt::MouseFocusReason);
    size_t actionLine = 0;
    int actionIndex = 0;
    if (actionAt(event->pos(), &actionLine, &actionIndex)) {
        emit lineActionTriggered(actionLine, actionIndex);
        event->accept();
        return;
    }
    size_t foldLine = 0;
    if (placeholderAt(event->pos(), &foldLine)) {
        unfoldAt(foldLine);
        event->accept();
        return;
    }
    if (foldArrowAt(event->pos(), &foldLine)) {
        toggleFold(foldLine);
        event->accept();
        return;
    }
    m_lastMouse = event->pos();
    const size_t offset = offsetAt(event->pos());

    const bool tripleClick = m_doubleClickTimer.isValid()
        && m_doubleClickTimer.elapsed() < QApplication::doubleClickInterval()
        && (event->pos() - m_doubleClickPoint).manhattanLength() < 6;
    m_doubleClickTimer.invalidate();

    m_dragging = true;
    m_selectingLines = false;
    m_additive = m_multiCursorMouse && (event->modifiers() & Qt::AltModifier) && event->pos().x() >= gutterWidth();
    if (m_additive) {
        m_baseSelections = m_selections;
        setSelection(offset, offset);
    } else if (tripleClick || event->pos().x() < gutterWidth()) {
        m_selectingLines = true;
        selectLineAt(offset);
    } else if (event->modifiers() & Qt::ShiftModifier) {
        setSelection(anchorOffset(), offset);
    } else {
        setSelection(offset, offset);
    }
    event->accept();
}

void TextView::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton) {
        QAbstractScrollArea::mouseDoubleClickEvent(event);
        return;
    }
    m_lastMouse = event->pos();
    m_dragging = true;
    m_selectingLines = false;
    selectWordAt(offsetAt(event->pos()));
    m_doubleClickTimer.start();
    m_doubleClickPoint = event->pos();
    event->accept();
}

void TextView::extendSelectionTo(const QPoint &point)
{
    const size_t offset = offsetAt(point);
    if (m_selectingLines) {
        // Keep whole lines: grow from the line that was first selected.
        const size_t anchorLine = m_rope.lineOfOffset(m_selections.primary().start());
        const size_t line = m_rope.lineOfOffset(offset);
        const size_t from = std::min(anchorLine, line);
        const size_t to = std::max(anchorLine, line);
        const size_t start = m_rope.lineStart(from);
        const size_t end = to + 1 < m_rope.lineCount() ? m_rope.lineStart(to + 1) : m_rope.lineEnd(to);
        const bool backwards = line < anchorLine;
        setSelection(backwards ? end : start, backwards ? start : end);
        return;
    }
    setSelection(anchorOffset(), offset);
}

void TextView::mouseMoveEvent(QMouseEvent *event)
{
    if (!m_dragging || !(event->buttons() & Qt::LeftButton)) {
        viewport()->setCursor(actionAt(event->pos(), nullptr, nullptr) || placeholderAt(event->pos(), nullptr) ||
                                      foldArrowAt(event->pos(), nullptr)
                                  ? Qt::PointingHandCursor
                                  : Qt::IBeamCursor);
        QAbstractScrollArea::mouseMoveEvent(event);
        return;
    }
    m_lastMouse = event->pos();
    extendSelectionTo(event->pos());

    const QRect inside = viewport()->rect();
    const bool outside = event->pos().y() < 0 || event->pos().y() >= inside.height()
        || event->pos().x() < gutterWidth() || event->pos().x() >= inside.width();
    if (outside && !m_autoScroll.isActive())
        m_autoScroll.start();
    else if (!outside)
        m_autoScroll.stop();
}

void TextView::autoScrollTick()
{
    const QRect inside = viewport()->rect();
    const int dy = m_lastMouse.y() < 0 ? m_lastMouse.y() : std::max(0, m_lastMouse.y() - inside.height() + 1);
    const int dx = m_lastMouse.x() < gutterWidth() ? m_lastMouse.x() - gutterWidth()
                                                   : std::max(0, m_lastMouse.x() - inside.width() + 1);
    // The farther outside, the faster, in whole lines and cells.
    if (dy)
        verticalScrollBar()->setValue(verticalScrollBar()->value() + (dy < 0 ? -1 : 1) * (1 + std::abs(dy) / m_lineHeight));
    if (dx)
        horizontalScrollBar()->setValue(horizontalScrollBar()->value()
                                        + (dx < 0 ? -1 : 1) * qRound(m_cellWidth) * (1 + std::abs(dx) / 20));
    extendSelectionTo(m_lastMouse);
}

void TextView::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton) {
        QAbstractScrollArea::mouseReleaseEvent(event);
        return;
    }
    m_dragging = false;
    m_additive = false;
    m_autoScroll.stop();
    // On X11, a finished selection becomes the middle-click paste.
    QClipboard *clipboard = QApplication::clipboard();
    if (hasSelection() && clipboard->supportsSelection())
        clipboard->setText(selectedText(), QClipboard::Selection);
}

void TextView::keyPressEvent(QKeyEvent *event)
{
    QScrollBar *vertical = verticalScrollBar();
    QScrollBar *horizontal = horizontalScrollBar();
    if (event->matches(QKeySequence::Copy)) {
        copy();
    } else if (event->matches(QKeySequence::SelectAll)) {
        selectAll();
    } else if (event->matches(QKeySequence::MoveToStartOfDocument)) {
        vertical->setValue(vertical->minimum());
        horizontal->setValue(horizontal->minimum());
    } else if (event->matches(QKeySequence::MoveToEndOfDocument)) {
        vertical->setValue(vertical->maximum());
    } else {
        switch (event->key()) {
        case Qt::Key_Up: vertical->setValue(vertical->value() - 1); break;
        case Qt::Key_Down: vertical->setValue(vertical->value() + 1); break;
        case Qt::Key_PageUp: vertical->setValue(vertical->value() - std::max(1, visibleLineCount() - 1)); break;
        case Qt::Key_PageDown: vertical->setValue(vertical->value() + std::max(1, visibleLineCount() - 1)); break;
        case Qt::Key_Left: horizontal->setValue(horizontal->value() - horizontal->singleStep() * 4); break;
        case Qt::Key_Right: horizontal->setValue(horizontal->value() + horizontal->singleStep() * 4); break;
        case Qt::Key_Home: horizontal->setValue(horizontal->minimum()); break;
        case Qt::Key_End: horizontal->setValue(horizontal->maximum()); break;
        default: QAbstractScrollArea::keyPressEvent(event); return;
        }
    }
    event->accept();
}
