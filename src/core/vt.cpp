#include "core/vt.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
int paramOr(const std::vector<int>& p, size_t i, int def) {
    if (i >= p.size() || p[i] == 0)
        return def;
    return p[i];
}
std::string sanitizeTitle(const std::string& s) {
    std::string out;
    for (unsigned char c : s) {
        if (c < 0x20 || c == 0x7f)
            continue;
        out.push_back((char)c);
        if (out.size() >= 256)
            break;
    }
    return out;
}
}  // namespace

VtTerminal::VtTerminal(int cols, int rows, int scrollback)
    : cols_(std::clamp(cols, 2, 400)), rows_(std::clamp(rows, 1, 200)),
      scrollbackCap_(std::clamp(scrollback, 0, 100000)) {
    clearGrid();
}

VtLine VtTerminal::blankLine() const {
    VtLine l;
    l.cells.assign(cols_, blankCell());
    return l;
}
VtCell VtTerminal::blankCell() const {
    VtCell c;
    c.ch = ' ';
    c.len = 1;
    c.width = 1;
    c.style = VtStyle{};
    return c;
}
void VtTerminal::clearGrid() {
    grid_.assign(rows_, blankLine());
    curRow_ = 0;
    curCol_ = 0;
    wrapPending_ = false;
    scrollTop_ = 0;
    scrollBottom_ = rows_ - 1;
    curStyle_ = VtStyle{};
    savedMainStyle_ = VtStyle{};
    displayOffset_ = 0;
}
void VtTerminal::reset() {
    snapshotDirty_ = true;
    grid_.clear();
    savedMainGrid_.clear();
    scrollback_.clear();
    altScreen_ = false;
    autowrap_ = true;
    originMode_ = false;
    insertMode_ = false;
    cursorVisible_ = true;
    appCursor_ = false;
    bracketedPaste_ = false;
    cursorStyle_ = 0;
    hasSaved_ = false;
    title_.clear();
    replies_.clear();
    utf8Need_ = 0;
    parser_ = Parser{};
    clearGrid();
}
void VtTerminal::clampCursor() {
    curRow_ = std::clamp(curRow_, 0, rows_ - 1);
    curCol_ = std::clamp(curCol_, 0, cols_ - 1);
}

int VtTerminal::cellWidth(uint32_t cp) const {
    if (cp == 0)
        return 0;
    if ((cp >= 0x0300 && cp <= 0x036F) || (cp >= 0x1AB0 && cp <= 0x1AFF) || (cp >= 0x1DC0 && cp <= 0x1DFF) ||
        (cp >= 0x20D0 && cp <= 0x20FF) || (cp >= 0xFE20 && cp <= 0xFE2F) || (cp >= 0xFE00 && cp <= 0xFE0F) ||
        cp == 0x200B || cp == 0x200D || cp == 0xFEFF)
        return 0;
    if ((cp >= 0x1100 && cp <= 0x115F) || cp == 0x2329 || cp == 0x232A ||
        (cp >= 0x2E80 && cp <= 0xA4CF && cp != 0x303F) || (cp >= 0xAC00 && cp <= 0xD7A3) ||
        (cp >= 0xF900 && cp <= 0xFAFF) || (cp >= 0xFE10 && cp <= 0xFE19) || (cp >= 0xFE30 && cp <= 0xFE6F) ||
        (cp >= 0xFF00 && cp <= 0xFF60) || (cp >= 0xFFE0 && cp <= 0xFFE6) || (cp >= 0x1F300 && cp <= 0x1FAFF) ||
        (cp >= 0x20000 && cp <= 0x3FFFD))
        return 2;
    return 1;
}

void VtTerminal::lineFeed() {
    wrapPending_ = false;
    if (curRow_ == scrollBottom_) {
        scrollUp(1);
    } else if (curRow_ < rows_ - 1) {
        ++curRow_;
    }
}
void VtTerminal::reverseIndex() {
    wrapPending_ = false;
    if (curRow_ == scrollTop_)
        scrollDown(1);
    else if (curRow_ > 0)
        --curRow_;
}
void VtTerminal::carriageReturn() {
    curCol_ = 0;
    wrapPending_ = false;
}

void VtTerminal::scrollUp(int n) {
    n = std::clamp(n, 0, scrollBottom_ - scrollTop_ + 1);
    if (n <= 0)
        return;
    for (int i = 0; i < n; ++i) {
        if (scrollTop_ == 0 && scrollBottom_ == rows_ - 1 && !altScreen_) {
            if (scrollbackCap_ > 0) {
                scrollback_.push_back(std::move(grid_[0]));
                if ((int)scrollback_.size() > scrollbackCap_)
                    scrollback_.erase(scrollback_.begin());
            }
        }
        for (int r = scrollTop_; r < scrollBottom_; ++r)
            grid_[r] = std::move(grid_[r + 1]);
        grid_[scrollBottom_] = blankLine();
    }
    if (displayOffset_ > 0)
        displayOffset_ = std::min(displayOffset_, (int)scrollback_.size());
}
void VtTerminal::scrollDown(int n) {
    n = std::clamp(n, 0, scrollBottom_ - scrollTop_ + 1);
    if (n <= 0)
        return;
    for (int i = 0; i < n; ++i) {
        for (int r = scrollBottom_; r > scrollTop_; --r)
            grid_[r] = std::move(grid_[r - 1]);
        grid_[scrollTop_] = blankLine();
    }
}

