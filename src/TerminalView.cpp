#include "TerminalView.h"

#include "Pty.h"

#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QCursor>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSettings>
#include <QUrl>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QInputMethodEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <QTimer>
#include <QWheelEvent>

#include <algorithm>

using term::Cell;
using term::Color;

namespace {

constexpr QRgb kDarkPalette[16] = {
    0x000000, 0xcd3131, 0x0dbc79, 0xe5e510, 0x2472c8, 0xbc3fbc, 0x11a8cd, 0xe5e5e5,
    0x666666, 0xf14c4c, 0x23d18b, 0xf5f543, 0x3b8eea, 0xd670d6, 0x29b8db, 0xffffff,
};
constexpr QRgb kLightPalette[16] = {
    0x000000, 0xcd3131, 0x00bc00, 0x949800, 0x0451a5, 0xbc05bc, 0x0598bc, 0x555555,
    0x666666, 0xcd3131, 0x14ce14, 0xb5ba00, 0x0451a5, 0xbc05bc, 0x0598bc, 0xa5a5a5,
};

QColor paletteColor(int i, bool dark)
{
    if (i < 16)
        return QColor::fromRgb(dark ? kDarkPalette[i] : kLightPalette[i]);
    if (i < 232) { // 6x6x6 colour cube
        const int v = i - 16;
        auto level = [](int n) { return n == 0 ? 0 : 55 + 40 * n; };
        return QColor(level(v / 36), level((v / 6) % 6), level(v % 6));
    }
    const int g = 8 + (i - 232) * 10; // grey ramp
    return QColor(g, g, g);
}

bool isWordChar(char32_t c)
{
    if (c == U'_' || c == U'-' || c == U'.' || c == U'/' || c == U'~' || c == U'%' || c == U'+' || c == U'@' || c == U':' ||
        c == U'=' || c == U'?' || c == U'&' || c == U'#' || c == U',')
        return true;
    return c > 0x7F || (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

int modifierCode(Qt::KeyboardModifiers m)
{
    return 1 + (m & Qt::ShiftModifier ? 1 : 0) + (m & Qt::AltModifier ? 2 : 0) + (m & Qt::ControlModifier ? 4 : 0)
           + (m & Qt::MetaModifier ? 8 : 0);
}
} // namespace

TerminalView::TerminalView(QWidget *parent) : QAbstractScrollArea(parent), m_screen(80, 24, 10000)
{
    setFrameShape(QFrame::NoFrame);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_InputMethodEnabled, true);
    viewport()->setCursor(Qt::IBeamCursor);
    viewport()->setAttribute(Qt::WA_OpaquePaintEvent, true);
    viewport()->setMouseTracking(true);

    m_darkTheme = palette().color(QPalette::Base).lightness() < 128;
    applyFont();

    m_screen.onTitleChanged = [this] { emit titleChanged(title()); };
    m_screen.onClipboard = [this](const std::string &targets, std::string &&text) { setClipboardFromProgram(targets, text); };
    m_screen.onReply = [this](const std::string &reply) {
        if (m_pty)
            m_pty->write(QByteArray::fromStdString(reply));
    };

    connect(verticalScrollBar(), &QScrollBar::valueChanged, this, [this] {
        clearHover();
        viewport()->update();
    });
    m_blinkTimer = new QTimer(this);
    m_blinkTimer->setInterval(530);
    connect(m_blinkTimer, &QTimer::timeout, this, &TerminalView::blinkTick);
    loadBlinkSetting();
    m_dragTimer = new QTimer(this);
    m_dragTimer->setInterval(40);
    connect(m_dragTimer, &QTimer::timeout, this, &TerminalView::dragScroll);
    updateGrid();
}

TerminalView::~TerminalView() = default;

bool TerminalView::start(const QString &program, const QString &workingDirectory, QString *error)
{
    m_startDirectory = workingDirectory;
    delete m_pty;
    m_pty = new term::Pty(this);
    connect(m_pty, &term::Pty::dataReceived, this, &TerminalView::feed);
    connect(m_pty, &term::Pty::finished, this, [this](int code) {
        m_finished = true;
        feed(QByteArray("\r\n\x1b[2m[Process exited with code ") + QByteArray::number(code)
             + QByteArray(". Press Enter to close.]\x1b[0m\r\n"));
        emit finished(code);
    });
    term::Pty::Options options;
    options.program = program;
    options.workingDirectory = workingDirectory;
    options.cols = m_cols;
    options.rows = m_rows;
    options.environment = {"TERM=xterm-256color", "COLORTERM=truecolor", "TERM_PROGRAM=PANIC"};
    options.removeEnvironment = {"COLUMNS", "LINES", "TERMCAP", "QT_QPA_PLATFORM"};
    if (!m_pty->start(options, error)) {
        delete m_pty;
        m_pty = nullptr;
        return false;
    }
    return true;
}

void TerminalView::applyFont()
{
    QFont font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    font.setKerning(false);
    font.setStyleHint(QFont::Monospace);
    font.setFixedPitch(true);
    if (m_font.pointSizeF() > 0)
        font.setPointSizeF(m_font.pointSizeF());
    // A whole number of pixels per cell, so text and cells never drift apart.
    const QFontMetricsF probe(font);
    const double advance = probe.horizontalAdvance(QLatin1Char('M'));
    m_cellW = std::max(1, qRound(advance));
    font.setLetterSpacing(QFont::AbsoluteSpacing, m_cellW - advance);
    m_font = font;
    const QFontMetricsF fm(m_font);
    m_cellH = std::max(1, int(std::ceil(fm.lineSpacing())));
    m_ascent = int(std::round(fm.ascent() + (m_cellH - fm.height()) / 2.0));
    viewport()->setFont(m_font);
}

void TerminalView::changeEvent(QEvent *event)
{
    QAbstractScrollArea::changeEvent(event);
    if (event->type() == QEvent::PaletteChange) {
        m_darkTheme = palette().color(QPalette::Base).lightness() < 128;
        viewport()->update();
    }
}

void TerminalView::updateGrid()
{
    const int cols = std::max(2, viewport()->width() / m_cellW);
    const int rows = std::max(1, viewport()->height() / m_cellH);
    if (cols != m_cols || rows != m_rows) {
        m_cols = cols;
        m_rows = rows;
        m_screen.resize(cols, rows);
        if (m_pty)
            m_pty->setSize(cols, rows);
    }
    syncScrollBar();
}

void TerminalView::resizeEvent(QResizeEvent *event)
{
    QAbstractScrollArea::resizeEvent(event);
    const bool atBottom = verticalScrollBar()->value() >= verticalScrollBar()->maximum();
    updateGrid();
    if (atBottom)
        scrollToBottom();
}

void TerminalView::syncScrollBar()
{
    QScrollBar *bar = verticalScrollBar();
    const bool atBottom = bar->value() >= bar->maximum();
    const int max = int(m_screen.scrollbackSize());
    bar->setRange(0, max);
    bar->setPageStep(m_rows);
    bar->setSingleStep(1);
    if (atBottom)
        bar->setValue(max);
}

void TerminalView::scrollToBottom()
{
    verticalScrollBar()->setValue(verticalScrollBar()->maximum());
}

void TerminalView::feed(const QByteArray &data)
{
    m_screen.feed(data.constData(), size_t(data.size()));
    afterOutput();
}

void TerminalView::afterOutput()
{
    // Moving the cursor alone does not change the screen's generation, but it
    // has to be drawn all the same.
    const int cursorKey = (m_screen.cursorRow() * 65536 + m_screen.cursorCol()) * 2 + (m_screen.cursorVisible() ? 1 : 0);
    if (m_seenGeneration == m_screen.generation() && m_seenCursor == cursorKey)
        return;
    m_seenGeneration = m_screen.generation();
    m_seenCursor = cursorKey;
    clearHover();
    syncScrollBar();
    invalidateChangedRows();
    restartBlink();
}

void TerminalView::invalidateChangedRows()
{
    const size_t first = size_t(firstVisibleLine());
    const size_t total = m_screen.lineCount();
    const int rows = std::min<int>(m_rows, int(total > first ? total - first : 0));
    if (first != m_paintedFirst || size_t(rows) != m_painted.size() || m_paintedOk.size() != m_painted.size()) {
        viewport()->update();
        return;
    }
    QRegion dirty;
    for (int row = 0; row < rows; ++row) {
        const term::Line &line = m_screen.line(first + size_t(row));
        if (!m_paintedOk[size_t(row)] || line.cells != m_painted[size_t(row)].cells)
            dirty += QRect(0, row * m_cellH, viewport()->width(), m_cellH);
    }
    // The cursor may have moved, appeared or gone: both of its cells.
    dirty += m_paintedCursor;
    dirty += QRect(m_screen.cursorCol() * m_cellW, m_screen.cursorRow() * m_cellH, m_cellW, m_cellH);
    viewport()->update(dirty);
}

// ---- drawing ------------------------------------------------------------------

QColor TerminalView::resolve(const Color &c, bool foreground) const
{
    switch (c.kind) {
    case Color::Kind::Index:
        return paletteColor(c.r, m_darkTheme);
    case Color::Kind::Rgb:
        return QColor(c.r, c.g, c.b);
    case Color::Kind::Default:
        break;
    }
    return foreground ? palette().color(QPalette::Text) : palette().color(QPalette::Base);
}

TerminalView::Style TerminalView::styleOf(const Cell &cell, bool isSelected, bool hovered) const
{
    QColor fg = resolve(cell.attr.fg, true);
    QColor bg = resolve(cell.attr.bg, false);
    if (cell.attr.flags & term::Inverse)
        std::swap(fg, bg);
    if (cell.attr.flags & term::Dim) {
        fg = QColor((fg.red() + bg.red()) / 2, (fg.green() + bg.green()) / 2, (fg.blue() + bg.blue()) / 2);
    }
    if (isSelected) {
        bg = palette().color(QPalette::Highlight);
        fg = palette().color(QPalette::HighlightedText);
    }
    uint16_t flags = uint16_t(cell.attr.flags & (term::Bold | term::Italic | term::Underline | term::Strike | term::Hidden));
    if (cell.link)
        flags |= term::Underline; // a link a program wrote
    if (hovered) {
        flags |= term::Underline;
        if (!isSelected)
            fg = palette().color(QPalette::Link);
    }
    return Style{fg, bg, flags};
}

bool TerminalView::selected(size_t line, int col) const
{
    if (!m_hasSelection)
        return false;
    size_t l0 = m_anchorLine, l1 = m_headLine;
    int c0 = m_anchorCol, c1 = m_headCol;
    if (l0 > l1 || (l0 == l1 && c0 > c1)) {
        std::swap(l0, l1);
        std::swap(c0, c1);
    }
    if (line < l0 || line > l1)
        return false;
    if (line == l0 && col < c0)
        return false;
    if (line == l1 && col > c1)
        return false;
    return true;
}

QPoint TerminalView::pointForCell(int row, int col) const
{
    return QPoint(col * m_cellW, row * m_cellH);
}

void TerminalView::paintEvent(QPaintEvent *event)
{
    QPainter p(viewport());
    const QRect dirty = event->rect();
    const QColor defaultBg = palette().color(QPalette::Base);
    p.fillRect(dirty, defaultBg);
    p.setFont(m_font);

    const size_t first = size_t(firstVisibleLine());
    const size_t total = m_screen.lineCount();
    const int rows = std::min<int>(m_rows, int(total > first ? total - first : 0));
    QFont boldFont = m_font;
    boldFont.setBold(true);
    QFont italicFont = m_font;
    italicFont.setItalic(true);
    QFont boldItalicFont = boldFont;
    boldItalicFont.setItalic(true);

    if (first != m_paintedFirst || size_t(rows) != m_painted.size()) {
        m_painted.assign(size_t(rows), term::Line{});
        m_paintedOk.assign(size_t(rows), 0);
        m_paintedFirst = first;
    }
    static const Cell blank;
    for (int row = 0; row < rows; ++row) {
        const size_t lineIndex = first + size_t(row);
        const term::Line &line = m_screen.line(lineIndex);
        const int y = row * m_cellH;
        if (y + m_cellH <= dirty.top() || y > dirty.bottom())
            continue; // not part of this repaint
        m_painted[size_t(row)] = line;
        m_paintedOk[size_t(row)] = 1;
        auto cellAtCol = [&](int c) -> const Cell & {
            return size_t(c) < line.cells.size() ? line.cells[size_t(c)] : blank;
        };

        int col = 0;
        while (col < m_cols) {
            const Cell &cell = cellAtCol(col);
            const Style style = styleOf(cell, selected(lineIndex, col), inHover(lineIndex, col));
            const bool wide = cell.width == 2;
            int end = col + 1;
            if (wide) {
                end = col + 2;
            } else {
                while (end < m_cols) {
                    const Cell &next = cellAtCol(end);
                    if (next.width == 2 || styleOf(next, selected(lineIndex, end), inHover(lineIndex, end)) != style)
                        break;
                    ++end;
                }
            }
            const int x = col * m_cellW;
            const int width = (end - col) * m_cellW;
            if (style.bg != defaultBg)
                p.fillRect(x, y, width, m_cellH, style.bg);
            if (!(style.flags & term::Hidden)) {
                QString text;
                bool anyInk = false;
                for (int c = col; c < end; ++c) {
                    const Cell &cc = cellAtCol(c);
                    if (cc.width == 0)
                        continue;
                    const char32_t ch = cc.ch ? cc.ch : U' ';
                    text += QString::fromUcs4(&ch, 1);
                    anyInk = anyInk || ch != U' ';
                }
                if (anyInk) {
                    const bool bold = style.flags & term::Bold;
                    const bool italic = style.flags & term::Italic;
                    p.setFont(bold ? (italic ? boldItalicFont : boldFont) : (italic ? italicFont : m_font));
                    p.setPen(style.fg);
                    p.drawText(QPoint(x, y + m_ascent), text);
                }
                if (style.flags & term::Underline) {
                    p.setPen(style.fg);
                    p.drawLine(x, y + m_cellH - 2, x + width - 1, y + m_cellH - 2);
                }
                if (style.flags & term::Strike) {
                    p.setPen(style.fg);
                    p.drawLine(x, y + m_cellH / 2, x + width - 1, y + m_cellH / 2);
                }
            }
            col = end;
        }
    }

    // The cursor: only while the live screen is in view.
    if (m_screen.cursorVisible() && cursorShown() && firstVisibleLine() >= verticalScrollBar()->maximum()) {
        const int row = m_screen.cursorRow();
        const int col = m_screen.cursorCol();
        const QRect cell(col * m_cellW, row * m_cellH, m_cellW, m_cellH);
        m_paintedCursor = cell;
        const Cell &under = m_screen.cell(row, col);
        const QColor cursorColor = palette().color(QPalette::Text);
        if (!hasFocus()) {
            p.setPen(cursorColor);
            p.drawRect(cell.adjusted(0, 0, -1, -1));
        } else if (m_screen.cursorStyle() == term::CursorStyle::Underline) {
            p.fillRect(QRect(cell.left(), cell.bottom() - 1, cell.width(), 2), cursorColor);
        } else if (m_screen.cursorStyle() == term::CursorStyle::Bar) {
            p.fillRect(QRect(cell.left(), cell.top(), 2, cell.height()), cursorColor);
        } else {
            p.fillRect(cell, cursorColor);
            if (under.ch != U' ' && under.ch != 0 && under.width != 0) {
                const char32_t ch = under.ch;
                p.setPen(palette().color(QPalette::Base));
                p.setFont((under.attr.flags & term::Bold) ? boldFont : m_font);
                p.drawText(QPoint(cell.left(), cell.top() + m_ascent), QString::fromUcs4(&ch, 1));
            }
        }
    }
}

// ---- keyboard -----------------------------------------------------------------

QByteArray TerminalView::encodeKey(int key, Qt::KeyboardModifiers modifiers, const QString &text, bool appCursorKeys,
                                   bool appKeypad)
{
    const bool shift = modifiers & Qt::ShiftModifier;
    const bool alt = modifiers & Qt::AltModifier;
    const bool ctrl = modifiers & Qt::ControlModifier;
    const bool keypad = modifiers & Qt::KeypadModifier;
    const int mod = modifierCode(modifiers & ~Qt::KeypadModifier);
    const QByteArray esc("\x1b");

    auto csi = [&](char final) {
        if (mod > 1)
            return QByteArray("\x1b[1;") + QByteArray::number(mod) + final;
        return QByteArray("\x1b[") + final;
    };
    auto ss3orCsi = [&](char final) {
        if (mod > 1)
            return QByteArray("\x1b[1;") + QByteArray::number(mod) + final;
        return QByteArray(appCursorKeys ? "\x1bO" : "\x1b[") + final;
    };
    auto tilde = [&](int number) {
        if (mod > 1)
            return QByteArray("\x1b[") + QByteArray::number(number) + ';' + QByteArray::number(mod) + '~';
        return QByteArray("\x1b[") + QByteArray::number(number) + '~';
    };
    auto ss3 = [&](char final) {
        if (mod > 1)
            return QByteArray("\x1b[1;") + QByteArray::number(mod) + final;
        return QByteArray("\x1bO") + final;
    };
    (void)csi;

    switch (key) {
    case Qt::Key_Up:
        return ss3orCsi('A');
    case Qt::Key_Down:
        return ss3orCsi('B');
    case Qt::Key_Right:
        return ss3orCsi('C');
    case Qt::Key_Left:
        return ss3orCsi('D');
    case Qt::Key_Home:
        return ss3orCsi('H');
    case Qt::Key_End:
        return ss3orCsi('F');
    case Qt::Key_Insert:
        return tilde(2);
    case Qt::Key_Delete:
        return tilde(3);
    case Qt::Key_PageUp:
        return tilde(5);
    case Qt::Key_PageDown:
        return tilde(6);
    case Qt::Key_F1:
        return ss3('P');
    case Qt::Key_F2:
        return ss3('Q');
    case Qt::Key_F3:
        return ss3('R');
    case Qt::Key_F4:
        return ss3('S');
    case Qt::Key_F5:
        return tilde(15);
    case Qt::Key_F6:
        return tilde(17);
    case Qt::Key_F7:
        return tilde(18);
    case Qt::Key_F8:
        return tilde(19);
    case Qt::Key_F9:
        return tilde(20);
    case Qt::Key_F10:
        return tilde(21);
    case Qt::Key_F11:
        return tilde(23);
    case Qt::Key_F12:
        return tilde(24);
    case Qt::Key_Backtab:
        return QByteArray("\x1b[Z");
    case Qt::Key_Tab:
        return shift ? QByteArray("\x1b[Z") : (alt ? esc + "\t" : QByteArray("\t"));
    case Qt::Key_Backspace:
        if (ctrl)
            return alt ? esc + "\x08" : QByteArray("\x08");
        return alt ? esc + "\x7f" : QByteArray("\x7f");
    case Qt::Key_Return:
    case Qt::Key_Enter:
        if (keypad && appKeypad)
            return QByteArray("\x1bOM");
        return alt ? esc + "\r" : QByteArray("\r");
    case Qt::Key_Escape:
        return alt ? esc + esc : esc;
    default:
        break;
    }

    if (ctrl) {
        QByteArray b;
        if (key >= Qt::Key_A && key <= Qt::Key_Z)
            b = QByteArray(1, char(key - Qt::Key_A + 1));
        else if (key == Qt::Key_Space || key == Qt::Key_At || key == Qt::Key_2)
            b = QByteArray(1, '\0');
        else if (key == Qt::Key_BracketLeft || key == Qt::Key_3)
            b = QByteArray(1, '\x1b');
        else if (key == Qt::Key_Backslash || key == Qt::Key_4)
            b = QByteArray(1, '\x1c');
        else if (key == Qt::Key_BracketRight || key == Qt::Key_5)
            b = QByteArray(1, '\x1d');
        else if (key == Qt::Key_AsciiCircum || key == Qt::Key_6)
            b = QByteArray(1, '\x1e');
        else if (key == Qt::Key_Underscore || key == Qt::Key_Slash || key == Qt::Key_7)
            b = QByteArray(1, '\x1f');
        else if (key == Qt::Key_8)
            b = QByteArray(1, '\x7f');
        if (!b.isEmpty())
            return alt ? esc + b : b;
    }

    if (!text.isEmpty() && text.at(0).unicode() >= 0x20 && text.at(0).unicode() != 0x7F) {
        const QByteArray utf8 = text.toUtf8();
        return alt ? esc + utf8 : utf8;
    }
    return {};
}

bool TerminalView::event(QEvent *e)
{
    if (e->type() == QEvent::ShortcutOverride) {
        auto *ke = static_cast<QKeyEvent *>(e);
        const QKeySequence typed(ke->keyCombination());
        for (const QKeySequence &s : std::as_const(m_passThrough)) {
            if (s.count() == 1 && s[0] == typed[0]) {
                e->ignore(); // the application's own shortcut
                return true;
            }
        }
        e->accept(); // everything else is for the program in the terminal
        return true;
    }
    return QAbstractScrollArea::event(e);
}

void TerminalView::sendText(const QString &text, bool isPaste)
{
    if (!m_pty || text.isEmpty())
        return;
    if (!isPaste) {
        m_pty->write(text.toUtf8());
        return;
    }
    QString t = text;
    t.replace(QStringLiteral("\r\n"), QStringLiteral("\r"));
    t.replace(QLatin1Char('\n'), QLatin1Char('\r'));
    if (m_screen.bracketedPaste()) {
        t.remove(QStringLiteral("\x1b[201~")); // the text must not be able to end the paste early
        m_pty->write(QByteArray("\x1b[200~") + t.toUtf8() + QByteArray("\x1b[201~"));
    } else {
        m_pty->write(t.toUtf8());
    }
}

void TerminalView::keyPressEvent(QKeyEvent *event)
{
    const Qt::KeyboardModifiers m = event->modifiers();
    const int key = event->key();
    const bool ctrlShift = (m & Qt::ControlModifier) && (m & Qt::ShiftModifier);

    restartBlink();
    if (key == Qt::Key_Control)
        updateHover(viewport()->mapFromGlobal(QCursor::pos()), m);

    if (m_finished && (key == Qt::Key_Return || key == Qt::Key_Enter)) {
        emit closeRequested();
        return;
    }
    if ((ctrlShift && key == Qt::Key_C) || (m == Qt::ControlModifier && key == Qt::Key_Insert)) {
        copy();
        return;
    }
    if ((ctrlShift && key == Qt::Key_V) || (m == Qt::ShiftModifier && key == Qt::Key_Insert)) {
        paste();
        return;
    }
    if (ctrlShift && key == Qt::Key_A) {
        selectAll();
        return;
    }
    if (m == Qt::ShiftModifier && (key == Qt::Key_PageUp || key == Qt::Key_PageDown)) {
        QScrollBar *bar = verticalScrollBar();
        bar->setValue(bar->value() + (key == Qt::Key_PageUp ? -m_rows + 1 : m_rows - 1));
        return;
    }
    if (m == Qt::ShiftModifier && (key == Qt::Key_Home || key == Qt::Key_End)) {
        verticalScrollBar()->setValue(key == Qt::Key_Home ? 0 : verticalScrollBar()->maximum());
        return;
    }

    const QByteArray bytes = encodeKey(key, m, event->text(), m_screen.appCursorKeys(), m_screen.appKeypad());
    if (bytes.isEmpty()) {
        QAbstractScrollArea::keyPressEvent(event);
        return;
    }
    if (m_hasSelection)
        clearSelection();
    scrollToBottom();
    if (m_pty)
        m_pty->write(bytes);
}

void TerminalView::inputMethodEvent(QInputMethodEvent *event)
{
    // Composed text (an input method such as ibus) arrives as a commit string.
    const QString commit = event->commitString();
    if (!commit.isEmpty()) {
        scrollToBottom();
        sendText(commit);
    }
    event->accept();
}

QVariant TerminalView::inputMethodQuery(Qt::InputMethodQuery query) const
{
    switch (query) {
    case Qt::ImEnabled:
        return true;
    case Qt::ImCursorRectangle:
        return QRect(pointForCell(m_screen.cursorRow(), m_screen.cursorCol()), QSize(m_cellW, m_cellH));
    case Qt::ImFont:
        return m_font;
    case Qt::ImSurroundingText:
        return QString();
    case Qt::ImCursorPosition:
    case Qt::ImAnchorPosition:
        return 0;
    default:
        return QAbstractScrollArea::inputMethodQuery(query);
    }
}

void TerminalView::focusInEvent(QFocusEvent *event)
{
    QAbstractScrollArea::focusInEvent(event);
    if (m_pty && m_screen.focusEvents())
        m_pty->write(QByteArray("\x1b[I"));
    loadBlinkSetting();
    restartBlink();
    viewport()->update();
}

void TerminalView::focusOutEvent(QFocusEvent *event)
{
    QAbstractScrollArea::focusOutEvent(event);
    if (m_pty && m_screen.focusEvents())
        m_pty->write(QByteArray("\x1b[O"));
    restartBlink(); // stops: an unfocused cursor is an outline that does not blink
    clearHover();
    viewport()->update();
}

// ---- mouse --------------------------------------------------------------------

QByteArray TerminalView::encodeMouse(int button, bool release, bool motion, Qt::KeyboardModifiers modifiers, int col,
                                     int row, bool sgr)
{
    int b = button;
    if (motion)
        b += 32;
    if (modifiers & Qt::ShiftModifier)
        b += 4;
    if (modifiers & Qt::AltModifier)
        b += 8;
    if (modifiers & Qt::ControlModifier)
        b += 16;
    if (sgr) {
        return QByteArray("\x1b[<") + QByteArray::number(b) + ';' + QByteArray::number(col + 1) + ';'
               + QByteArray::number(row + 1) + (release ? 'm' : 'M');
    }
    // The old form: one byte each, so positions past 222 cannot be said.
    if (col + 1 > 222 || row + 1 > 222)
        return {};
    const int code = release ? 3 : b; // a release does not say which button
    return QByteArray("\x1b[M") + char(32 + code) + char(32 + col + 1) + char(32 + row + 1);
}

bool TerminalView::mouseReporting(Qt::KeyboardModifiers modifiers) const
{
    // Shift gives the mouse back to the terminal (to select and copy).
    return m_screen.mouseMode() != term::MouseMode::None && !(modifiers & Qt::ShiftModifier);
}

void TerminalView::cellAt(const QPoint &p, size_t *line, int *col) const
{
    const int row = std::clamp(p.y() / m_cellH, 0, m_rows - 1);
    *col = std::clamp(p.x() / m_cellW, 0, m_cols - 1);
    *line = size_t(firstVisibleLine() + row);
    const size_t last = m_screen.lineCount() - 1;
    if (*line > last)
        *line = last;
}

void TerminalView::report(const QMouseEvent *event, bool release, bool motion)
{
    if (!m_pty)
        return;
    int button = 0;
    switch (event->button() == Qt::NoButton ? Qt::LeftButton : event->button()) {
    case Qt::MiddleButton:
        button = 1;
        break;
    case Qt::RightButton:
        button = 2;
        break;
    default:
        break;
    }
    if (motion && m_buttonHeld < 0)
        button = 3; // motion with no button held
    else if (motion)
        button = m_buttonHeld;
    const int col = std::clamp(int(event->position().x()) / m_cellW, 0, m_cols - 1);
    const int row = std::clamp(int(event->position().y()) / m_cellH, 0, m_rows - 1);
    if (motion && col == m_lastReportedCol && row == m_lastReportedRow)
        return; // only a move to another cell is news
    m_lastReportedCol = col;
    m_lastReportedRow = row;
    m_pty->write(encodeMouse(button, release, motion, event->modifiers(), col, row, m_screen.mouseSgr()));
}

void TerminalView::mousePressEvent(QMouseEvent *event)
{
    setFocus();
    if (mouseReporting(event->modifiers())) {
        m_buttonHeld = event->button() == Qt::MiddleButton ? 1 : (event->button() == Qt::RightButton ? 2 : 0);
        m_lastReportedCol = m_lastReportedRow = -1;
        report(event, false, false);
        return;
    }
    if (event->button() == Qt::LeftButton && (event->modifiers() & Qt::ControlModifier)) {
        size_t line;
        int col;
        cellAt(event->position().toPoint(), &line, &col);
        const Link link = linkAt(line, col);
        if (link.valid) {
            m_pressedLink = link; // opened on release, when the mouse is still on it
            return;
        }
    }
    if (event->button() == Qt::MiddleButton) {
        const QString text = QApplication::clipboard()->text(QClipboard::Selection);
        sendText(text, true);
        return;
    }
    if (event->button() != Qt::LeftButton)
        return;
    size_t line;
    int col;
    cellAt(event->position().toPoint(), &line, &col);
    m_clickCount = 1;
    if (event->modifiers() & Qt::ShiftModifier && m_hasSelection) {
        extendSelection(line, col); // Shift+click grows the selection
    } else {
        clearSelection();
        startSelection(line, col);
    }
}

void TerminalView::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (mouseReporting(event->modifiers())) {
        report(event, false, false);
        return;
    }
    if (event->button() != Qt::LeftButton)
        return;
    size_t line;
    int col;
    cellAt(event->position().toPoint(), &line, &col);
    if (m_clickCount >= 2)
        selectLineAt(line);
    else
        selectWord(line, col);
    ++m_clickCount;
    m_selecting = false;
    publishSelection();
}

