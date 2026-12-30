// Compact xterm/VT emulator for live SSH sessions (UTF-8, 256/truecolor, alt screen, scrollback).
#pragma once
#include <string>
#include <vector>
#include <cstdint>
#include <functional>

enum class VtColorKind : uint8_t { Default, Indexed, Rgb };

struct VtColor {
    VtColorKind kind = VtColorKind::Default;
    uint8_t r = 0, g = 0, b = 0;
    static VtColor indexed(uint8_t i) {
        VtColor c;
        c.kind = VtColorKind::Indexed;
        c.r = i;
        return c;
    }
    static VtColor rgb(uint8_t r, uint8_t g, uint8_t b) {
        VtColor c;
        c.kind = VtColorKind::Rgb;
        c.r = r;
        c.g = g;
        c.b = b;
        return c;
    }
    bool operator==(const VtColor& o) const { return kind == o.kind && r == o.r && g == o.g && b == o.b; }
    bool operator!=(const VtColor& o) const { return !(*this == o); }
};

struct VtStyle {
    VtColor fg, bg;
    bool bold = false, dim = false, italic = false, underline = false, inverse = false, concealed = false,
         strike = false;
    bool operator==(const VtStyle& o) const {
        return fg == o.fg && bg == o.bg && bold == o.bold && dim == o.dim && italic == o.italic &&
               underline == o.underline && inverse == o.inverse && concealed == o.concealed && strike == o.strike;
    }
    bool operator!=(const VtStyle& o) const { return !(*this == o); }
};

struct VtCell {
    uint32_t ch = ' ';
    uint8_t len = 1;    // UTF-8 bytes for ch (0 = empty/continuation)
    uint8_t width = 1;  // 1 or 2; 0 = continuation
    VtStyle style;
};

struct VtLine {
    std::vector<VtCell> cells;
};

struct VtSpan {
    std::string text;
    VtStyle style;
    int cols = 0;  // display cells covered by text (avoids re-scanning UTF-8 while painting)
};

struct VtSnapshot {
    int cols = 80, rows = 24;
    std::vector<std::vector<VtSpan>> lines;  // visible rows
    int cursorRow = 0, cursorCol = 0;
    bool cursorVisible = true;
    int cursorStyle = 0;  // 0 block, 1 bar, 2 underline
    std::string title;
    bool altScreen = false;
    bool appCursor = false;
    bool bracketedPaste = false;
    int scrollbackLen = 0;
    int displayOffset = 0;
};

enum class VtKey {
    Char,
    Enter,
    Tab,
    Backspace,
    Escape,
    Up,
    Down,
    Right,
    Left,
    Home,
    End,
    PageUp,
    PageDown,
    Insert,
    Delete,
    F1,
    F2,
    F3,
    F4,
    F5,
    F6,
    F7,
    F8,
    F9,
    F10,
    F11,
    F12
};
constexpr int VT_MOD_SHIFT = 1, VT_MOD_ALT = 2, VT_MOD_CTRL = 4;

class VtTerminal {
public:
    VtTerminal(int cols = 80, int rows = 24, int scrollback = 10000);
    void feed(const char* data, size_t len);
    std::string takeReplies();
    void resize(int cols, int rows);
    void scroll(int deltaLines);  // positive = up into history
    void scrollPage(int pages) { scroll(pages * (rows_ - 2 > 0 ? rows_ - 2 : 1)); }
    void reset();

    VtSnapshot snapshot() const;
    // Cached visible snapshot; invalidated on feed/resize/scroll/reset. Paint uses this to avoid
    // rebuilding every row on frames where the terminal content did not change.
    const VtSnapshot& snapshotRef() const;
    std::string visibleText() const;
    std::string allText() const;
    std::string encodeKey(VtKey key, int mods, uint32_t codepoint = 0) const;
    std::string encodePaste(const std::string& text) const;

    int cols() const { return cols_; }
    int rows() const { return rows_; }
    int scrollbackCount() const { return (int)scrollback_.size(); }
    bool appCursor() const { return appCursor_; }
    bool bracketedPaste() const { return bracketedPaste_; }
    std::string title() const { return title_; }

private:
    struct SavedCursor {
        int row = 0, col = 0;
        VtStyle style;
        bool valid = false;
    };
    struct Parser {
        enum State { Ground, Esc, Csi, Osc, OscEsc, String, StringEsc, Charset } state = Ground;
        std::string csi;
        std::string osc;
        std::string str;
    };

    int cols_, rows_, scrollbackCap_;
    std::vector<VtLine> grid_, savedMainGrid_;
    std::vector<VtLine> scrollback_;
    VtStyle curStyle_, savedMainStyle_;
    int curRow_ = 0, curCol_ = 0;
    int savedRow_ = 0, savedCol_ = 0;
    bool hasSaved_ = false;
    bool wrapPending_ = false;
    bool autowrap_ = true;
    bool originMode_ = false;
    bool insertMode_ = false;
    int scrollTop_ = 0, scrollBottom_ = 0;
    bool altScreen_ = false;
    int savedMainRow_ = 0, savedMainCol_ = 0;
    bool cursorVisible_ = true;
    bool appCursor_ = false;
    bool bracketedPaste_ = false;
    int cursorStyle_ = 0;
    int displayOffset_ = 0;
    std::string title_;
    std::string replies_;
    Parser parser_;
    mutable VtSnapshot snapshotCache_;
    mutable bool snapshotDirty_ = true;
    // UTF-8 decoder
    uint32_t utf8Cp_ = 0;
    int utf8Need_ = 0;

    VtLine blankLine() const;
    VtCell blankCell() const;
    void clearGrid();
    void clampCursor();
    void putCodepoint(uint32_t cp);
    void putAscii(uint32_t ch);
    int cellWidth(uint32_t cp) const;
    void lineFeed();
    void reverseIndex();
    void carriageReturn();
    void eraseInLine(int mode);
    void eraseInDisplay(int mode);
    void eraseChars(int n);
    void insertChars(int n);
    void deleteChars(int n);
    void insertLines(int n);
    void deleteLines(int n);
    void scrollUp(int n);
    void scrollDown(int n);
    void setCursor(int row, int col);
    void moveCursor(int dRow, int dCol);
    void saveCursor();
    void restoreCursor();
    void enterAlt(bool on);
    void sgr(const std::vector<int>& params);
    void csiDispatch(char finalChar, const std::vector<int>& params, bool priv, bool hasPrivChar, char privChar);
    void oscDispatch(const std::string& s);
    void escDispatch(char c);
    void control(uint8_t c);
    void handleGroundByte(uint8_t b);
    VtColor indexedColor(int idx) const;
    const VtLine& histLine(int idx) const;  // 0 = oldest scrollback, then grid rows
    int totalHistoryLines() const { return (int)scrollback_.size() + rows_; }
};