void VtTerminal::putAscii(uint32_t ch) {
    putCodepoint(ch);
}

void VtTerminal::putCodepoint(uint32_t cp) {
    int w = cellWidth(cp);
    if (w == 0) {
        // Combining marks: approximate by replacing cell content with the base glyph (skip combining).
        return;
    }
    if (wrapPending_) {
        if (autowrap_) {
            curCol_ = 0;
            lineFeed();
        }
        wrapPending_ = false;
    }
    if (w == 2 && curCol_ == cols_ - 1) {
        if (autowrap_ && cols_ >= 2) {
            curCol_ = 0;
            lineFeed();
        } else {
            w = 1;
        }
    }
    if (insertMode_ && curCol_ + w <= cols_) {
        for (int c = cols_ - 1; c >= curCol_ + w; --c)
            grid_[curRow_].cells[c] = grid_[curRow_].cells[c - w];
    }
    char buf[4];
    int len = 0;
    if (cp < 0x80) {
        buf[0] = (char)cp;
        len = 1;
    } else if (cp < 0x800) {
        buf[0] = (char)(0xC0 | (cp >> 6));
        buf[1] = (char)(0x80 | (cp & 0x3F));
        len = 2;
    } else if (cp < 0x10000) {
        buf[0] = (char)(0xE0 | (cp >> 12));
        buf[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        buf[2] = (char)(0x80 | (cp & 0x3F));
        len = 3;
    } else {
        buf[0] = (char)(0xF0 | (cp >> 18));
        buf[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        buf[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
        buf[3] = (char)(0x80 | (cp & 0x3F));
        len = 4;
    }
    VtCell cell;
    cell.ch = cp;
    cell.len = (uint8_t)len;
    cell.width = (uint8_t)w;
    cell.style = curStyle_;
    grid_[curRow_].cells[curCol_] = cell;
    if (w == 2 && curCol_ + 1 < cols_) {
        VtCell cont;
        cont.ch = 0;
        cont.len = 0;
        cont.width = 0;
        cont.style = curStyle_;
        grid_[curRow_].cells[curCol_ + 1] = cont;
        // If we overwrote the second half of a previous wide char, clear its lead cell.
    }
    // Cleanup lead cell if we overwrote a continuation cell or second half of a wide char.
    if (curCol_ > 0 && grid_[curRow_].cells[curCol_ - 1].width == 2) {
        // curCol_ was the continuation cell of a wide glyph; replace previous lead with space.
        VtCell sp = blankCell();
        sp.style = grid_[curRow_].cells[curCol_ - 1].style;
        grid_[curRow_].cells[curCol_ - 1] = sp;
    }
    if (w == 2 && curCol_ + 2 < cols_ && grid_[curRow_].cells[curCol_ + 2].width == 0) {
        VtCell sp = blankCell();
        sp.style = grid_[curRow_].cells[curCol_ + 2].style;
        grid_[curRow_].cells[curCol_ + 2] = sp;
    }
    curCol_ += w;
    if (curCol_ >= cols_) {
        curCol_ = cols_ - 1;
        if (autowrap_)
            wrapPending_ = true;
    }
}

void VtTerminal::eraseInLine(int mode) {
    if (mode == 0) {
        for (int c = curCol_; c < cols_; ++c)
            grid_[curRow_].cells[c] = blankCell();
    } else if (mode == 1) {
        for (int c = 0; c <= curCol_ && c < cols_; ++c)
            grid_[curRow_].cells[c] = blankCell();
    } else if (mode == 2) {
        for (int c = 0; c < cols_; ++c)
            grid_[curRow_].cells[c] = blankCell();
    }
    wrapPending_ = false;
}
void VtTerminal::eraseInDisplay(int mode) {
    if (mode == 0) {
        eraseInLine(0);
        for (int r = curRow_ + 1; r < rows_; ++r)
            grid_[r] = blankLine();
    } else if (mode == 1) {
        eraseInLine(1);
        for (int r = 0; r < curRow_; ++r)
            grid_[r] = blankLine();
    } else if (mode == 2 || mode == 3) {
        for (int r = 0; r < rows_; ++r)
            grid_[r] = blankLine();
        if (mode == 3)
            scrollback_.clear();
        displayOffset_ = 0;
    }
    wrapPending_ = false;
}
void VtTerminal::eraseChars(int n) {
    n = std::max(0, n);
    for (int c = curCol_; c < std::min(cols_, curCol_ + n); ++c)
        grid_[curRow_].cells[c] = blankCell();
}
void VtTerminal::insertChars(int n) {
    n = std::max(0, std::min(n, cols_ - curCol_));
    for (int c = cols_ - 1; c >= curCol_ + n; --c)
        grid_[curRow_].cells[c] = grid_[curRow_].cells[c - n];
    for (int c = curCol_; c < curCol_ + n; ++c)
        grid_[curRow_].cells[c] = blankCell();
}
void VtTerminal::deleteChars(int n) {
    n = std::max(0, std::min(n, cols_ - curCol_));
    for (int c = curCol_; c < cols_ - n; ++c)
        grid_[curRow_].cells[c] = grid_[curRow_].cells[c + n];
    for (int c = cols_ - n; c < cols_; ++c)
        grid_[curRow_].cells[c] = blankCell();
}
void VtTerminal::insertLines(int n) {
    if (curRow_ < scrollTop_ || curRow_ > scrollBottom_)
        return;
    n = std::max(0, std::min(n, scrollBottom_ - curRow_ + 1));
    for (int r = scrollBottom_; r >= curRow_ + n; --r)
        grid_[r] = std::move(grid_[r - n]);
    for (int r = curRow_; r < curRow_ + n; ++r)
        grid_[r] = blankLine();
}
void VtTerminal::deleteLines(int n) {
    if (curRow_ < scrollTop_ || curRow_ > scrollBottom_)
        return;
    n = std::max(0, std::min(n, scrollBottom_ - curRow_ + 1));
    for (int r = curRow_; r <= scrollBottom_ - n; ++r)
        grid_[r] = std::move(grid_[r + n]);
    for (int r = scrollBottom_ - n + 1; r <= scrollBottom_; ++r)
        grid_[r] = blankLine();
}

void VtTerminal::setCursor(int row, int col) {
    if (originMode_) {
        row += scrollTop_;
        row = std::clamp(row, scrollTop_, scrollBottom_);
    } else
        row = std::clamp(row, 0, rows_ - 1);
    curRow_ = row;
    curCol_ = std::clamp(col, 0, cols_ - 1);
    wrapPending_ = false;
}
void VtTerminal::moveCursor(int dRow, int dCol) {
    setCursor(std::clamp(curRow_ + dRow, 0, rows_ - 1), std::clamp(curCol_ + dCol, 0, cols_ - 1));
}
void VtTerminal::saveCursor() {
    hasSaved_ = true;
    savedRow_ = curRow_;
    savedCol_ = curCol_;
    savedMainStyle_ = curStyle_;
}
void VtTerminal::restoreCursor() {
    if (!hasSaved_)
        return;
    curRow_ = savedRow_;
    curCol_ = savedCol_;
    curStyle_ = savedMainStyle_;
    clampCursor();
    wrapPending_ = false;
}
void VtTerminal::enterAlt(bool on) {
    if (on == altScreen_)
        return;
    if (on) {
        savedMainRow_ = curRow_;
        savedMainCol_ = curCol_;
        savedMainGrid_ = std::move(grid_);
        grid_.assign(rows_, blankLine());
        altScreen_ = true;
        displayOffset_ = 0;
    } else {
        grid_ = std::move(savedMainGrid_);
        if ((int)grid_.size() != rows_)
            grid_.assign(rows_, blankLine());
        savedMainGrid_.clear();
        altScreen_ = false;
        curRow_ = std::clamp(savedMainRow_, 0, rows_ - 1);
        curCol_ = std::clamp(savedMainCol_, 0, cols_ - 1);
        displayOffset_ = 0;
    }
    wrapPending_ = false;
}

VtColor VtTerminal::indexedColor(int idx) const {
    return VtColor::indexed((uint8_t)std::clamp(idx, 0, 255));
}

void VtTerminal::sgr(const std::vector<int>& pIn) {
    std::vector<int> p = pIn;
    if (p.empty())
        p.push_back(0);
    for (size_t i = 0; i < p.size(); ++i) {
        int v = p[i] == 0 && i == 0 ? 0 : p[i];
        switch (v) {
            case 0:
                curStyle_ = VtStyle{};
                break;
            case 1:
                curStyle_.bold = true;
                break;
            case 2:
                curStyle_.dim = true;
                break;
            case 3:
                curStyle_.italic = true;
                break;
            case 4:
                curStyle_.underline = true;
                break;
            case 7:
                curStyle_.inverse = true;
                break;
            case 8:
                curStyle_.concealed = true;
                break;
            case 9:
                curStyle_.strike = true;
                break;
            case 21:
                curStyle_.underline = true;
                break;
            case 22:
                curStyle_.bold = false;
                curStyle_.dim = false;
                break;
            case 23:
                curStyle_.italic = false;
                break;
            case 24:
                curStyle_.underline = false;
                break;
            case 27:
                curStyle_.inverse = false;
                break;
            case 28:
                curStyle_.concealed = false;
                break;
            case 29:
                curStyle_.strike = false;
                break;
            case 39:
                curStyle_.fg = VtColor{};
                break;
            case 49:
                curStyle_.bg = VtColor{};
                break;
            default:
                if (v >= 30 && v <= 37)
                    curStyle_.fg = indexedColor(v - 30);
                else if (v >= 40 && v <= 47)
                    curStyle_.bg = indexedColor(v - 40);
                else if (v >= 90 && v <= 97)
                    curStyle_.fg = indexedColor(v - 90 + 8);
                else if (v >= 100 && v <= 107)
                    curStyle_.bg = indexedColor(v - 100 + 8);
                else if (v == 38 || v == 48) {
                    VtColor col;
                    if (i + 1 < p.size() && p[i + 1] == 5 && i + 2 < p.size()) {
                        col = indexedColor(p[i + 2]);
                        i += 2;
                    } else if (i + 1 < p.size() && (p[i + 1] == 2)) {
                        // supports both 38;2;r;g;b and colon-form flattened variants
                        if (i + 4 < p.size()) {
                            col = VtColor::rgb((uint8_t)p[i + 2], (uint8_t)p[i + 3], (uint8_t)p[i + 4]);
                            i += 4;
                        } else if (i + 5 < p.size()) {
                            col = VtColor::rgb((uint8_t)p[i + 3], (uint8_t)p[i + 4], (uint8_t)p[i + 5]);
                            i += 5;
                        }
                    }
                    if (v == 38)
                        curStyle_.fg = col;
                    else
                        curStyle_.bg = col;
                }
                break;
        }
    }
}

void VtTerminal::csiDispatch(char finalChar, const std::vector<int>& p, bool priv, bool, char) {
    int n1 = paramOr(p, 0, 1);
    switch (finalChar) {
        case 'A':
            moveCursor(-n1, 0);
            break;
        case 'B':
        case 'e':
            moveCursor(n1, 0);
            break;
        case 'C':
        case 'a':
            moveCursor(0, n1);
            break;
        case 'D':
            moveCursor(0, -n1);
            break;
        case 'E':
            setCursor(curRow_ + n1, 0);
            break;
        case 'F':
            setCursor(curRow_ - n1, 0);
            break;
        case 'G':
        case '`':
            setCursor(curRow_, n1 - 1);
            break;
        case 'd':
            setCursor(n1 - 1, curCol_);
            break;
        case 'H':
        case 'f':
            setCursor(paramOr(p, 0, 1) - 1, paramOr(p, 1, 1) - 1);
            break;
        case 'J':
            eraseInDisplay(p.empty() ? 0 : p[0]);
            break;
        case 'K':
            eraseInLine(p.empty() ? 0 : p[0]);
            break;
        case 'L':
            insertLines(n1);
            break;
        case 'M':
            deleteLines(n1);
            break;
        case 'P':
            deleteChars(n1);
            break;
        case '@':
            insertChars(n1);
            break;
        case 'X':
            eraseChars(n1);
            break;
        case 'S':
            scrollUp(n1);
            break;
        case 'T':
            scrollDown(n1);
            break;
        case 'r': {
            int top = paramOr(p, 0, 1) - 1, bot = paramOr(p, 1, rows_) - 1;
            top = std::clamp(top, 0, rows_ - 1);
            bot = std::clamp(bot, 0, rows_ - 1);
            if (top < bot) {
                scrollTop_ = top;
                scrollBottom_ = bot;
            }
            setCursor(0, 0);
            break;
        }
        case 's':
            saveCursor();
            break;
        case 'u':
            restoreCursor();
            break;
        case 'm':
            sgr(p);
            break;
        case 'h':
        case 'l': {
            bool set = finalChar == 'h';
            for (int v : p) {
                if (priv) {
                    if (v == 1)
                        appCursor_ = set;
                    else if (v == 25)
                        cursorVisible_ = set;
                    else if (v == 7)
                        autowrap_ = set;
                    else if (v == 6)
                        originMode_ = set;
                    else if (v == 2004)
                        bracketedPaste_ = set;
                    else if (v == 47 || v == 1047 || v == 1049)
                        enterAlt(set);
                    else if (v == 1048) {
                        if (set)
                            saveCursor();
                        else
                            restoreCursor();
                    }
                } else {
                    if (v == 4)
                        insertMode_ = set;
                }
            }
            break;
        }
        case 'c':
            if (priv && (p.empty() || p[0] == 0))
                replies_ += "\x1b[?62;c";
            break;
        case 'n': {
            if (!priv) {
                int v = p.empty() ? 0 : p[0];
                if (v == 5)
                    replies_ += "\x1b[0n";
                else if (v == 6)
                    replies_ += "\x1b[" + std::to_string(curRow_ + 1) + ";" + std::to_string(curCol_ + 1) + "R";
            }
            break;
        }
        case 't': {
            if (!priv && !p.empty() && p[0] == 18)
                replies_ += "\x1b[8;" + std::to_string(rows_) + ";" + std::to_string(cols_) + "t";
            break;
        }
        case 'q': {
            if (!p.empty())
                cursorStyle_ = p[0] == 6 ? 1 : (p[0] == 4 ? 2 : 0);
            break;
        }
        case 'g':
            break;  // tab clear
        default:
            break;
    }
}

void VtTerminal::oscDispatch(const std::string& s) {
    size_t semi = s.find(';');
    std::string code = semi == std::string::npos ? s : s.substr(0, semi);
    if (code == "0" || code == "2") {
        std::string t = semi == std::string::npos ? "" : s.substr(semi + 1);
        title_ = sanitizeTitle(t);
    }
    // OSC 52 (clipboard) and OSC 8 (links) are intentionally ignored.
}

void VtTerminal::escDispatch(char c) {
    switch (c) {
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
            lineFeed();
            carriageReturn();
            break;
        case 'M':
            reverseIndex();
            break;
        case 'c':
            reset();
            break;
        case '=':
            appCursor_ = true;
            break;
        case '>':
            appCursor_ = false;
            break;
        case 'H':
            break;  // tab set
        default:
            break;
    }
}

void VtTerminal::control(uint8_t c) {
    switch (c) {
        case 0x07:
            break;  // BEL
        case 0x08:
            if (curCol_ > 0) {
                --curCol_;
                wrapPending_ = false;
            }
            break;
        case 0x09: {
            int next = std::min(cols_ - 1, ((curCol_ / 8) + 1) * 8);
            curCol_ = next;
            wrapPending_ = false;
            break;
        }
        case 0x0A:
        case 0x0B:
        case 0x0C:
            lineFeed();
            break;
        case 0x0D:
            carriageReturn();
            break;
        case 0x0E:
        case 0x0F:
            break;
        default:
            break;
    }
}

void VtTerminal::handleGroundByte(uint8_t b) {
    if (utf8Need_ > 0) {
        if ((b & 0xC0) == 0x80) {
            utf8Cp_ = (utf8Cp_ << 6) | (b & 0x3F);
            if (--utf8Need_ == 0)
                putCodepoint(utf8Cp_);
            return;
        }
        utf8Need_ = 0;
        utf8Cp_ = 0;
    }
    if (b < 0x20) {
        control(b);
        return;
    }
    if (b == 0x7F)
        return;
    if (b < 0x80) {
        putCodepoint(b);
        return;
    }
    if ((b & 0xE0) == 0xC0) {
        utf8Cp_ = b & 0x1F;
        utf8Need_ = 1;
    } else if ((b & 0xF0) == 0xE0) {
        utf8Cp_ = b & 0x0F;
        utf8Need_ = 2;
    } else if ((b & 0xF8) == 0xF0) {
        utf8Cp_ = b & 0x07;
        utf8Need_ = 3;
    } else {
        putCodepoint(0xFFFD);
    }
}

void VtTerminal::feed(const char* data, size_t len) {
    snapshotDirty_ = true;
    for (size_t i = 0; i < len; ++i) {
        uint8_t b = (uint8_t)data[i];
        switch (parser_.state) {
            case Parser::Ground:
                if (b == 0x1B) {
                    parser_.state = Parser::Esc;
                } else
                    handleGroundByte(b);
                break;
            case Parser::Esc:
                if (b == '[') {
                    parser_.state = Parser::Csi;
                    parser_.csi.clear();
                } else if (b == ']') {
                    parser_.state = Parser::Osc;
                    parser_.osc.clear();
                } else if (b == 'P' || b == 'X' || b == '^' || b == '_') {
                    parser_.state = Parser::String;
                    parser_.str.clear();
                } else if (b == '(' || b == ')' || b == '*' || b == '+' || b == '#' || b == '%' || b == ' ') {
                    parser_.csi.clear();
                    parser_.csi.push_back((char)b);
                    parser_.state = Parser::Charset;
                } else if (b == 0x1B) {
                    parser_.state = Parser::Esc;
                } else {
                    parser_.state = Parser::Ground;
                    escDispatch((char)b);
                }
                break;
            case Parser::Charset:
                if (b == '8' && !parser_.csi.empty() && parser_.csi[0] == '#') {
                    // DECALN: fill screen with 'E'
                    for (int r = 0; r < rows_; ++r)
                        for (int c = 0; c < cols_; ++c) {
                            grid_[r].cells[c] = blankCell();
                            grid_[r].cells[c].ch = 'E';
                        }
                }
                parser_.state = Parser::Ground;
                break;
            case Parser::Csi:
                if (b >= 0x40 && b <= 0x7E) {
                    std::string body = parser_.csi;
                    parser_.state = Parser::Ground;
                    bool priv = false;
                    char privChar = 0;
                    size_t idx = 0;
                    if (!body.empty() &&
                        (body[0] == '?' || body[0] == '>' || body[0] == '!' || body[0] == '=' || body[0] == '<')) {
                        priv = true;
                        privChar = body[0];
                        idx = 1;
                    }
                    std::vector<int> params;
                    int cur = -1;
                    for (; idx < body.size(); ++idx) {
                        char c = body[idx];
                        if (c >= '0' && c <= '9') {
                            if (cur < 0)
                                cur = 0;
                            cur = cur * 10 + (c - '0');
                            if (cur > 1000000)
                                cur = 1000000;
                        } else if (c == ';' || c == ':') {
                            params.push_back(cur < 0 ? 0 : cur);
                            cur = -1;
                        }
                        // other intermediates ignored
                    }
                    if (cur >= 0 || !body.empty())
                        params.push_back(cur < 0 ? 0 : cur);
                    if (params.empty())
                        params.push_back(0);
                    csiDispatch((char)b, params, priv, priv, privChar);
                } else if (b == 0x1B) {
                    parser_.state = Parser::Esc;
                } else if (b == 0x18 || b == 0x1A) {
                    parser_.state = Parser::Ground;
                } else if (b < 0x20) {
                    control(b);
                } else if (parser_.csi.size() < 128)
                    parser_.csi.push_back((char)b);
                break;
            case Parser::Osc:
                if (b == 0x07) {
                    parser_.state = Parser::Ground;
                    oscDispatch(parser_.osc);
                } else if (b == 0x1B)
                    parser_.state = Parser::OscEsc;
                else if (parser_.osc.size() < 4096)
                    parser_.osc.push_back((char)b);
                break;
            case Parser::OscEsc:
                parser_.state = Parser::Ground;
                if (b == '\\')
                    oscDispatch(parser_.osc);
                else if (b != 0x1B) { /* cancelled */
                }
                break;
            case Parser::String:
                if (b == 0x1B)
                    parser_.state = Parser::StringEsc;
                else if (b == 0x07)
                    parser_.state = Parser::Ground;
                break;
            case Parser::StringEsc:
                parser_.state = b == '\\' ? Parser::Ground : Parser::String;
                break;
        }
    }
}

std::string VtTerminal::takeReplies() {
    std::string r;
    r.swap(replies_);
    return r;
}

void VtTerminal::resize(int cols, int rows) {
    cols = std::clamp(cols, 2, 400);
    rows = std::clamp(rows, 1, 200);
    if (cols == cols_ && rows == rows_)
        return;
    snapshotDirty_ = true;
    auto resizeOne = [&](std::vector<VtLine>& g) {
        std::vector<VtLine> ng(rows, VtLine{});
        ng.assign(rows, VtLine{});
        for (int r = 0; r < rows; ++r)
            ng[r].cells.assign(cols, blankCell());
        for (int r = 0; r < std::min(rows, rows_); ++r) {
            for (int c = 0; c < std::min(cols, cols_); ++c)
                ng[r].cells[c] = g[r].cells[c];
        }
        g.swap(ng);
    };
    resizeOne(grid_);
    if (altScreen_ && !savedMainGrid_.empty())
        resizeOne(savedMainGrid_);
    cols_ = cols;
    rows_ = rows;
    scrollTop_ = 0;
    scrollBottom_ = rows_ - 1;
    clampCursor();
    wrapPending_ = false;
    displayOffset_ = std::min(displayOffset_, (int)scrollback_.size());
}

void VtTerminal::scroll(int deltaLines) {
    if (altScreen_)
        return;
    int maxOff = (int)scrollback_.size();
    int next = std::clamp(displayOffset_ + deltaLines, 0, maxOff);
    if (next != displayOffset_) {
        displayOffset_ = next;
        snapshotDirty_ = true;
    }
}

const VtLine& VtTerminal::histLine(int idx) const {
    if (idx < (int)scrollback_.size())
        return scrollback_[idx];
    return grid_[std::clamp(idx - (int)scrollback_.size(), 0, rows_ - 1)];
}

const VtSnapshot& VtTerminal::snapshotRef() const {
    if (!snapshotDirty_)
        return snapshotCache_;
    VtSnapshot s;
    s.cols = cols_;
    s.rows = rows_;
    s.cursorVisible = cursorVisible_ && !altScreen_ ? cursorVisible_ : cursorVisible_;
    s.cursorStyle = cursorStyle_;
    s.title = title_;
    s.altScreen = altScreen_;
    s.appCursor = appCursor_;
    s.bracketedPaste = bracketedPaste_;
    s.scrollbackLen = (int)scrollback_.size();
    s.displayOffset = std::clamp(displayOffset_, 0, (int)scrollback_.size());
    int startHist = (int)scrollback_.size() - s.displayOffset;
    s.lines.reserve((size_t)rows_);
    for (int r = 0; r < rows_; ++r) {
        const VtLine& line = histLine(startHist + r);
        std::vector<VtSpan> spans;
        spans.reserve(4);
        VtSpan cur;
        bool have = false;
        auto startSpan = [&](const VtStyle& style) {
            cur = VtSpan{};
            cur.style = style;
            cur.text.reserve(32);
            have = true;
        };
        auto appendGlyph = [&](const VtCell& cell) {
            if (cell.len == 0) {
                cur.text.push_back(' ');
            } else if (cell.style.concealed) {
                cur.text.push_back(' ');
                if (cell.width == 2)
                    cur.text.push_back(' ');
            } else {
                uint32_t cp = cell.ch;
                if (cp < 0x80) {
                    cur.text.push_back((char)cp);
                } else if (cp < 0x800) {
                    cur.text.push_back((char)(0xC0 | (cp >> 6)));
                    cur.text.push_back((char)(0x80 | (cp & 0x3F)));
                } else if (cp < 0x10000) {
                    cur.text.push_back((char)(0xE0 | (cp >> 12)));
                    cur.text.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
                    cur.text.push_back((char)(0x80 | (cp & 0x3F)));
                } else {
                    cur.text.push_back((char)(0xF0 | (cp >> 18)));
                    cur.text.push_back((char)(0x80 | ((cp >> 12) & 0x3F)));
                    cur.text.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
                    cur.text.push_back((char)(0x80 | (cp & 0x3F)));
                }
            }
        };
        int c = 0;
        while (c < cols_ && c < (int)line.cells.size()) {
            const VtCell& cell = line.cells[c];
            if (cell.width == 0) {
                ++c;
                continue;
            }
            if (!have)
                startSpan(cell.style);
            else if (cell.style != cur.style) {
                spans.push_back(std::move(cur));
                startSpan(cell.style);
            }
            appendGlyph(cell);
            cur.cols += std::max(1, (int)cell.width);
            c += std::max(1, (int)cell.width);
        }
        if (have) {
            spans.push_back(std::move(cur));
            // trim trailing default-styled spaces
            while (!spans.empty()) {
                auto& last = spans.back();
                bool defBg = last.style.bg.kind == VtColorKind::Default;
                if (!defBg)
                    break;
                size_t end = last.text.find_last_not_of(' ');
                if (end == std::string::npos) {
                    spans.pop_back();
                    continue;
                }
                size_t trimmed = last.text.size() - (end + 1);
                last.text.resize(end + 1);
                last.cols = std::max(0, last.cols - (int)trimmed);
                break;
            }
            s.lines.push_back(std::move(spans));
        } else {
            s.lines.push_back({});
        }
    }
    if (s.displayOffset == 0) {
        s.cursorRow = curRow_;
        s.cursorCol = curCol_;
    } else {
        s.cursorVisible = false;
    }
    snapshotCache_ = std::move(s);
    snapshotDirty_ = false;
    return snapshotCache_;
}

VtSnapshot VtTerminal::snapshot() const {
    return snapshotRef();
}

std::string VtTerminal::visibleText() const {
    auto snap = snapshot();
    std::string out;
    for (auto& line : snap.lines) {
        for (auto& sp : line)
            out += sp.text;
        out.push_back('\n');
    }
    return out;
}
std::string VtTerminal::allText() const {
    std::string out;
    auto appendLine = [&](const VtLine& line) {
        int c = 0;
        while (c < (int)line.cells.size()) {
            const VtCell& cell = line.cells[c];
            if (cell.width != 0 && !cell.style.concealed) {
                uint32_t cp = cell.ch;
                if (cp < 0x80)
                    out.push_back((char)cp);
                else if (cp < 0x800) {
                    out.push_back((char)(0xC0 | (cp >> 6)));
                    out.push_back((char)(0x80 | (cp & 0x3F)));
                } else if (cp < 0x10000) {
                    out.push_back((char)(0xE0 | (cp >> 12)));
                    out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
                    out.push_back((char)(0x80 | (cp & 0x3F)));
                } else {
                    out.push_back((char)(0xF0 | (cp >> 18)));
                    out.push_back((char)(0x80 | ((cp >> 12) & 0x3F)));
                    out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
                    out.push_back((char)(0x80 | (cp & 0x3F)));
                }
            }
            c += std::max(1, (int)cell.width);
        }
        while (!out.empty() && out.back() == ' ')
            out.pop_back();
        out.push_back('\n');
    };
    for (auto& l : scrollback_)
        appendLine(l);
    for (auto& l : grid_)
        appendLine(l);
    return out;
}

std::string VtTerminal::encodeKey(VtKey key, int mods, uint32_t codepoint) const {
    int modParam = 1 + (mods & (VT_MOD_SHIFT | VT_MOD_ALT | VT_MOD_CTRL));
    bool alt = (mods & VT_MOD_ALT) != 0;
    if (key == VtKey::Char) {
        uint32_t cp = codepoint;
        bool ctrl = (mods & VT_MOD_CTRL) != 0;
        if (ctrl) {
            uint32_t out = 0;
            if (cp >= 'a' && cp <= 'z')
                out = cp - 'a' + 1;
            else if (cp >= 'A' && cp <= 'Z')
                out = cp - 'A' + 1;
            else if (cp == '@' || cp == ' ')
                out = 0;
            else if (cp >= '[' && cp <= '_')
                out = cp - '[' + 27;
            else if (cp == '?')
                out = 0x7f;
            if (out == 0 && cp != '@' && cp != ' ')
                return "";
            std::string r;
            if (alt)
                r.push_back('\x1b');
            r.push_back((char)out);
            return r;
        }
        std::string r;
        if (alt)
            r.push_back('\x1b');
        if (cp < 0x80)
            r.push_back((char)cp);
        else if (cp < 0x800) {
            r.push_back((char)(0xC0 | (cp >> 6)));
            r.push_back((char)(0x80 | (cp & 0x3F)));
        } else if (cp < 0x10000) {
            r.push_back((char)(0xE0 | (cp >> 12)));
            r.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
            r.push_back((char)(0x80 | (cp & 0x3F)));
        } else {
            r.push_back((char)(0xF0 | (cp >> 18)));
            r.push_back((char)(0x80 | ((cp >> 12) & 0x3F)));
            r.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
            r.push_back((char)(0x80 | (cp & 0x3F)));
        }
        return r;
    }
    std::string prefix;
    if (alt && key != VtKey::Enter && key != VtKey::Tab)
        prefix = "\x1b";
    switch (key) {
        case VtKey::Enter:
            return prefix + "\r";
        case VtKey::Tab:
            return (mods & VT_MOD_SHIFT) ? "\x1b[Z" : "\t";
        case VtKey::Backspace:
            return prefix + ((mods & VT_MOD_CTRL) ? "\x08" : "\x7f");
        case VtKey::Escape:
            return "\x1b";
        case VtKey::Up:
        case VtKey::Down:
        case VtKey::Right:
        case VtKey::Left:
        case VtKey::Home:
        case VtKey::End: {
            char ch = key == VtKey::Up      ? 'A'
                      : key == VtKey::Down  ? 'B'
                      : key == VtKey::Right ? 'C'
                      : key == VtKey::Left  ? 'D'
                      : key == VtKey::Home  ? 'H'
                                            : 'F';
            if (modParam > 1)
                return "\x1b[1;" + std::to_string(modParam) + ch;
            return std::string(appCursor_ ? "\x1bO" : "\x1b[") + ch;
        }
        case VtKey::Insert:
        case VtKey::Delete:
        case VtKey::PageUp:
        case VtKey::PageDown: {
            int code = key == VtKey::Insert ? 2 : key == VtKey::Delete ? 3 : key == VtKey::PageUp ? 5 : 6;
            if (modParam > 1)
                return "\x1b[" + std::to_string(code) + ";" + std::to_string(modParam) + "~";
            return "\x1b[" + std::to_string(code) + "~";
        }
        case VtKey::F1:
        case VtKey::F2:
        case VtKey::F3:
        case VtKey::F4: {
            char ch = (char)('P' + ((int)key - (int)VtKey::F1));
            if (modParam > 1)
                return "\x1b[1;" + std::to_string(modParam) + ch;
            return std::string("\x1bO") + ch;
        }
        case VtKey::F5:
        case VtKey::F6:
        case VtKey::F7:
        case VtKey::F8:
        case VtKey::F9:
        case VtKey::F10:
        case VtKey::F11:
        case VtKey::F12: {
            static const int codes[] = {15, 17, 18, 19, 20, 21, 23, 24};
            int code = codes[(int)key - (int)VtKey::F5];
            if (modParam > 1)
                return "\x1b[" + std::to_string(code) + ";" + std::to_string(modParam) + "~";
            return "\x1b[" + std::to_string(code) + "~";
        }
        default:
            break;
    }
    return "";
}

std::string VtTerminal::encodePaste(const std::string& text) const {
    std::string norm;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\r') {
            norm.push_back('\r');
            if (i + 1 < text.size() && text[i + 1] == '\n')
                ++i;
        } else if (text[i] == '\n')
            norm.push_back('\r');
        else
            norm.push_back(text[i]);
    }
    if (!bracketedPaste_)
        return norm;
    std::string clean;
    const std::string endSeq = "\x1b[201~";
    for (size_t i = 0; i < norm.size();) {
        if (norm.compare(i, endSeq.size(), endSeq) == 0) {
            i += endSeq.size();
            continue;
        }
        clean.push_back(norm[i++]);
    }
    return "\x1b[200~" + clean + "\x1b[201~";
}