void TerminalView::mouseMoveEvent(QMouseEvent *event)
{
    updateHover(event->position().toPoint(), event->modifiers());
    if (mouseReporting(event->modifiers())) {
        const auto mode = m_screen.mouseMode();
        if (mode == term::MouseMode::Motion || (mode == term::MouseMode::Drag && m_buttonHeld >= 0))
            report(event, false, true);
        return;
    }
    if (!m_selecting)
        return;
    m_dragPoint = event->position().toPoint();
    const bool outside = m_dragPoint.y() < 0 || m_dragPoint.y() >= viewport()->height();
    if (outside) {
        if (!m_dragTimer->isActive())
            m_dragTimer->start();
    } else {
        m_dragTimer->stop();
    }
    size_t line;
    int col;
    cellAt(m_dragPoint, &line, &col);
    extendSelection(line, col);
}

void TerminalView::dragScroll()
{
    if (!m_selecting) {
        m_dragTimer->stop();
        return;
    }
    QScrollBar *bar = verticalScrollBar();
    bar->setValue(bar->value() + (m_dragPoint.y() < 0 ? -1 : 1));
    size_t line;
    int col;
    cellAt(m_dragPoint, &line, &col);
    extendSelection(line, col);
}

void TerminalView::mouseReleaseEvent(QMouseEvent *event)
{
    if (m_pressedLink.valid && event->button() == Qt::LeftButton) {
        const Link pressed = m_pressedLink;
        m_pressedLink = {};
        size_t line;
        int col;
        cellAt(event->position().toPoint(), &line, &col);
        if (linkAt(line, col) == pressed)
            activateLink(pressed);
        return;
    }
    if (mouseReporting(event->modifiers()) || m_buttonHeld >= 0) {
        if (m_screen.mouseMode() != term::MouseMode::None)
            report(event, true, false);
        m_buttonHeld = -1;
        return;
    }
    m_dragTimer->stop();
    if (m_selecting) {
        m_selecting = false;
        // a click without a drag selects nothing
        if (m_anchorLine == m_headLine && m_anchorCol == m_headCol)
            m_hasSelection = false;
        publishSelection();
        viewport()->update();
    }
}

