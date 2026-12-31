#include "Screen.h"

#include <algorithm>

namespace term {

namespace {

struct Range {
    char32_t lo;
    char32_t hi;
};

// Zero width: combining marks, joiners, variation selectors.
constexpr Range kZero[] = {
    {0x0300, 0x036F}, {0x0483, 0x0489}, {0x0591, 0x05BD}, {0x05BF, 0x05BF}, {0x05C1, 0x05C2}, {0x05C4, 0x05C5},
    {0x05C7, 0x05C7}, {0x0610, 0x061A}, {0x064B, 0x065F}, {0x0670, 0x0670}, {0x06D6, 0x06DC}, {0x06DF, 0x06E4},
    {0x06E7, 0x06E8}, {0x06EA, 0x06ED}, {0x0711, 0x0711}, {0x0730, 0x074A}, {0x07A6, 0x07B0}, {0x0900, 0x0902},
    {0x093A, 0x093A}, {0x093C, 0x093C}, {0x0941, 0x0948}, {0x094D, 0x094D}, {0x0951, 0x0957}, {0x0E31, 0x0E31},
    {0x0E34, 0x0E3A}, {0x0E47, 0x0E4E}, {0x1AB0, 0x1AFF}, {0x1DC0, 0x1DFF}, {0x200B, 0x200F}, {0x2028, 0x202E},
    {0x2060, 0x2064}, {0x20D0, 0x20FF}, {0xFE00, 0xFE0F}, {0xFE20, 0xFE2F}, {0xFEFF, 0xFEFF}, {0xE0100, 0xE01EF},
};

// Two columns wide: East Asian wide and fullwidth forms, and emoji.
constexpr Range kWide[] = {
    {0x1100, 0x115F},   {0x231A, 0x231B},   {0x2329, 0x232A},   {0x23E9, 0x23EC},   {0x23F0, 0x23F0},
    {0x23F3, 0x23F3},   {0x25FD, 0x25FE},   {0x2614, 0x2615},   {0x2648, 0x2653},   {0x267F, 0x267F},
    {0x2693, 0x2693},   {0x26A1, 0x26A1},   {0x26AA, 0x26AB},   {0x26BD, 0x26BE},   {0x26C4, 0x26C5},
    {0x26CE, 0x26CE},   {0x26D4, 0x26D4},   {0x26EA, 0x26EA},   {0x26F2, 0x26F3},   {0x26F5, 0x26F5},
    {0x26FA, 0x26FA},   {0x26FD, 0x26FD},   {0x2705, 0x2705},   {0x270A, 0x270B},   {0x2728, 0x2728},
    {0x274C, 0x274C},   {0x274E, 0x274E},   {0x2753, 0x2755},   {0x2757, 0x2757},   {0x2795, 0x2797},
    {0x27B0, 0x27B0},   {0x27BF, 0x27BF},   {0x2B1B, 0x2B1C},   {0x2B50, 0x2B50},   {0x2B55, 0x2B55},
    {0x2E80, 0x303E},   {0x3041, 0x33FF},   {0x3400, 0x4DBF},   {0x4E00, 0x9FFF},   {0xA000, 0xA4CF},
    {0xA960, 0xA97F},   {0xAC00, 0xD7A3},   {0xF900, 0xFAFF},   {0xFE10, 0xFE19},   {0xFE30, 0xFE6F},
    {0xFF00, 0xFF60},   {0xFFE0, 0xFFE6},   {0x1F004, 0x1F004}, {0x1F0CF, 0x1F0CF}, {0x1F18E, 0x1F18E},
    {0x1F191, 0x1F19A}, {0x1F200, 0x1F320}, {0x1F32D, 0x1F335}, {0x1F337, 0x1F37C}, {0x1F37E, 0x1F393},
    {0x1F3A0, 0x1F3CA}, {0x1F3CF, 0x1F3D3}, {0x1F3E0, 0x1F3F0}, {0x1F3F4, 0x1F3F4}, {0x1F3F8, 0x1F43E},
    {0x1F440, 0x1F440}, {0x1F442, 0x1F4FC}, {0x1F4FF, 0x1F53D}, {0x1F54B, 0x1F54E}, {0x1F550, 0x1F567},
    {0x1F57A, 0x1F57A}, {0x1F595, 0x1F596}, {0x1F5A4, 0x1F5A4}, {0x1F5FB, 0x1F64F}, {0x1F680, 0x1F6C5},
    {0x1F6CC, 0x1F6CC}, {0x1F6D0, 0x1F6D2}, {0x1F6D5, 0x1F6D7}, {0x1F6EB, 0x1F6EC}, {0x1F6F4, 0x1F6FC},
    {0x1F7E0, 0x1F7EB}, {0x1F90C, 0x1F93A}, {0x1F93C, 0x1F945}, {0x1F947, 0x1F9FF}, {0x1FA70, 0x1FAFF},
    {0x20000, 0x2FFFD}, {0x30000, 0x3FFFD},
};

template<size_t N>
bool inRanges(const Range (&table)[N], char32_t cp)
{
    size_t lo = 0, hi = N;
    while (lo < hi) {
        const size_t mid = (lo + hi) / 2;
        if (cp < table[mid].lo)
            hi = mid;
        else if (cp > table[mid].hi)
            lo = mid + 1;
        else
            return true;
    }
    return false;
}

// DEC special graphics: 0x5f..0x7e.
char32_t lineDrawing(char32_t c)
{
    static const char32_t map[] = {
        U' ',    // 5f
        U'\u25C6', U'\u2592', U'\u2409', U'\u240C', U'\u240D', U'\u240A', U'\u00B0', U'\u00B1', U'\u2424',
        U'\u240B', U'\u2518', U'\u2510', U'\u250C', U'\u2514', U'\u253C', U'\u23BA', U'\u23BB', U'\u2500',
        U'\u23BC', U'\u23BD', U'\u251C', U'\u2524', U'\u2534', U'\u252C', U'\u2502', U'\u2264', U'\u2265',
        U'\u03C0', U'\u2260', U'\u00A3', U'\u00B7',
    };
    if (c >= 0x5f && c <= 0x7e)
        return map[c - 0x5f];
    return c;
}

void appendUtf8(std::string &out, char32_t cp)
{
    if (cp < 0x80) {
        out += char(cp);
    } else if (cp < 0x800) {
        out += char(0xC0 | (cp >> 6));
        out += char(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += char(0xE0 | (cp >> 12));
        out += char(0x80 | ((cp >> 6) & 0x3F));
        out += char(0x80 | (cp & 0x3F));
    } else {
        out += char(0xF0 | (cp >> 18));
        out += char(0x80 | ((cp >> 12) & 0x3F));
        out += char(0x80 | ((cp >> 6) & 0x3F));
        out += char(0x80 | (cp & 0x3F));
    }
}

constexpr int kMaxParam = 65535;
constexpr size_t kMaxParams = 32;
constexpr size_t kMaxOsc = 4096;
constexpr size_t kMaxClipboard = size_t(1) << 20;           // bytes a program may put on the clipboard
constexpr size_t kMaxClipboardOsc = kMaxClipboard / 3 * 4 + 64; // the same, as base64 with its "52;c;" prefix
constexpr size_t kMaxLinkLength = 2048;
constexpr size_t kMaxLinks = 4096; // distinct addresses kept per screen
constexpr int kMaxDimension = 2000;
} // namespace

int charWidth(char32_t cp)
{
    if (cp < 0x300)
        return 1;
    if (inRanges(kZero, cp))
        return 0;
    if (inRanges(kWide, cp))
        return 2;
    return 1;
}

Screen::Screen(int cols, int rows, size_t scrollbackLimit)
    : m_cols(std::clamp(cols, 1, kMaxDimension)),
      m_rows(std::clamp(rows, 1, kMaxDimension)),
      m_scrollbackLimit(scrollbackLimit)
{
    m_bottom = m_rows - 1;
    m_rowsData.assign(size_t(m_rows), blankLine());
    m_otherRows.assign(size_t(m_rows), blankLine());
    m_tabs.assign(size_t(m_cols), false);
    for (int i = 8; i < m_cols; i += 8)
        m_tabs[size_t(i)] = true;
}

Cell Screen::blankCell() const
{
    Cell c;
    c.attr.bg = m_attr.bg; // erasing paints with the current background
    return c;
}

Line Screen::blankLine() const
{
    Line l;
    l.cells.assign(size_t(m_cols), blankCell());
    return l;
}

const Cell &Screen::cell(int row, int col) const
{
    return gridLine(std::clamp(row, 0, m_rows - 1)).cells[size_t(std::clamp(col, 0, m_cols - 1))];
}

const Line &Screen::line(size_t index) const
{
    const size_t back = scrollbackSize();
    if (index < back)
        return m_scrollback[index];
    return gridLine(int(std::min(index - back, size_t(m_rows - 1))));
}

int Screen::param(size_t i, int fallback) const
{
    if (i < m_params.size() && m_params[i] >= 0)
        return m_params[i];
    return fallback;
}

void Screen::reply(const std::string &s) const
{
    if (onReply)
        onReply(s);
}

// ---- parser -------------------------------------------------------------------

void Screen::feed(const char *data, size_t size)
{
    for (size_t i = 0; i < size; ++i)
        feedByte(static_cast<unsigned char>(data[i]));
}

void Screen::feedByte(unsigned char c)
{
    switch (m_state) {
    case State::Ground:
        ground(c);
        return;
    case State::Osc:
        if (c == 0x07) { // BEL ends it too
            dispatchOsc();
            m_state = State::Ground;
        } else if (c == 0x1B) {
            m_state = State::OscEsc;
        } else if (c == 0x18 || c == 0x1A) {
            m_state = State::Ground;
        } else if (m_osc.size() < (m_osc.starts_with("52;") ? kMaxClipboardOsc : kMaxOsc)) {
            m_osc += char(c);
        } else {
            m_oscOverflow = true;
        }
        return;
    case State::OscEsc:
        if (c == '\\') {
            dispatchOsc();
            m_state = State::Ground;
        } else {
            m_state = State::Ground; // ESC and something else: the string is abandoned
            if (c != 0x1B)
                ground(c);
            else
                m_state = State::Escape;
        }
        return;
    case State::StringIgnore:
        if (c == 0x1B)
            m_state = State::StringIgnoreEsc;
        else if (c == 0x07 || c == 0x18 || c == 0x1A)
            m_state = State::Ground;
        return;
    case State::StringIgnoreEsc:
        m_state = c == '\\' ? State::Ground : (c == 0x1B ? State::StringIgnoreEsc : State::StringIgnore);
        return;
    default:
        break;
    }

    // Controls act at once inside an escape sequence, except ESC (starts over)
    // and CAN / SUB (give up).
    if (c < 0x20) {
        if (c == 0x1B) {
            m_state = State::Escape;
        } else if (c == 0x18 || c == 0x1A) {
            m_state = State::Ground;
        } else {
            control(c);
        }
        return;
    }
    if (c == 0x7F)
        return;

    switch (m_state) {
    case State::Escape:
        escape(c);
        break;
    case State::EscapeIntermediate:
        m_state = State::Ground; // ESC # 8, ESC % G ... : consumed, ignored
        break;
    case State::Charset:
        if (m_charsetSlot == '(')
            m_g0 = char(c);
        else if (m_charsetSlot == ')')
            m_g1 = char(c);
        m_state = State::Ground;
        break;
    case State::Csi:
    case State::CsiIgnore:
        csiByte(c);
        break;
    default:
        break;
    }
}

void Screen::ground(unsigned char c)
{
    if (m_utf8Left > 0) {
        if ((c & 0xC0) == 0x80) {
            m_utf8 = (m_utf8 << 6) | (c & 0x3F);
            if (--m_utf8Left == 0) {
                char32_t cp = m_utf8;
                // overlong forms, surrogates and out-of-range values are not characters
                const bool bad = cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF) || cp < 0x80;
                put(bad ? U'\uFFFD' : cp);
            }
            return;
        }
        // The sequence was cut short: one replacement character, then this byte on its own.
        m_utf8Left = 0;
        put(U'\uFFFD');
    }
    if (c < 0x20) {
        if (c == 0x1B)
            m_state = State::Escape;
        else
            control(c);
    } else if (c < 0x7F) {
        put(c);
    } else if (c == 0x7F) {
        // DEL is ignored
    } else if (c >= 0xC2 && c <= 0xDF) {
        m_utf8 = c & 0x1F;
        m_utf8Left = 1;
    } else if (c >= 0xE0 && c <= 0xEF) {
        m_utf8 = c & 0x0F;
        m_utf8Left = 2;
    } else if (c >= 0xF0 && c <= 0xF4) {
        m_utf8 = c & 0x07;
        m_utf8Left = 3;
    } else {
        put(U'\uFFFD'); // a stray continuation byte or an invalid lead byte
    }
}

void Screen::control(unsigned char c)
{
    switch (c) {
    case 0x07:
        if (onBell)
            onBell();
        break;
    case 0x08:
        if (m_cursor.col > 0)
            --m_cursor.col;
        m_wrapNext = false;
        break;
    case 0x09:
        tab(1);
        break;
    case 0x0A:
    case 0x0B:
    case 0x0C:
        lineFeed();
        break;
    case 0x0D:
        carriageReturn();
        break;
    case 0x0E:
        m_charset = 1;
        break;
    case 0x0F:
        m_charset = 0;
        break;
    default:
        break;
    }
}

void Screen::escape(unsigned char c)
{
    m_state = State::Ground;
    switch (c) {
    case '[':
        m_state = State::Csi;
        m_params.clear();
        m_colon.clear();
        m_paramOpen = false;
        m_csiPrefix = 0;
        m_csiIntermediate = 0;
        m_osc.clear(); // reused as the parameter text
        break;
    case ']':
        m_state = State::Osc;
        m_osc.clear();
        m_oscOverflow = false;
        break;
    case 'P':
    case 'X':
    case '^':
    case '_':
        m_state = State::StringIgnore;
        break;
    case '(':
    case ')':
    case '*':
    case '+':
        m_charsetSlot = char(c);
        m_state = State::Charset;
        break;
    case ' ':
    case '#':
    case '%':
        m_state = State::EscapeIntermediate;
        break;
    case '7':
        saveCursor();
        break;
    case '8':
        restoreCursor();
        break;
    case 'D':
        lineFeed();
        break;
    case 'E':
        carriageReturn();
        lineFeed();
        break;
    case 'H':
        m_tabs[size_t(m_cursor.col)] = true;
        break;
    case 'M':
        reverseIndex();
        break;
    case 'c':
        reset();
        break;
    case '=':
        m_appKeypad = true;
        break;
    case '>':
        m_appKeypad = false;
        break;
    default:
        break;
    }
}

void Screen::csiByte(unsigned char c)
{
    if (m_state == State::CsiIgnore) {
        if (c >= 0x40 && c <= 0x7E)
            m_state = State::Ground;
        return;
    }
    if ((c >= '0' && c <= '9') || c == ';' || c == ':') {
        if (m_osc.size() < 256)
            m_osc += char(c);
        m_paramOpen = true;
        return;
    }
    if (c >= 0x3C && c <= 0x3F) { // < = > ?
        if (m_paramOpen || m_csiPrefix || m_csiIntermediate) {
            m_state = State::CsiIgnore;
            return;
        }
        m_csiPrefix = char(c);
        return;
    }
    if (c >= 0x20 && c <= 0x2F) {
        m_csiIntermediate = char(c);
        return;
    }
    if (c >= 0x40 && c <= 0x7E) {
        // split the parameter text
        m_params.clear();
        m_colon.clear();
        if (m_paramOpen) {
            int value = -1;
            bool colon = false;
            bool any = false;
            auto push = [&] {
                if (m_params.size() < kMaxParams) {
                    m_params.push_back(value);
                    m_colon.push_back(colon);
                }
            };
            for (char ch : m_osc) {
                if (ch == ';' || ch == ':') {
                    push();
                    value = -1;
                    colon = ch == ':';
                    any = false;
                } else {
                    value = std::min(kMaxParam, (value < 0 ? 0 : value) * 10 + (ch - '0'));
                    any = true;
                }
            }
            (void)any;
            push();
        }
        m_osc.clear();
        m_state = State::Ground;
        dispatchCsi(c);
        return;
    }
    m_state = State::CsiIgnore;
}

const std::string &Screen::linkTarget(uint32_t id) const
{
    static const std::string none;
    return id >= 1 && id <= m_links.size() ? m_links[id - 1] : none;
}

void Screen::dispatchOsc()
{
    // "<number>;<text>"
    const size_t semi = m_osc.find(';');
    if (semi == std::string::npos) {
        m_osc.clear();
        return;
    }
    const std::string number = m_osc.substr(0, semi);
    if (number == "52") {
        dispatchClipboard(semi);
    } else if (number == "8") {
        // "8;params;address": an empty address ends the link
        const size_t second = m_osc.find(';', semi + 1);
        std::string address = second == std::string::npos ? std::string() : m_osc.substr(second + 1);
        if (address.size() > kMaxLinkLength ||
            std::any_of(address.begin(), address.end(), [](unsigned char ch) { return ch < 0x20 || ch == 0x7F; }))
            address.clear(); // not worth following
        if (address.empty()) {
            m_link = 0;
        } else {
            auto it = std::find(m_links.begin(), m_links.end(), address);
            if (it != m_links.end()) {
                m_link = uint32_t(it - m_links.begin()) + 1;
            } else if (m_links.size() < kMaxLinks) {
                m_links.push_back(address);
                m_link = uint32_t(m_links.size());
            } else {
                m_link = 0;
            }
        }
    } else if (number == "0" || number == "2") {
        std::string title = m_osc.substr(semi + 1);
        // control characters have no place in a title
        title.erase(std::remove_if(title.begin(), title.end(), [](unsigned char ch) { return ch < 0x20 || ch == 0x7F; }),
                    title.end());
        if (title != m_title) {
            m_title = title;
            if (onTitleChanged)
                onTitleChanged();
        }
    }
    m_osc.clear();
}

// Standard base64 (with or without padding). Anything else is an error: nothing is kept.
static bool decodeBase64(const std::string &in, std::string &out)
{
    out.clear();
    out.reserve(in.size() / 4 * 3 + 3);
    uint32_t acc = 0;
    int bits = 0;
    size_t pad = 0;
    for (unsigned char ch : in) {
        int v;
        if (ch >= 'A' && ch <= 'Z')
            v = ch - 'A';
        else if (ch >= 'a' && ch <= 'z')
            v = ch - 'a' + 26;
        else if (ch >= '0' && ch <= '9')
            v = ch - '0' + 52;
        else if (ch == '+')
            v = 62;
        else if (ch == '/')
            v = 63;
        else if (ch == '=') {
            ++pad;
            continue;
        } else {
            return false;
        }
        if (pad > 0)
            return false; // data after the padding
        acc = (acc << 6) | uint32_t(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out += char((acc >> bits) & 0xFF);
        }
    }
    if (pad > 2 || (pad > 0 && (in.size() % 4) != 0)) {
        out.clear();
        return false;
    }
    if (bits >= 6) { // a lone sextet cannot be a byte
        out.clear();
        return false;
    }
    return true;
}

// "52;<targets>;<base64>": a program puts text on the clipboard. A "?" asks for the
// clipboard's content; that is never answered, since any program in the terminal
// (an ssh session, say) could then read what the user copied.
void Screen::dispatchClipboard(size_t firstSemicolon)
{
    const size_t second = m_osc.find(';', firstSemicolon + 1);
    if (second == std::string::npos || m_oscOverflow || !onClipboard)
        return;
    const std::string targets = m_osc.substr(firstSemicolon + 1, second - firstSemicolon - 1);
    const std::string data = m_osc.substr(second + 1);
    if (data.empty() || data == "?")
        return;
    std::string decoded;
    if (!decodeBase64(data, decoded) || decoded.empty() || decoded.size() > kMaxClipboard)
        return;
    onClipboard(targets, std::move(decoded));
}

void Screen::dispatchCsi(unsigned char final)
{
    const int n = std::max(1, param(0, 1));
    const bool plain = m_csiPrefix == 0 && m_csiIntermediate == 0;

    if (m_csiPrefix == '?') {
        if (final == 'h' || final == 'l') {
            for (size_t i = 0; i < std::max<size_t>(1, m_params.size()); ++i)
                setPrivateMode(param(i, 0), final == 'h');
        }
        return;
    }
    if (m_csiPrefix == '>') {
        if (final == 'c')
            reply("\x1b[>0;0;0c");
        return;
    }
    if (m_csiPrefix != 0)
        return;

    if (m_csiIntermediate == ' ') {
        if (final == 'q') {
            const int style = param(0, 0);
            m_cursorStyle = style <= 2 ? CursorStyle::Block : (style <= 4 ? CursorStyle::Underline : CursorStyle::Bar);
            touch();
        }
        return;
    }
    if (m_csiIntermediate == '!') {
        if (final == 'p')
            reset();
        return;
    }
    if (!plain)
        return;

    switch (final) {
    case '@':
        insertChars(n);
        break;
    case 'A': {
        const int limit = m_cursor.row >= m_top ? m_top : 0;
        m_cursor.row = std::max(limit, m_cursor.row - n);
        m_wrapNext = false;
        break;
    }
    case 'B':
    case 'e': {
        const int limit = m_cursor.row <= m_bottom ? m_bottom : m_rows - 1;
        m_cursor.row = std::min(limit, m_cursor.row + n);
        m_wrapNext = false;
        break;
    }
    case 'C':
    case 'a':
        m_cursor.col = std::min(m_cols - 1, m_cursor.col + n);
        m_wrapNext = false;
        break;
    case 'D':
        m_cursor.col = std::max(0, m_cursor.col - n);
        m_wrapNext = false;
        break;
    case 'E':
        m_cursor.row = std::min(m_rows - 1, m_cursor.row + n);
        carriageReturn();
        break;
    case 'F':
        m_cursor.row = std::max(0, m_cursor.row - n);
        carriageReturn();
        break;
    case 'G':
    case '`':
        m_cursor.col = std::clamp(n - 1, 0, m_cols - 1);
        m_wrapNext = false;
        break;
    case 'H':
    case 'f':
        moveTo(std::max(1, param(0, 1)) - 1 + originTop(), std::max(1, param(1, 1)) - 1);
        break;
    case 'I':
        tab(n);
        break;
    case 'J':
        eraseInDisplay(param(0, 0));
        break;
    case 'K':
        eraseInLine(param(0, 0));
        break;
    case 'L':
        insertLines(n);
        break;
    case 'M':
        deleteLines(n);
        break;
    case 'P':
        deleteChars(n);
        break;
    case 'S':
        scrollUp(m_top, m_bottom, n);
        touch();
        break;
    case 'T':
        scrollDown(m_top, m_bottom, n);
        touch();
        break;
    case 'X':
        eraseCells(m_cursor.row, m_cursor.col, m_cursor.col + n);
        break;
    case 'Z':
        backTab(n);
        break;
    case 'b':
        if (m_lastChar) {
            const int count = std::min(n, 10000);
            for (int i = 0; i < count; ++i)
                put(m_lastChar);
        }
        break;
    case 'c':
        if (param(0, 0) == 0)
            reply("\x1b[?62;c");
        break;
    case 'd':
        moveTo(std::max(1, param(0, 1)) - 1 + originTop(), m_cursor.col);
        break;
    case 'g':
        if (param(0, 0) == 0)
            m_tabs[size_t(m_cursor.col)] = false;
        else if (param(0, 0) == 3)
            std::fill(m_tabs.begin(), m_tabs.end(), false);
        break;
    case 'h':
    case 'l':
        setMode(final == 'h');
        break;
    case 'm':
        sgr();
        break;
    case 'n':
        if (param(0, 0) == 5) {
            reply("\x1b[0n");
        } else if (param(0, 0) == 6) {
            const int row = m_cursor.row - originTop() + 1;
            reply("\x1b[" + std::to_string(row) + ";" + std::to_string(m_cursor.col + 1) + "R");
        }
        break;
    case 'r': {
        const int top = std::max(1, param(0, 1)) - 1;
        const int bottom = std::min(m_rows, param(1, m_rows) <= 0 ? m_rows : param(1, m_rows)) - 1;
        if (top < bottom) {
            m_top = top;
            m_bottom = bottom;
            moveTo(originTop(), 0);
        }
        break;
    }
    case 's':
        saveCursor();
        break;
    case 'u':
        restoreCursor();
        break;
    case 't':
        if (param(0, 0) == 18)
            reply("\x1b[8;" + std::to_string(m_rows) + ";" + std::to_string(m_cols) + "t");
        break;
    default:
        break;
    }
}

void Screen::setMode(bool on)
{
    for (size_t i = 0; i < std::max<size_t>(1, m_params.size()); ++i) {
        if (param(i, 0) == 4)
            m_insertMode = on;
    }
}

void Screen::setPrivateMode(int mode, bool on)
{
    switch (mode) {
    case 1:
        m_appCursorKeys = on;
        break;
    case 6:
        m_origin = on;
        moveTo(originTop(), 0);
        break;
    case 7:
        m_autoWrap = on;
        if (!on)
            m_wrapNext = false;
        break;
    case 25:
        m_cursorVisible = on;
        touch();
        break;
    case 47:
    case 1047:
        if (on)
            enterAlt(false);
        else
            leaveAlt(false);
        break;
    case 1049:
        if (on)
            enterAlt(true);
        else
            leaveAlt(true);
        break;
    case 66:
        m_appKeypad = on;
        break;
    case 1000:
        if (on)
            m_mouseMode = MouseMode::Press;
        else if (m_mouseMode == MouseMode::Press)
            m_mouseMode = MouseMode::None;
        break;
    case 1002:
        if (on)
            m_mouseMode = MouseMode::Drag;
        else if (m_mouseMode == MouseMode::Drag)
            m_mouseMode = MouseMode::None;
        break;
    case 1003:
        if (on)
            m_mouseMode = MouseMode::Motion;
        else if (m_mouseMode == MouseMode::Motion)
            m_mouseMode = MouseMode::None;
        break;
    case 1004:
        m_focusEvents = on;
        break;
    case 1006:
        m_mouseSgr = on;
        break;
    case 2004:
        m_bracketedPaste = on;
        break;
    default:
        break;
    }
}

void Screen::sgr()
{
    if (m_params.empty()) {
        m_attr = Attr{};
        return;
    }
    auto channel = [](int v) { return v < 0 ? 0 : std::min(v, 255); };
    for (size_t i = 0; i < m_params.size(); ++i) {
        const int p = m_params[i] < 0 ? 0 : m_params[i];
        switch (p) {
        case 0:
            m_attr = Attr{};
            break;
        case 1:
            m_attr.flags |= Bold;
            break;
        case 2:
            m_attr.flags |= Dim;
            break;
        case 3:
            m_attr.flags |= Italic;
            break;
        case 4:
            // 4:0 is "no underline", 4:1..5 are styles of it
            if (i + 1 < m_params.size() && m_colon[i + 1]) {
                if (m_params[i + 1] == 0)
                    m_attr.flags &= uint16_t(~Underline);
                else
                    m_attr.flags |= Underline;
                ++i;
            } else {
                m_attr.flags |= Underline;
            }
            break;
        case 5:
        case 6:
            m_attr.flags |= Blink;
            break;
        case 7:
            m_attr.flags |= Inverse;
            break;
        case 8:
            m_attr.flags |= Hidden;
            break;
        case 9:
            m_attr.flags |= Strike;
            break;
        case 21:
            m_attr.flags |= Underline;
            break;
        case 22:
            m_attr.flags &= uint16_t(~(Bold | Dim));
            break;
        case 23:
            m_attr.flags &= uint16_t(~Italic);
            break;
        case 24:
            m_attr.flags &= uint16_t(~Underline);
            break;
        case 25:
            m_attr.flags &= uint16_t(~Blink);
            break;
        case 27:
            m_attr.flags &= uint16_t(~Inverse);
            break;
        case 28:
            m_attr.flags &= uint16_t(~Hidden);
            break;
        case 29:
            m_attr.flags &= uint16_t(~Strike);
            break;
        case 38:
        case 48: {
            Color &target = p == 38 ? m_attr.fg : m_attr.bg;
            if (i + 1 >= m_params.size())
                break;
            const int mode = m_params[i + 1];
            if (mode == 5) {
                if (i + 2 < m_params.size())
                    target = Color::index(channel(m_params[i + 2]));
                i += 2;
            } else if (mode == 2) {
                if (m_colon[i + 1]) {
                    // 38:2:r:g:b or 38:2::r:g:b (with a colour space id)
                    size_t count = 0;
                    while (i + 1 + count < m_params.size() && m_colon[i + 1 + count])
                        ++count;
                    const size_t first = count >= 5 ? i + 3 : i + 2; // after "2" (and the id)
                    if (first + 2 < m_params.size())
                        target = Color::rgb(channel(m_params[first]), channel(m_params[first + 1]), channel(m_params[first + 2]));
                    i += count;
                } else {
                    if (i + 4 < m_params.size())
                        target = Color::rgb(channel(m_params[i + 2]), channel(m_params[i + 3]), channel(m_params[i + 4]));
                    i += 4;
                }
            } else {
                ++i;
            }
            break;
        }
        case 39:
            m_attr.fg = Color{};
            break;
        case 49:
            m_attr.bg = Color{};
            break;
        default:
            if (p >= 30 && p <= 37)
                m_attr.fg = Color::index(p - 30);
            else if (p >= 40 && p <= 47)
                m_attr.bg = Color::index(p - 40);
            else if (p >= 90 && p <= 97)
                m_attr.fg = Color::index(p - 90 + 8);
            else if (p >= 100 && p <= 107)
                m_attr.bg = Color::index(p - 100 + 8);
            break;
        }
    }
}

// ---- grid ---------------------------------------------------------------------

void Screen::fixWideAt(int row, int col)
{
    Line &l = gridLine(row);
    if (col < 0 || col >= m_cols)
        return;
    Cell &c = l.cells[size_t(col)];
    if (c.width == 0 && col > 0) {
        Cell &left = l.cells[size_t(col - 1)];
        if (left.width == 2)
            left = Cell{};
    } else if (c.width == 2 && col + 1 < m_cols) {
        Cell &right = l.cells[size_t(col + 1)];
        if (right.width == 0)
            right = Cell{};
    }
}

void Screen::put(char32_t cp)
{
    const char charsetNow = m_charset == 0 ? m_g0 : m_g1;
    if (charsetNow == '0')
        cp = lineDrawing(cp);
    const int w = charWidth(cp);
    if (w == 0)
        return; // combining marks are not drawn

    if (m_wrapNext && m_autoWrap) {
        gridLine(m_cursor.row).wrapped = true;
        carriageReturn();
        lineFeed();
    }
    m_wrapNext = false;
    if (w == 2 && m_cursor.col == m_cols - 1) {
        if (!m_autoWrap)
            return;
        fixWideAt(m_cursor.row, m_cursor.col);
        gridLine(m_cursor.row).cells[size_t(m_cursor.col)] = blankCell();
        gridLine(m_cursor.row).wrapped = true;
        carriageReturn();
        lineFeed();
    }
    if (m_insertMode)
        insertChars(w);

    Line &l = gridLine(m_cursor.row);
    fixWideAt(m_cursor.row, m_cursor.col);
    if (w == 2)
        fixWideAt(m_cursor.row, m_cursor.col + 1);
    Cell &c = l.cells[size_t(m_cursor.col)];
    c.ch = cp;
    c.attr = m_attr;
    c.link = m_link;
    c.width = uint8_t(w);
    if (w == 2 && m_cursor.col + 1 < m_cols) {
        Cell &right = l.cells[size_t(m_cursor.col + 1)];
        right.ch = U' ';
        right.attr = m_attr;
        right.link = m_link;
        right.width = 0;
    }
    m_lastChar = cp;
    m_cursor.col += w;
    if (m_cursor.col >= m_cols) {
        m_cursor.col = m_cols - 1;
        m_wrapNext = m_autoWrap;
    }
    touch();
}

void Screen::lineFeed()
{
    m_wrapNext = false;
    if (m_cursor.row == m_bottom)
        scrollUp(m_top, m_bottom, 1);
    else if (m_cursor.row < m_rows - 1)
        ++m_cursor.row;
    touch();
}

void Screen::reverseIndex()
{
    m_wrapNext = false;
    if (m_cursor.row == m_top)
        scrollDown(m_top, m_bottom, 1);
    else if (m_cursor.row > 0)
        --m_cursor.row;
    touch();
}

void Screen::scrollUp(int top, int bottom, int n)
{
    n = std::min(n, bottom - top + 1);
    if (n <= 0)
        return;
    if (!m_alt && top == 0 && !m_noScrollback) {
        for (int i = 0; i < n; ++i)
            m_scrollback.push_back(std::move(gridLine(i)));
        while (m_scrollback.size() > m_scrollbackLimit)
            m_scrollback.pop_front();
        // the moved-from lines are replaced below
    }
    auto first = m_rowsData.begin() + top;
    std::rotate(first, first + n, m_rowsData.begin() + bottom + 1);
    for (int i = bottom - n + 1; i <= bottom; ++i)
        gridLine(i) = blankLine();
}

void Screen::scrollDown(int top, int bottom, int n)
{
    n = std::min(n, bottom - top + 1);
    if (n <= 0)
        return;
    auto last = m_rowsData.begin() + bottom + 1;
    std::rotate(m_rowsData.begin() + top, last - n, last);
    for (int i = top; i < top + n; ++i)
        gridLine(i) = blankLine();
}

void Screen::moveTo(int row, int col)
{
    const int lo = originTop();
    const int hi = originBottom();
    m_cursor.row = std::clamp(row, lo, hi);
    m_cursor.col = std::clamp(col, 0, m_cols - 1);
    m_wrapNext = false;
}

void Screen::eraseCells(int row, int from, int to)
{
    from = std::clamp(from, 0, m_cols);
    to = std::clamp(to, 0, m_cols);
    if (from >= to)
        return;
    fixWideAt(row, from);
    fixWideAt(row, to - 1);
    Line &l = gridLine(row);
    const Cell blank = blankCell();
    for (int c = from; c < to; ++c)
        l.cells[size_t(c)] = blank;
    if (to == m_cols)
        l.wrapped = false;
    touch();
}

void Screen::eraseInDisplay(int mode)
{
    m_wrapNext = false;
    switch (mode) {
    case 0:
        eraseCells(m_cursor.row, m_cursor.col, m_cols);
        for (int r = m_cursor.row + 1; r < m_rows; ++r)
            gridLine(r) = blankLine();
        break;
    case 1:
        for (int r = 0; r < m_cursor.row; ++r)
            gridLine(r) = blankLine();
        eraseCells(m_cursor.row, 0, m_cursor.col + 1);
        break;
    case 2:
        for (int r = 0; r < m_rows; ++r)
            gridLine(r) = blankLine();
        break;
    case 3:
        m_scrollback.clear();
        break;
    default:
        break;
    }
    touch();
}

void Screen::eraseInLine(int mode)
{
    m_wrapNext = false;
    switch (mode) {
    case 0:
        eraseCells(m_cursor.row, m_cursor.col, m_cols);
        break;
    case 1:
        eraseCells(m_cursor.row, 0, m_cursor.col + 1);
        break;
    case 2:
        eraseCells(m_cursor.row, 0, m_cols);
        break;
    default:
        break;
    }
}

void Screen::insertLines(int n)
{
    if (m_cursor.row < m_top || m_cursor.row > m_bottom)
        return;
    scrollDown(m_cursor.row, m_bottom, n);
    carriageReturn();
    touch();
}

void Screen::deleteLines(int n)
{
    if (m_cursor.row < m_top || m_cursor.row > m_bottom)
        return;
    m_noScrollback = true; // deleted lines are gone, not scrolled off
    scrollUp(m_cursor.row, m_bottom, n);
    m_noScrollback = false;
    carriageReturn();
    touch();
}

void Screen::insertChars(int n)
{
    m_wrapNext = false;
    n = std::min(n, m_cols - m_cursor.col);
    if (n <= 0)
        return;
    fixWideAt(m_cursor.row, m_cursor.col);
    Line &l = gridLine(m_cursor.row);
    l.cells.insert(l.cells.begin() + m_cursor.col, size_t(n), blankCell());
    l.cells.resize(size_t(m_cols));
    // a wide character cut in half at the right edge
    if (l.cells.back().width == 2)
        l.cells.back() = blankCell();
    touch();
}

void Screen::deleteChars(int n)
{
    m_wrapNext = false;
    n = std::min(n, m_cols - m_cursor.col);
    if (n <= 0)
        return;
    fixWideAt(m_cursor.row, m_cursor.col);
    fixWideAt(m_cursor.row, m_cursor.col + n - 1);
    Line &l = gridLine(m_cursor.row);
    l.cells.erase(l.cells.begin() + m_cursor.col, l.cells.begin() + m_cursor.col + n);
    l.cells.resize(size_t(m_cols), blankCell());
    touch();
}

void Screen::tab(int n)
{
    m_wrapNext = false;
    for (int i = 0; i < n; ++i) {
        do {
            if (m_cursor.col >= m_cols - 1)
                break;
            ++m_cursor.col;
        } while (!m_tabs[size_t(m_cursor.col)]);
    }
}

void Screen::backTab(int n)
{
    m_wrapNext = false;
    for (int i = 0; i < n; ++i) {
        do {
            if (m_cursor.col <= 0)
                break;
            --m_cursor.col;
        } while (!m_tabs[size_t(m_cursor.col)]);
    }
}

void Screen::saveCursor()
{
    m_saved = Saved{m_cursor.row, m_cursor.col, m_attr, m_wrapNext, m_origin, m_charset, m_g0, m_g1};
}

void Screen::restoreCursor()
{
    const Saved &s = m_saved;
    m_cursor.row = std::clamp(s.row, 0, m_rows - 1);
    m_cursor.col = std::clamp(s.col, 0, m_cols - 1);
    m_attr = s.attr;
    m_wrapNext = s.wrapNext;
    m_origin = s.origin;
    m_charset = s.charset;
    m_g0 = s.g0;
    m_g1 = s.g1;
}

void Screen::enterAlt(bool saveCursorToo)
{
    if (m_alt)
        return;
    if (saveCursorToo)
        m_savedMain = Saved{m_cursor.row, m_cursor.col, m_attr, m_wrapNext, m_origin, m_charset, m_g0, m_g1};
    std::swap(m_rowsData, m_otherRows);
    m_alt = true;
    const Attr keep = m_attr;
    m_attr = Attr{}; // the alternate screen starts clear
    for (int r = 0; r < m_rows; ++r)
        gridLine(r) = blankLine();
    m_attr = keep;
    touch();
}

void Screen::leaveAlt(bool restoreCursorToo)
{
    if (!m_alt)
        return;
    std::swap(m_rowsData, m_otherRows);
    m_alt = false;
    if (restoreCursorToo) {
        const Saved s = m_saved;
        m_saved = m_savedMain;
        restoreCursor();
        m_saved = s;
    }
    m_cursor.row = std::clamp(m_cursor.row, 0, m_rows - 1);
    m_cursor.col = std::clamp(m_cursor.col, 0, m_cols - 1);
    touch();
}

void Screen::reset()
{
    if (m_alt)
        leaveAlt(false);
    m_attr = Attr{};
    m_link = 0;
    for (int r = 0; r < m_rows; ++r)
        gridLine(r) = blankLine();
    m_cursor = Cursor{};
    m_wrapNext = false;
    m_top = 0;
    m_bottom = m_rows - 1;
    m_tabs.assign(size_t(m_cols), false);
    for (int i = 8; i < m_cols; i += 8)
        m_tabs[size_t(i)] = true;
    m_saved = Saved{};
    m_g0 = m_g1 = 'B';
    m_charset = 0;
    m_origin = false;
    m_autoWrap = true;
    m_insertMode = false;
    m_cursorVisible = true;
    m_cursorStyle = CursorStyle::Block;
    m_appCursorKeys = false;
    m_appKeypad = false;
    m_bracketedPaste = false;
    m_focusEvents = false;
    m_mouseMode = MouseMode::None;
    m_mouseSgr = false;
    touch();
}

void Screen::resize(int cols, int rows)
{
    cols = std::clamp(cols, 1, kMaxDimension);
    rows = std::clamp(rows, 1, kMaxDimension);
    if (cols == m_cols && rows == m_rows)
        return;

    // Columns: cut or pad every line of the grids (scrollback keeps its width).
    for (Line &l : m_rowsData)
        l.cells.resize(size_t(cols));
    for (Line &l : m_otherRows)
        l.cells.resize(size_t(cols));
    // A wide character cut in half by the new right edge
    for (std::vector<Line> *grid : {&m_rowsData, &m_otherRows}) {
        for (Line &l : *grid) {
            if (!l.cells.empty() && l.cells.back().width == 2)
                l.cells.back() = Cell{};
        }
    }

    auto reshape = [&](std::vector<Line> &grid, bool main, bool shown) {
        const int old = int(grid.size());
        if (rows < old) {
            int drop = 0; // lines taken from the top so the cursor stays on screen
            if (shown && m_cursor.row > rows - 1)
                drop = m_cursor.row - (rows - 1);
            if (drop > 0) {
                if (main) {
                    for (int i = 0; i < drop; ++i)
                        m_scrollback.push_back(std::move(grid[size_t(i)]));
                    while (m_scrollback.size() > m_scrollbackLimit)
                        m_scrollback.pop_front();
                }
                grid.erase(grid.begin(), grid.begin() + drop);
                m_cursor.row -= drop;
            }
            grid.resize(size_t(rows));
        } else if (rows > old) {
            int pulled = 0;
            if (main && shown) {
                pulled = int(std::min(m_scrollback.size(), size_t(rows - old)));
                std::vector<Line> back;
                for (int i = 0; i < pulled; ++i) {
                    back.push_back(std::move(m_scrollback.back()));
                    m_scrollback.pop_back();
                }
                std::reverse(back.begin(), back.end());
                for (Line &l : back)
                    l.cells.resize(size_t(cols));
                grid.insert(grid.begin(), std::make_move_iterator(back.begin()), std::make_move_iterator(back.end()));
                m_cursor.row += pulled;
            }
            grid.resize(size_t(rows), Line{std::vector<Cell>(size_t(cols)), false});
        }
    };
    if (m_alt) {
        reshape(m_rowsData, false, true);
        reshape(m_otherRows, true, false);
    } else {
        reshape(m_rowsData, true, true);
        reshape(m_otherRows, false, false);
    }

    m_cols = cols;
    m_rows = rows;
    m_top = 0;
    m_bottom = rows - 1;
    m_cursor.row = std::clamp(m_cursor.row, 0, rows - 1);
    m_cursor.col = std::clamp(m_cursor.col, 0, cols - 1);
    m_wrapNext = false;
    // new columns get the default tab stops
    m_tabs.assign(size_t(cols), false);
    for (int i = 8; i < cols; i += 8)
        m_tabs[size_t(i)] = true;
    touch();
}

std::string Screen::text(size_t fromLine, int fromCol, size_t toLine, int toCol) const
{
    std::string out;
    const size_t total = lineCount();
    if (total == 0)
        return out;
    toLine = std::min(toLine, total - 1);
    for (size_t l = fromLine; l <= toLine; ++l) {
        const Line &ln = line(l);
        const int size = int(ln.cells.size());
        int begin = l == fromLine ? std::max(0, fromCol) : 0;
        int end = l == toLine ? std::min(toCol, size - 1) : size - 1;
        std::string piece;
        for (int c = begin; c <= end; ++c) {
            const Cell &cell = ln.cells[size_t(c)];
            if (cell.width == 0)
                continue;
            appendUtf8(piece, cell.ch ? cell.ch : U' ');
        }
        if (!ln.wrapped || l == toLine) {
            // trailing blanks are layout, not text
            if (l < toLine || end >= size - 1) {
                while (!piece.empty() && piece.back() == ' ')
                    piece.pop_back();
            }
        }
        out += piece;
        if (l < toLine && !ln.wrapped)
            out += '\n';
    }
    return out;
}

} // namespace term