void TerminalView::wheelEvent(QWheelEvent *event)
{
    const int steps = event->angleDelta().y() / 120;
    if (event->modifiers() & Qt::ControlModifier) {
        // zoom
        QFont f = m_font;
        const double size = std::clamp(f.pointSizeF() + steps, 6.0, 40.0);
        m_font.setPointSizeF(size);
        applyFont();
        updateGrid();
        viewport()->update();
        event->accept();
        return;
    }
    if (steps == 0) {
        QAbstractScrollArea::wheelEvent(event);
        return;
    }
    if (mouseReporting(event->modifiers()) && m_pty) {
        const int col = std::clamp(int(event->position().x()) / m_cellW, 0, m_cols - 1);
        const int row = std::clamp(int(event->position().y()) / m_cellH, 0, m_rows - 1);
        for (int i = 0; i < std::abs(steps); ++i)
            m_pty->write(encodeMouse(steps > 0 ? 64 : 65, false, false, event->modifiers(), col, row, m_screen.mouseSgr()));
        event->accept();
        return;
    }
    if (m_screen.altScreen() && m_pty) {
        // A full-screen program with no mouse use: the wheel moves its cursor.
        const QByteArray key = encodeKey(steps > 0 ? Qt::Key_Up : Qt::Key_Down, {}, {}, m_screen.appCursorKeys(), false);
        for (int i = 0; i < std::abs(steps) * 3; ++i)
            m_pty->write(key);
        event->accept();
        return;
    }
    QScrollBar *bar = verticalScrollBar();
    bar->setValue(bar->value() - steps * 3);
    event->accept();
}

// ---- selection ----------------------------------------------------------------

void TerminalView::startSelection(size_t line, int col)
{
    m_anchorLine = m_headLine = line;
    m_anchorCol = m_headCol = col;
    m_selecting = true;
    m_hasSelection = true;
    viewport()->update();
}

void TerminalView::extendSelection(size_t line, int col)
{
    m_headLine = line;
    m_headCol = col;
    m_hasSelection = true;
    viewport()->update();
}

void TerminalView::setSelection(size_t fromLine, int fromCol, size_t toLine, int toCol)
{
    m_anchorLine = fromLine;
    m_anchorCol = fromCol;
    m_headLine = toLine;
    m_headCol = toCol;
    m_hasSelection = true;
    viewport()->update();
}

void TerminalView::clearSelection()
{
    if (!m_hasSelection)
        return;
    m_hasSelection = false;
    m_selecting = false;
    viewport()->update();
}

void TerminalView::selectAll()
{
    const size_t total = m_screen.lineCount();
    setSelection(0, 0, total - 1, m_cols - 1);
    publishSelection();
}

void TerminalView::selectWord(size_t line, int col)
{
    const term::Line &l = m_screen.line(line);
    auto charAt = [&](int c) -> char32_t {
        if (c < 0 || size_t(c) >= l.cells.size())
            return U' ';
        const Cell &cell = l.cells[size_t(c)];
        return cell.ch ? cell.ch : U' ';
    };
    int a = col, b = col;
    if (isWordChar(charAt(col))) {
        while (a > 0 && isWordChar(charAt(a - 1)))
            --a;
        while (b + 1 < int(l.cells.size()) && isWordChar(charAt(b + 1)))
            ++b;
    }
    setSelection(line, a, line, b);
}

void TerminalView::selectLineAt(size_t line)
{
    setSelection(line, 0, line, m_cols - 1);
}

QString TerminalView::selectedText() const
{
    if (!m_hasSelection)
        return {};
    size_t l0 = m_anchorLine, l1 = m_headLine;
    int c0 = m_anchorCol, c1 = m_headCol;
    if (l0 > l1 || (l0 == l1 && c0 > c1)) {
        std::swap(l0, l1);
        std::swap(c0, c1);
    }
    return QString::fromStdString(m_screen.text(l0, c0, l1, c1));
}

void TerminalView::publishSelection()
{
    // The X11 "primary selection": middle-click pastes it elsewhere.
    QClipboard *clipboard = QApplication::clipboard();
    if (m_hasSelection && clipboard->supportsSelection())
        clipboard->setText(selectedText(), QClipboard::Selection);
}

void TerminalView::copy()
{
    if (m_hasSelection)
        QApplication::clipboard()->setText(selectedText());
}

void TerminalView::paste()
{
    scrollToBottom();
    sendText(QApplication::clipboard()->text(), true);
}

void TerminalView::clearScrollback()
{
    m_screen.clearScrollback();
    clearSelection();
    afterOutput();
}

void TerminalView::contextMenuEvent(QContextMenuEvent *event)
{
    if (mouseReporting(event->modifiers())) {
        event->accept();
        return;
    }
    QMenu menu(this);
    QAction *copyAction = menu.addAction(QIcon::fromTheme("edit-copy"), "Copy");
    copyAction->setObjectName("copyAction");
    copyAction->setEnabled(m_hasSelection);
    connect(copyAction, &QAction::triggered, this, &TerminalView::copy);
    QAction *pasteAction = menu.addAction(QIcon::fromTheme("edit-paste"), "Paste");
    pasteAction->setObjectName("pasteAction");
    pasteAction->setEnabled(m_pty && !m_finished && !QApplication::clipboard()->text().isEmpty());
    connect(pasteAction, &QAction::triggered, this, &TerminalView::paste);
    menu.addSeparator();
    QAction *selectAllAction = menu.addAction(QIcon::fromTheme("edit-select-all"), "Select All");
    selectAllAction->setObjectName("selectAllAction");
    connect(selectAllAction, &QAction::triggered, this, &TerminalView::selectAll);
    QAction *clearAction = menu.addAction(QIcon::fromTheme("edit-clear"), "Clear Scrollback");
    clearAction->setObjectName("clearScrollbackAction");
    connect(clearAction, &QAction::triggered, this, &TerminalView::clearScrollback);
    menu.addSeparator();
    QAction *blinkAction = menu.addAction("Blinking Cursor");
    blinkAction->setObjectName("blinkAction");
    blinkAction->setCheckable(true);
    blinkAction->setChecked(m_blink);
    connect(blinkAction, &QAction::toggled, this, &TerminalView::setCursorBlink);
    QAction *clipboardAction = menu.addAction("Allow Programs to Set Clipboard");
    clipboardAction->setObjectName("clipboardAction");
    clipboardAction->setToolTip("Let programs in the terminal copy text (OSC 52). They can never read the clipboard.");
    clipboardAction->setCheckable(true);
    clipboardAction->setChecked(m_clipboardWrite);
    connect(clipboardAction, &QAction::toggled, this, &TerminalView::setAllowClipboardWrite);
    menu.exec(event->globalPos());
}

// ---- cursor blink ---------------------------------------------------------------

void TerminalView::loadBlinkSetting()
{
    QSettings settings(QStringLiteral("PANIC"), QStringLiteral("panic"));
    m_blink = settings.value(QStringLiteral("terminal/cursorBlink"), true).toBool();
    m_clipboardWrite = settings.value(QStringLiteral("terminal/allowClipboardWrite"), true).toBool();
}

void TerminalView::setAllowClipboardWrite(bool on)
{
    QSettings(QStringLiteral("PANIC"), QStringLiteral("panic")).setValue(QStringLiteral("terminal/allowClipboardWrite"), on);
    m_clipboardWrite = on;
}

// OSC 52: "c" is the clipboard, "p" and "s" the selection; with none named, the clipboard.
void TerminalView::setClipboardFromProgram(const std::string &targets, const std::string &text)
{
    if (!m_clipboardWrite)
        return;
    const QString string = QString::fromUtf8(text.data(), qsizetype(text.size()));
    QClipboard *clipboard = QApplication::clipboard();
    const bool toClipboard = targets.empty() || targets.find('c') != std::string::npos;
    const bool toSelection = targets.find_first_of("ps") != std::string::npos;
    if (toClipboard)
        clipboard->setText(string);
    if (toSelection && clipboard->supportsSelection())
        clipboard->setText(string, QClipboard::Selection);
}

void TerminalView::setCursorBlink(bool on)
{
    QSettings(QStringLiteral("PANIC"), QStringLiteral("panic")).setValue(QStringLiteral("terminal/cursorBlink"), on);
    m_blink = on;
    restartBlink();
}

bool TerminalView::isBlinking() const
{
    return m_blinkTimer->isActive();
}

void TerminalView::setBlinkTiming(int intervalMs, int toggles)
{
    m_blinkTimer->setInterval(intervalMs);
    m_blinkToggles = toggles;
}

// The cursor is solid again, and blinks for a while longer if it may.
void TerminalView::restartBlink()
{
    const bool wasOff = !m_blinkOn;
    m_blinkOn = true;
    if (!m_blink || !hasFocus() || !m_screen.cursorVisible()) {
        m_blinkTimer->stop();
    } else {
        m_blinkBudget = m_blinkToggles;
        if (!m_blinkTimer->isActive())
            m_blinkTimer->start();
    }
    if (wasOff)
        viewport()->update();
}

void TerminalView::blinkTick()
{
    const QRect cursor(m_screen.cursorCol() * m_cellW, m_screen.cursorRow() * m_cellH, m_cellW, m_cellH);
    if (!m_blink || !hasFocus() || !m_screen.cursorVisible() || --m_blinkBudget < 0) {
        m_blinkTimer->stop();
        m_blinkOn = true; // ends solid
        viewport()->update(cursor);
        return;
    }
    m_blinkOn = !m_blinkOn;
    viewport()->update(cursor);
}

// ---- links ----------------------------------------------------------------------

namespace {

constexpr int kMaxLogicalLines = 20;

bool openable(const QUrl &url)
{
    static const QStringList schemes{"http", "https", "ftp", "mailto", "file"};
    return url.isValid() && schemes.contains(url.scheme().toLower());
}

} // namespace

QString TerminalView::currentDirectory() const
{
    if (m_pty && m_pty->processId() > 0) {
        const QString cwd = QFile::symLinkTarget(QStringLiteral("/proc/%1/cwd").arg(m_pty->processId()));
        if (!cwd.isEmpty())
            return cwd;
    }
    return m_startDirectory;
}

TerminalView::Link TerminalView::linkAt(size_t line, int col) const
{
    if (line >= m_screen.lineCount() || col < 0)
        return {};
    const term::Line &here = m_screen.line(line);
    if (size_t(col) >= here.cells.size())
        return {};
    int hoverCol = col;
    if (here.cells[size_t(hoverCol)].width == 0 && hoverCol > 0)
        --hoverCol; // the right half of a wide character

    // The text of the logical line (rows joined where the program's line wrapped),
    // with where each UTF-16 unit of it sits.
    size_t first = line;
    for (int guard = 0; first > 0 && m_screen.line(first - 1).wrapped && guard < kMaxLogicalLines; ++guard)
        --first;
    size_t last = line;
    for (int guard = 0; last + 1 < m_screen.lineCount() && m_screen.line(last).wrapped && guard < kMaxLogicalLines; ++guard)
        ++last;
    struct Where {
        size_t line;
        int col;
    };
    QString text;
    std::vector<Where> where;
    qsizetype hover = -1;
    for (size_t l = first; l <= last; ++l) {
        const term::Line &ln = m_screen.line(l);
        for (size_t i = 0; i < ln.cells.size(); ++i) {
            const Cell &cc = ln.cells[i];
            if (cc.width == 0)
                continue;
            const char32_t ch = cc.ch ? cc.ch : U' ';
            const QString piece = QString::fromUcs4(&ch, 1);
            if (l == line && int(i) == hoverCol)
                hover = text.size();
            text += piece;
            for (qsizetype k = 0; k < piece.size(); ++k)
                where.push_back({l, int(i)});
        }
    }
    if (hover < 0)
        return {};

    auto make = [&](qsizetype from, qsizetype to, const QString &target) { // [from, to) of the text
        Link link;
        link.valid = true;
        link.startLine = where[size_t(from)].line;
        link.startCol = where[size_t(from)].col;
        const Where &end = where[size_t(to - 1)];
        link.endLine = end.line;
        link.endCol = end.col;
        if (m_screen.line(end.line).cells[size_t(end.col)].width == 2)
            ++link.endCol;
        link.target = target;
        return link;
    };
    auto linkIdOf = [&](qsizetype i) { return m_screen.line(where[size_t(i)].line).cells[size_t(where[size_t(i)].col)].link; };

    // A link a program wrote.
    const uint32_t id = linkIdOf(hover);
    if (id) {
        qsizetype lo = hover, hi = hover;
        while (lo > 0 && linkIdOf(lo - 1) == id)
            --lo;
        while (hi + 1 < qsizetype(where.size()) && linkIdOf(hi + 1) == id)
            ++hi;
        const QUrl url(QString::fromStdString(m_screen.linkTarget(id)));
        if (!openable(url))
            return {};
        if (url.isLocalFile()) {
            const QFileInfo info(url.toLocalFile());
            if (!info.isFile())
                return {};
            Link link = make(lo, hi + 1, info.absoluteFilePath());
            link.isFile = true;
            return link;
        }
        return make(lo, hi + 1, url.toString());
    }

    // An address.
    static const QRegularExpression urlRe(QStringLiteral(R"((?:https?|ftp)://[^\s<>"'`]+|mailto:[^\s<>"'`]+)"));
    for (auto it = urlRe.globalMatch(text); it.hasNext();) {
        const QRegularExpressionMatch m = it.next();
        qsizetype from = m.capturedStart();
        qsizetype to = m.capturedEnd();
        // Punctuation that ends a sentence, and a closing bracket nothing opened, is not part of it.
        while (to > from) {
            const QChar c = text.at(to - 1);
            const QString body = text.mid(from, to - from);
            bool drop = QStringLiteral(".,;:!?'\"").contains(c);
            if (!drop && c == QLatin1Char(')'))
                drop = body.count(QLatin1Char(')')) > body.count(QLatin1Char('('));
            if (!drop && c == QLatin1Char(']'))
                drop = body.count(QLatin1Char(']')) > body.count(QLatin1Char('['));
            if (!drop && (c == QLatin1Char('}') || c == QLatin1Char('>')))
                drop = true;
            if (!drop)
                break;
            --to;
        }
        if (hover < from || hover >= to)
            continue;
        const QUrl url(text.mid(from, to - from));
        if (!openable(url))
            return {};
        return make(from, to, url.toString());
    }

    // A file that exists, with ":line" and ":column" after it when the output has them.
    static const QRegularExpression fileRe(
        QStringLiteral(R"((?<![\w./~@+-])((?:~/|\.{1,2}/|/)?(?:[\w.@+-]+/)*[\w.@+-]+)(?::(\d+))?(?::(\d+))?)"));
    for (auto it = fileRe.globalMatch(text); it.hasNext();) {
        const QRegularExpressionMatch m = it.next();
        const qsizetype from = m.capturedStart(1);
        const qsizetype to = m.capturedEnd(3) >= 0 ? m.capturedEnd(3) : (m.capturedEnd(2) >= 0 ? m.capturedEnd(2) : m.capturedEnd(1));
        if (hover < from || hover >= to)
            continue;
        QString path = m.captured(1);
        if (path.startsWith(QLatin1String("~/")))
            path = QDir::homePath() + path.mid(1);
        else if (!path.startsWith(QLatin1Char('/')))
            path = QDir(currentDirectory()).filePath(path);
        const QFileInfo info(path);
        if (!info.isFile())
            return {};
        Link link = make(from, to, QDir::cleanPath(info.absoluteFilePath()));
        link.isFile = true;
        link.line = m.captured(2).isEmpty() ? 0 : std::max(0, m.captured(2).toInt() - 1);
        link.column = m.captured(3).isEmpty() ? 0 : std::max(0, m.captured(3).toInt() - 1);
        return link;
    }
    return {};
}

bool TerminalView::inHover(size_t line, int col) const
{
    if (!m_hover.valid)
        return false;
    if (line < m_hover.startLine || line > m_hover.endLine)
        return false;
    if (line == m_hover.startLine && col < m_hover.startCol)
        return false;
    if (line == m_hover.endLine && col > m_hover.endCol)
        return false;
    return true;
}

void TerminalView::updateHover(const QPoint &pos, Qt::KeyboardModifiers modifiers)
{
    Link next;
    if ((modifiers & Qt::ControlModifier) && !mouseReporting(modifiers) && !m_selecting &&
        viewport()->rect().contains(pos) && m_screen.lineCount() > 0) {
        size_t line;
        int col;
        cellAt(pos, &line, &col);
        next = linkAt(line, col);
    }
    if (next == m_hover)
        return;
    m_hover = next;
    viewport()->setCursor(next.valid ? Qt::PointingHandCursor : Qt::IBeamCursor);
    viewport()->setToolTip(next.valid ? (next.isFile ? QStringLiteral("Ctrl+click to open %1").arg(next.target)
                                                     : QStringLiteral("Ctrl+click to open %1").arg(next.target))
                                      : QString());
    viewport()->update();
}

void TerminalView::clearHover()
{
    if (!m_hover.valid)
        return;
    m_hover = {};
    viewport()->setCursor(Qt::IBeamCursor);
    viewport()->setToolTip(QString());
    viewport()->update();
}

void TerminalView::keyReleaseEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Control)
        updateHover(viewport()->mapFromGlobal(QCursor::pos()), event->modifiers());
    QAbstractScrollArea::keyReleaseEvent(event);
}

bool TerminalView::viewportEvent(QEvent *event)
{
    if (event->type() == QEvent::Leave)
        clearHover();
    return QAbstractScrollArea::viewportEvent(event);
}

void TerminalView::activateLink(const Link &link)
{
    if (link.isFile)
        emit fileRequested(link.target, link.line, link.column);
    else
        emit urlRequested(QUrl(link.target));
}
