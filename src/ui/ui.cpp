#include "ui/ui.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace {

bool isContinuationByte(unsigned char c) {
    return (c & 0xC0) == 0x80;
}

// Previous UTF-8 codepoint boundary before pos (clamped to [0, size]).
size_t prevBoundary(const std::string& s, size_t pos) {
    if (pos > s.size())
        pos = s.size();
    if (pos == 0)
        return 0;
    size_t p = pos - 1;
    while (p > 0 && isContinuationByte((unsigned char)s[p]))
        --p;
    return p;
}

// Next UTF-8 codepoint boundary after pos.
size_t nextBoundary(const std::string& s, size_t pos) {
    if (pos >= s.size())
        return s.size();
    size_t p = pos + 1;
    while (p < s.size() && isContinuationByte((unsigned char)s[p]))
        ++p;
    return p;
}

void snapToBoundary(const std::string& s, size_t& pos) {
    if (pos > s.size())
        pos = s.size();
    if (pos > 0 && pos < s.size() && isContinuationByte((unsigned char)s[pos]))
        pos = prevBoundary(s, pos);
}

size_t countCodepointsBefore(const std::string& s, size_t pos) {
    if (pos > s.size())
        pos = s.size();
    size_t n = 0, p = 0;
    while (p < pos) {
        p = nextBoundary(s, p);
        ++n;
    }
    return n;
}

bool isWordCp(const std::string& s, size_t pos) {
    unsigned char c = (unsigned char)s[pos];
    if (c >= 0x80)
        return true;  // multibyte codepoints count as word characters
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
}

size_t wordLeftBoundary(const std::string& s, size_t pos) {
    snapToBoundary(s, pos);
    while (pos > 0) {
        size_t p = prevBoundary(s, pos);
        if (isWordCp(s, p))
            break;
        pos = p;
    }
    while (pos > 0) {
        size_t p = prevBoundary(s, pos);
        if (!isWordCp(s, p))
            break;
        pos = p;
    }
    return pos;
}

size_t wordRightBoundary(const std::string& s, size_t pos) {
    snapToBoundary(s, pos);
    while (pos < s.size() && isWordCp(s, pos))
        pos = nextBoundary(s, pos);
    while (pos < s.size() && !isWordCp(s, pos))
        pos = nextBoundary(s, pos);
    return pos;
}

// Multiline logical-line helpers (lines separated by '\n').
size_t paragraphStartAt(const std::string& s, size_t pos) {
    if (pos > s.size())
        pos = s.size();
    if (pos == 0)
        return 0;
    size_t nl = s.rfind('\n', pos - 1);
    return nl == std::string::npos ? 0 : nl + 1;
}

size_t paragraphEndAt(const std::string& s, size_t pos) {
    if (pos > s.size())
        pos = s.size();
    size_t nl = s.find('\n', pos);
    return nl == std::string::npos ? s.size() : nl;
}

size_t offsetAtColumn(const std::string& s, size_t lineStart, size_t lineEnd, size_t column) {
    size_t p = lineStart, col = 0;
    while (col < column && p < lineEnd) {
        p = nextBoundary(s, p);
        if (p > lineEnd)
            p = lineEnd;
        ++col;
    }
    return p;
}

size_t verticalLineCaret(const std::string& s, size_t caret, int dir) {
    snapToBoundary(s, caret);
    size_t lineStart = paragraphStartAt(s, caret);
    size_t lineEnd = paragraphEndAt(s, caret);
    size_t column = 0;
    for (size_t p = lineStart; p < caret && p < lineEnd; p = nextBoundary(s, p))
        ++column;
    if (dir < 0) {
        if (lineStart == 0)
            return caret;
        size_t prevEnd = lineStart - 1;  // '\n' terminating the previous logical line
        size_t prevStart = paragraphStartAt(s, prevEnd);
        return offsetAtColumn(s, prevStart, prevEnd, column);
    }
    if (lineEnd >= s.size())
        return caret;
    size_t nextStart = lineEnd + 1;
    size_t nextEnd = paragraphEndAt(s, nextStart);
    return offsetAtColumn(s, nextStart, nextEnd, column);
}

std::string normalizeInsertText(const std::string& in, bool multiline) {
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size(); ++i) {
        char c = in[i];
        if (c == '\r') {
            if (i + 1 < in.size() && in[i + 1] == '\n')
                ++i;
            if (multiline)
                out += '\n';
        } else if (c == '\n') {
            if (multiline)
                out += '\n';
        } else {
            out += c;
        }
    }
    return out;
}

std::string maskedBullets(size_t n) {
    std::string out;
    out.reserve(n * 3);
    for (size_t i = 0; i < n; ++i)
        out += "\xE2\x80\xA2";
    return out;
}

float maskedWidth(Gfx& g, size_t cps, const TextStyle& st) {
    if (cps == 0)
        return 0.0f;
    return g.textWidth(maskedBullets(cps), st);
}

// Pixel width of the display prefix before original byte offset `bytePos`.
float displayWidthBefore(Gfx& g, const std::string& value, const TextStyle& st, bool masked, size_t bytePos) {
    snapToBoundary(value, bytePos);
    if (masked)
        return maskedWidth(g, countCodepointsBefore(value, bytePos), st);
    if (bytePos == 0)
        return 0.0f;
    return g.textWidth(value.substr(0, bytePos), st);
}

// Nearest caret boundary in original value bytes to a click at clickX (text starts at textX).
size_t nearestCaretFromX(Gfx& g, const std::string& value, const TextStyle& st, bool masked, float clickX,
                         float textX) {
    if (value.empty())
        return 0;
    size_t best = 0;
    float bestDist = std::fabs(clickX - textX);
    size_t pos = 0, cps = 0;
    while (pos < value.size()) {
        pos = nextBoundary(value, pos);
        ++cps;
        float w = masked ? maskedWidth(g, cps, st) : g.textWidth(value.substr(0, pos), st);
        float d = std::fabs(clickX - (textX + w));
        if (d < bestDist) {
            bestDist = d;
            best = pos;
        }
    }
    return best;
}

struct WrapLine {
    size_t start = 0;
    size_t end = 0;
    float width = 0.0f;
};

// Greedy word wrap on UTF-8 byte offsets (matches the textArea layout; newlines split paragraphs).
std::vector<WrapLine> wrapTextLines(Gfx& g, const std::string& text, const TextStyle& st, float maxW) {
    std::vector<WrapLine> out;
    const size_t n = text.size();
    auto widthOf = [&](size_t a, size_t b) -> float {
        if (b <= a)
            return 0.0f;
        return g.textWidth(text.substr(a, b - a), st);
    };
    size_t paraStart = 0;
    for (;;) {
        size_t nl = text.find('\n', paraStart);
        size_t paraEnd = nl == std::string::npos ? n : nl;
        if (paraStart >= paraEnd) {
            out.push_back(WrapLine{paraStart, paraStart, 0.0f});
        } else {
            float totalW = widthOf(paraStart, paraEnd);
            if (maxW <= 0.0f || totalW <= maxW + 0.25f) {
                out.push_back(WrapLine{paraStart, paraEnd, totalW});
            } else {
                size_t lineStart = paraStart;
                size_t i = paraStart;
                while (i < paraEnd) {
                    size_t ws = i;
                    while (ws < paraEnd && text[ws] == ' ')
                        ++ws;
                    if (ws >= paraEnd) {
                        i = paraEnd;
                        break;
                    }
                    size_t we = ws;
                    while (we < paraEnd && text[we] != ' ')
                        ++we;
                    if (widthOf(lineStart, we) <= maxW + 0.25f) {
                        i = we;
                        continue;
                    }
                    if (ws > lineStart) {
                        bool hasContent = false;
                        for (size_t t = lineStart; t < i; ++t)
                            if (text[t] != ' ') {
                                hasContent = true;
                                break;
                            }
                        if (hasContent) {
                            out.push_back(WrapLine{lineStart, ws, widthOf(lineStart, ws)});
                            lineStart = ws;
                            i = ws;
                            continue;
                        }
                        if (widthOf(ws, we) <= maxW + 0.25f) {
                            lineStart = ws;
                            i = ws;
                            continue;
                        }
                    }
                    // Break a too-long word per codepoint.
                    size_t cp = ws;
                    while (cp < we) {
                        size_t nx = nextBoundary(text, cp);
                        if (nx > we)
                            nx = we;
                        if (cp > lineStart && widthOf(lineStart, nx) > maxW + 0.25f) {
                            out.push_back(WrapLine{lineStart, cp, widthOf(lineStart, cp)});
                            lineStart = cp;
                        }
                        cp = nx;
                    }
                    i = we;
                }
                if (lineStart < paraEnd)
                    out.push_back(WrapLine{lineStart, paraEnd, widthOf(lineStart, paraEnd)});
            }
        }
        if (nl == std::string::npos)
            break;
        paraStart = nl + 1;
        if (paraStart >= n) {
            out.push_back(WrapLine{paraStart, paraStart, 0.0f});
            break;
        }
    }
    return out;
}

size_t nearestOffsetOnLine(Gfx& g, const std::string& value, const WrapLine& line, const TextStyle& st, float clickX) {
    if (line.start >= line.end)
        return line.start;
    size_t best = line.start;
    float bestDist = std::fabs(clickX);
    size_t pos = line.start;
    while (pos < line.end) {
        size_t nx = nextBoundary(value, pos);
        if (nx > line.end)
            nx = line.end;
        float w = g.textWidth(value.substr(line.start, nx - line.start), st);
        float d = std::fabs(clickX - w);
        if (d < bestDist) {
            bestDist = d;
            best = nx;
        }
        pos = nx;
    }
    return best;
}

size_t textAreaOffsetAtPoint(Gfx& g, const std::string& value, const std::vector<WrapLine>& lines, const TextStyle& st,
                             const Rect& inner, float x, float y) {
    if (lines.empty())
        return 0;
    float lh = std::max(st.lh, 1.0f);
    int idx = (int)std::floor((y - inner.y) / lh);
    idx = std::clamp(idx, 0, (int)lines.size() - 1);
    return nearestOffsetOnLine(g, value, lines[(size_t)idx], st, x - inner.x);
}

}  // namespace

// ============================ Ui core ============================

void Ui::beginFrame(Gfx& gfx, const Palette& pal, float mouseX, float mouseY) {
    g = &gfx;
    t = &pal;
    mx = mouseX;
    my = mouseY;
    hits.clear();
    scrollAreas.clear();
    scrollStack.clear();
    bindingsTouched.clear();
    // Focus moved away from the field whose edit state we kept: drop the old caret state.
    if (!edit.id.empty() && edit.id != focus) {
        edit = InputEdit{};
        inputScrollX = 0.0f;
    }
    // Refresh hover from the last painted frame so hover styles are current during paint.
    std::string h = hitAt(mx, my);
    if (h != hot)
        hot = h;
}

void Ui::endFrame() {
    // Keep the bindings from the frame that was just painted (events read them between frames),
    // but drop anything that was not registered in this frame.
    for (auto it = bindings.begin(); it != bindings.end();) {
        if (!bindingsTouched.count(it->first))
            it = bindings.erase(it);
        else
            ++it;
    }
    bindingsTouched.clear();
    inputPointer = InputPointer{};
    // Double-buffer by swap: the painted frame becomes prevHits (used for hover/input until the
    // next paint) without copying every Hit id string and scroll area each frame.
    prevHits.swap(hits);
    prevScrollAreas.swap(scrollAreas);
}

void Ui::hit(const std::string& id, Rect r, bool focusable, UiCursor cursor) {
    if (id.empty() || r.w <= 0 || r.h <= 0)
        return;
    hits.push_back(Hit{id, r, focusable, cursor});
}

std::string Ui::hitAt(float x, float y) const {
    for (auto it = prevHits.rbegin(); it != prevHits.rend(); ++it) {
        if (it->rect.contains(x, y))
            return it->id;
    }
    return "";
}

void Ui::mouseMove(float x, float y) {
    mx = x;
    my = y;
    hot = hitAt(x, y);
    // An active press on a bound text input updates the pending drag position.
    if (!active.empty()) {
        auto it = bindings.find(active);
        if (it != bindings.end()) {
            if (inputPointer.id != active) {
                inputPointer.id = active;
                if (inputPressId == active) {
                    // A paint consumed the initial press: keep the original press anchor.
                    inputPointer.pressX = inputPressX;
                    inputPointer.pressY = inputPressY;
                } else {
                    inputPointer.pressX = x;
                    inputPointer.pressY = y;
                }
            }
            inputPointer.x = x;
            inputPointer.y = y;
            inputPointer.dragging = true;
        }
    }
}

void Ui::mouseDown(float x, float y) {
    mx = x;
    my = y;
    std::string id = hitAt(x, y);
    active = id;
    inputPointer = InputPointer{};
    inputPressId.clear();
    inputPressX = inputPressY = 0.0f;
    // Find topmost hit with this id to check focusability.
    bool focusable = false;
    for (auto it = prevHits.rbegin(); it != prevHits.rend(); ++it) {
        if (it->id == id) {
            focusable = it->focusable;
            break;
        }
    }
    if (!id.empty() && focusable)
        focus = id;
    else if (!id.empty() || !focusable)
        focus.clear();
    // A press on a bound input queues a click/drag to place the caret on the next paint.
    if (!id.empty() && bindings.find(id) != bindings.end()) {
        inputPressId = id;
        inputPressX = x;
        inputPressY = y;
        inputPointer.id = id;
        inputPointer.pressX = inputPointer.x = x;
        inputPointer.pressY = inputPointer.y = y;
        inputPointer.dragging = false;
    }
}

void Ui::mouseUp(float x, float y, std::string& outClicked) {
    mx = x;
    my = y;
    outClicked.clear();
    if (!active.empty() && hitAt(x, y) == active)
        outClicked = active;
    active.clear();
    inputPressId.clear();
    inputPressX = inputPressY = 0.0f;
}

float Ui::scrollBegin(const std::string& id, Rect viewport, float contentH) {
    contentH = std::max(contentH, 0.0f);
    float maxOff = std::max(0.0f, contentH - viewport.h);
    float& off = scrollOffsets[id];
    off = std::clamp(off, 0.0f, maxOff);
    int parent = scrollStack.empty() ? -1 : scrollStack.back();
    int index = (int)scrollAreas.size();
    scrollAreas.push_back(ScrollAreaInfo{id, viewport, contentH, parent});
    scrollStack.push_back(index);
    g->pushClip(viewport);
    return off;
}

void Ui::scrollEnd() {
    g->popClip();
    if (!scrollStack.empty())
        scrollStack.pop_back();
}

bool Ui::onWheel(float delta) {
    // Start at the topmost scroll area under the pointer, then walk its enclosing scroll chain.
    // A nested list with no overflow (or already at its end) forwards the wheel to the outer area,
    // so scrolling keeps working while the pointer sits over an inner control such as a key row.
    int idx = -1;
    for (int i = (int)prevScrollAreas.size() - 1; i >= 0; --i) {
        if (prevScrollAreas[(size_t)i].rect.contains(mx, my)) {
            idx = i;
            break;
        }
    }
    while (idx >= 0 && idx < (int)prevScrollAreas.size()) {
        const ScrollAreaInfo& area = prevScrollAreas[(size_t)idx];
        float maxOff = std::max(0.0f, area.contentH - area.rect.h);
        if (maxOff > 0.0f) {
            float& off = scrollOffsets[area.id];
            float next = std::clamp(off - delta, 0.0f, maxOff);
            if (next != off) {
                off = next;
                return true;
            }
        }
        idx = area.parent;
    }
    return false;
}

void Ui::clearBindings() {
    bindings.clear();
    bindingsTouched.clear();
    edit = InputEdit{};
    inputScrollX = 0.0f;
    inputPointer = InputPointer{};
    inputPressId.clear();
    inputPressX = inputPressY = 0.0f;
}
void Ui::bindInput(const std::string& id, std::string* value, bool multiline) {
    bindings[id] = BoundInput{value, multiline};
    bindingsTouched.insert(id);
}
std::string* Ui::focusedInput() const {
    auto it = bindings.find(focus);
    return it == bindings.end() ? nullptr : it->second.value;
}
bool Ui::focusedInputIsMultiline() const {
    auto it = bindings.find(focus);
    return it != bindings.end() && it->second.multiline;
}

void Ui::syncInputState() {
    auto it = bindings.find(focus);
    if (it == bindings.end() || !it->second.value) {
        if (!edit.id.empty() && edit.id != focus) {
            edit = InputEdit{};
            inputScrollX = 0.0f;
        }
        return;
    }
    const BoundInput& b = it->second;
    if (edit.id != focus || edit.value != b.value) {
        edit.id = focus;
        edit.value = b.value;
        edit.multiline = b.multiline;
        edit.caret = edit.anchor = b.value->size();
        edit.snapshot = *b.value;
        inputScrollX = 0.0f;
        return;
    }
    edit.multiline = b.multiline;
    if (*b.value != edit.snapshot) {
        // The bound string changed from outside the edit model (e.g. a picked candidate):
        // keep the caret safe, moving it to the new end when it sat at the old end.
        bool wasAtEnd = edit.caret == edit.snapshot.size() && edit.anchor == edit.snapshot.size();
        edit.snapshot = *b.value;
        if (wasAtEnd)
            edit.caret = edit.anchor = b.value->size();
        else {
            edit.caret = std::min(edit.caret, b.value->size());
            edit.anchor = std::min(edit.anchor, b.value->size());
        }
    }
    snapToBoundary(*b.value, edit.caret);
    snapToBoundary(*b.value, edit.anchor);
}

size_t Ui::inputCaretPos() const {
    auto it = bindings.find(focus);
    if (it == bindings.end() || !it->second.value)
        return 0;
    if (edit.id != focus || edit.value != it->second.value)
        return it->second.value->size();
    return std::min(edit.caret, it->second.value->size());
}

size_t Ui::inputAnchorPos() const {
    auto it = bindings.find(focus);
    if (it == bindings.end() || !it->second.value)
        return 0;
    if (edit.id != focus || edit.value != it->second.value)
        return it->second.value->size();
    return std::min(edit.anchor, it->second.value->size());
}

void Ui::setInputCaretAnchor(size_t caret, size_t anchor) {
    auto it = bindings.find(focus);
    if (it == bindings.end() || !it->second.value)
        return;
    syncInputState();
    const std::string* s = it->second.value;
    snapToBoundary(*s, caret);
    snapToBoundary(*s, anchor);
    edit.caret = caret;
    edit.anchor = anchor;
}

bool Ui::consumeInputPointer(const std::string& id, InputPointer& out) {
    if (inputPointer.id != id)
        return false;
    out = inputPointer;
    inputPointer = InputPointer{};
    return true;
}

bool Ui::insertFocused(const std::string& utf8) {
    auto it = bindings.find(focus);
    if (it == bindings.end() || !it->second.value)
        return false;
    syncInputState();
    std::string* s = it->second.value;
    std::string ins = normalizeInsertText(utf8, edit.multiline);
    if (ins.empty())
        return true;
    size_t a = std::min(edit.caret, edit.anchor);
    size_t b = std::max(edit.caret, edit.anchor);
    if (b > a)
        s->erase(a, b - a);
    s->insert(a, ins);
    edit.caret = edit.anchor = a + ins.size();
    edit.snapshot = *s;
    return true;
}

bool Ui::deleteFocusedSelection() {
    auto it = bindings.find(focus);
    if (it == bindings.end() || !it->second.value)
        return false;
    syncInputState();
    std::string* s = it->second.value;
    size_t a = std::min(edit.caret, edit.anchor);
    size_t b = std::max(edit.caret, edit.anchor);
    if (b <= a)
        return false;
    s->erase(a, b - a);
    edit.caret = edit.anchor = a;
    edit.snapshot = *s;
    return true;
}

bool Ui::backspaceFocused() {
    auto it = bindings.find(focus);
    if (it == bindings.end() || !it->second.value)
        return false;
    if (deleteFocusedSelection())
        return true;
    syncInputState();
    std::string* s = it->second.value;
    if (edit.caret == 0)
        return false;
    size_t p = prevBoundary(*s, edit.caret);
    s->erase(p, edit.caret - p);
    edit.caret = edit.anchor = p;
    edit.snapshot = *s;
    return true;
}

bool Ui::deleteFocused() {
    auto it = bindings.find(focus);
    if (it == bindings.end() || !it->second.value)
        return false;
    if (deleteFocusedSelection())
        return true;
    syncInputState();
    std::string* s = it->second.value;
    if (edit.caret >= s->size())
        return false;
    size_t nx = nextBoundary(*s, edit.caret);
    s->erase(edit.caret, nx - edit.caret);
    edit.snapshot = *s;
    return true;
}

bool Ui::deleteWordBackFocused() {
    auto it = bindings.find(focus);
    if (it == bindings.end() || !it->second.value)
        return false;
    if (deleteFocusedSelection())
        return true;
    syncInputState();
    std::string* s = it->second.value;
    if (edit.caret == 0)
        return false;
    size_t p = wordLeftBoundary(*s, edit.caret);
    if (p >= edit.caret)
        return false;
    s->erase(p, edit.caret - p);
    edit.caret = edit.anchor = p;
    edit.snapshot = *s;
    return true;
}

bool Ui::deleteWordForwardFocused() {
    auto it = bindings.find(focus);
    if (it == bindings.end() || !it->second.value)
        return false;
    if (deleteFocusedSelection())
        return true;
    syncInputState();
    std::string* s = it->second.value;
    if (edit.caret >= s->size())
        return false;
    size_t nx = wordRightBoundary(*s, edit.caret);
    if (nx <= edit.caret)
        return false;
    s->erase(edit.caret, nx - edit.caret);
    edit.anchor = edit.caret;
    edit.snapshot = *s;
    return true;
}

bool Ui::selectAllFocused() {
    auto it = bindings.find(focus);
    if (it == bindings.end() || !it->second.value)
        return false;
    syncInputState();
    edit.anchor = 0;
    edit.caret = it->second.value->size();
    return true;
}

std::string Ui::selectedFocusedText() const {
    auto it = bindings.find(focus);
    if (it == bindings.end() || !it->second.value)
        return "";
    const std::string* s = it->second.value;
    if (edit.id != focus || edit.value != s || *s != edit.snapshot || edit.caret == edit.anchor)
        return "";
    size_t a = std::min(edit.caret, edit.anchor);
    size_t b = std::min(std::max(edit.caret, edit.anchor), s->size());
    if (a >= b)
        return "";
    return s->substr(a, b - a);
}

bool Ui::moveFocusedCaret(CaretMove move, bool extendSelection) {
    auto it = bindings.find(focus);
    if (it == bindings.end() || !it->second.value)
        return false;
    syncInputState();
    std::string* s = it->second.value;
    bool multiline = edit.multiline;
    size_t caret = edit.caret;
    size_t anchor = edit.anchor;
    size_t selMin = std::min(caret, anchor);
    size_t selMax = std::max(caret, anchor);

    if (selMin != selMax && !extendSelection) {
        bool plainMove = (move == CaretMove::Left || move == CaretMove::Right || move == CaretMove::WordLeft ||
                          move == CaretMove::WordRight || move == CaretMove::Up || move == CaretMove::Down);
        if (plainMove) {
            bool backward = (move == CaretMove::Left || move == CaretMove::WordLeft || move == CaretMove::Up);
            size_t pos = backward ? selMin : selMax;
            edit.caret = edit.anchor = pos;
            return true;
        }
    }

    size_t next = caret;
    switch (move) {
        case CaretMove::Left:
            next = prevBoundary(*s, caret);
            break;
        case CaretMove::Right:
            next = nextBoundary(*s, caret);
            break;
        case CaretMove::WordLeft:
            next = wordLeftBoundary(*s, caret);
            break;
        case CaretMove::WordRight:
            next = wordRightBoundary(*s, caret);
            break;
        case CaretMove::Home:
            next = multiline ? paragraphStartAt(*s, caret) : 0;
            break;
        case CaretMove::End:
            next = multiline ? paragraphEndAt(*s, caret) : s->size();
            break;
        case CaretMove::DocStart:
            next = 0;
            break;
        case CaretMove::DocEnd:
            next = s->size();
            break;
        case CaretMove::Up:
            next = multiline ? verticalLineCaret(*s, caret, -1) : caret;
            break;
        case CaretMove::Down:
            next = multiline ? verticalLineCaret(*s, caret, 1) : caret;
            break;
    }
    if (extendSelection) {
        edit.caret = next;
        edit.anchor = anchor;
    } else {
        edit.caret = edit.anchor = next;
    }
    return true;
}

// ============================ Widgets ============================

namespace widgets {

static Color raiseHover(const Palette& t) {
    return t.dark ? brighten(t.raised, 1.18f) : t.raised_2;
}
static Color raisePress(const Palette& t) {
    return t.dark ? brighten(t.raised, 0.86f) : brighten(t.raised, 0.94f);
}

void btn(Ui& ui, const std::string& id, Rect r, const std::string& label, BtnKind kind, const Palette& t, bool small,
         bool enabled, std::optional<Icon> icon, float iconSize, HAlign align) {
    bool hover = enabled && ui.isHot(id);
    bool press = enabled && ui.isActive(id);
    Color bg = Color::transparent(), fg = t.text, border = Color::transparent();
    Color hov = Color::transparent(), prs = Color::transparent();
    if (!enabled) {
        fg = t.disabled;
        border = t.hairline_soft;
        if (kind == BtnKind::Primary || kind == BtnKind::Danger || kind == BtnKind::Secondary)
            bg = t.raised;
        else if (kind == BtnKind::Active)
            bg = t.accent_soft;
        else if (kind == BtnKind::SoftDanger)
            bg = t.danger.withA(0.06f);
    } else {
        switch (kind) {
            case BtnKind::Primary:
                bg = t.accent;
                fg = t.accent_ink;
                hov = brighten(t.accent, 1.08f);
                prs = brighten(t.accent, 0.9f);
                break;
            case BtnKind::Secondary:
                bg = t.raised;
                fg = t.text;
                hov = raiseHover(t);
                prs = raisePress(t);
                border = t.hairline;
                break;
            case BtnKind::Ghost:
                bg = Color::transparent();
                fg = t.text_soft;
                hov = t.hover;
                prs = t.press;
                break;
            case BtnKind::Subtle:
                bg = Color::transparent();
                fg = t.text;
                hov = t.hover;
                prs = t.press;
                border = t.hairline;
                break;
            case BtnKind::Active:
                bg = t.accent_soft;
                fg = t.accent_text;
                hov = t.accent.withA(0.20f);
                prs = t.accent.withA(0.26f);
                border = t.accent_line;
                break;
            case BtnKind::Danger:
                bg = t.danger;
                fg = t.danger_ink;
                hov = brighten(t.danger, 1.08f);
                prs = brighten(t.danger, 0.9f);
                break;
            case BtnKind::SoftDanger:
                bg = t.danger_soft;
                fg = t.danger_text;
                hov = t.danger.withA(0.20f);
                prs = t.danger.withA(0.28f);
                border = t.danger.withA(0.36f);
                break;
        }
    }
    Color fill = !enabled ? bg : press ? prs : hover ? hov : bg;
    float radius = small ? metrics::R_XS : metrics::R_SM;
    ui.g->fillRound(r, radius, fill);
    if (border.a > 0)
        ui.g->strokeRound(r, radius, border, 1.0f);
    const TextStyle& st = small ? ts::SMALL_MEDIUM : ts::LABEL;
    float px = small ? 9.0f : 12.0f;
    float gap = icon ? 6.0f : 0.0f;
    float tw = ui.g->textWidth(label, st);
    float iw = icon ? iconSize : 0.0f;
    float total = tw + (icon ? iw + gap : 0.0f);
    float sx = align == HAlign::Left ? r.x + px : r.cx() - total * 0.5f;
    if (icon) {
        drawIcon(*ui.g, *icon, Rect(sx, r.cy() - iconSize * 0.5f, iconSize, iconSize), fg);
        sx += iw + gap;
    }
    ui.g->drawText(Rect(sx, r.y, tw + 2.0f, r.h), label, st, fg, HAlign::Left, VAlign::Middle);
    if (enabled)
        ui.hit(id, r);
}

void iconBtn(Ui& ui, const std::string& id, Rect r, Icon icon, IconBtnKind kind, const Palette& t, float iconSize) {
    bool hover = ui.isHot(id), press = ui.isActive(id);
    Color bg = Color::transparent(), fg = t.muted, border = Color::transparent();
    switch (kind) {
        case IconBtnKind::Ghost:
            fg = t.muted;
            bg = press ? t.press : hover ? t.hover : Color::transparent();
            break;
        case IconBtnKind::Subtle:
            fg = t.text_soft;
            bg = press ? t.press : hover ? t.hover : t.raised;
            border = t.hairline;
            break;
        case IconBtnKind::Active:
            fg = t.accent_text;
            bg = press ? t.accent.withA(0.24f) : hover ? t.accent.withA(0.18f) : t.accent_soft;
            border = t.accent_line;
            break;
        case IconBtnKind::Accent:
            fg = t.accent_text;
            bg = press ? t.accent.withA(0.22f) : hover ? t.accent_soft : Color::transparent();
            break;
        case IconBtnKind::DangerGhost:
            fg = t.danger_text;
            bg = press ? t.danger.withA(0.24f) : hover ? t.danger_soft : Color::transparent();
            break;
    }
    float radius = r.w >= 28.0f ? metrics::R_SM : metrics::R_XS;
    if (bg.a > 0)
        ui.g->fillRound(r, radius, bg);
    if (border.a > 0)
        ui.g->strokeRound(r, radius, border, 1.0f);
    float side = std::min(r.w, r.h);
    drawIcon(*ui.g, icon, Rect(r.cx() - iconSize * 0.5f, r.cy() - iconSize * 0.5f, iconSize, iconSize), fg);
    (void)side;
    ui.hit(id, r);
}

float btnWidth(Ui& ui, const std::string& label, bool small, bool icon) {
    float tw = ui.g->textWidth(label, small ? ts::SMALL_MEDIUM : ts::LABEL);
    return tw + (small ? 18.0f : 24.0f) + (icon ? 6.0f + (small ? 14.0f : 15.0f) : 0.0f);
}

void textField(Ui& ui, const std::string& id, Rect r, std::string& value, const std::string& placeholder,
               const Palette& t, bool mono, bool invalid, bool secure, bool revealed, bool enabled) {
    bool focused = ui.isFocus(id);
    if (enabled) {
        ui.bindInput(id, &value, false);
        if (focused)
            ui.syncInputState();
    }
    Color border = invalid ? t.danger : focused ? t.focus : t.hairline;
    ui.g->fillRound(r, metrics::R_SM, t.input_bg);
    ui.g->strokeRound(r, metrics::R_SM, border, focused || invalid ? 1.5f : 1.0f);
    const bool masked = secure && !revealed;
    // One bullet per UTF-8 codepoint for masked fields; otherwise the raw value.
    std::string display = masked ? maskedBullets(countCodepointsBefore(value, value.size())) : value;
    const TextStyle& st = mono ? ts::MONO : ts::BODY;
    Color fg = enabled ? t.text : t.disabled;
    const float padX = 10.0f;
    Rect inner(r.x + padX, r.y, r.w - 2.0f * padX, r.h);
    const float avail = std::max(0.0f, inner.w);

    if (focused) {
        // Map a pending click/drag to the nearest character boundary (using the scroll shown so far).
        Ui::InputPointer ip;
        if (ui.consumeInputPointer(id, ip)) {
            float textX = inner.x - ui.inputScrollX;
            size_t pressPos = nearestCaretFromX(*ui.g, value, st, masked, ip.pressX, textX);
            size_t dragPos = nearestCaretFromX(*ui.g, value, st, masked, ip.x, textX);
            if (ip.dragging)
                ui.setInputCaretAnchor(dragPos, pressPos);
            else
                ui.setInputCaretAnchor(pressPos, pressPos);
        }
        size_t caret = ui.inputCaretPos();
        size_t anchor = ui.inputAnchorPos();
        float totalW = display.empty() ? 0.0f : ui.g->textWidth(display, st);
        float caretPx = displayWidthBefore(*ui.g, value, st, masked, caret);
        float maxScroll = std::max(0.0f, totalW - avail + 2.0f);
        float s = ui.inputScrollX;
        if (caretPx > s + avail - 2.0f)
            s = caretPx - avail + 2.0f;
        else if (caretPx < s)
            s = caretPx;
        s = std::clamp(s, 0.0f, maxScroll);
        ui.inputScrollX = s;
        ui.g->pushClip(Rect(inner.x - 1.0f, inner.y, inner.w + 2.0f, inner.h));
        if (display.empty()) {
            if (!placeholder.empty())
                ui.g->drawText(Rect(inner.x, inner.y, inner.w, inner.h), placeholder, st, t.faint, HAlign::Left,
                               VAlign::Middle, (unsigned)TextFlags::Ellipsis);
        } else {
            if (anchor != caret) {
                size_t a = std::min(anchor, caret);
                size_t b = std::max(anchor, caret);
                float x0 = displayWidthBefore(*ui.g, value, st, masked, a) - s;
                float x1 = displayWidthBefore(*ui.g, value, st, masked, b) - s;
                ui.g->fillRect(Rect(inner.x + x0, r.cy() - 9.0f, std::max(0.0f, x1 - x0), 18.0f),
                               t.accent.withA(0.32f));
            }
            ui.g->drawText(Rect(inner.x - s, inner.y, totalW + 4.0f, inner.h), display, st, fg, HAlign::Left,
                           VAlign::Middle);
        }
        ui.g->fillRect(Rect(inner.x - s + caretPx, r.cy() - 9.0f, 1.5f, 18.0f), t.text);
        ui.g->popClip();
    } else if (display.empty()) {
        if (!placeholder.empty())
            ui.g->drawText(inner, placeholder, st, t.faint, HAlign::Left, VAlign::Middle,
                           (unsigned)TextFlags::Ellipsis);
    } else {
        // Unfocused long text keeps showing the tail.
        float tw = ui.g->textWidth(display, st);
        float shift = tw > avail ? tw - avail : 0.0f;
        ui.g->pushClip(Rect(inner.x - 1.0f, inner.y, inner.w + 2.0f, inner.h));
        ui.g->drawText(Rect(inner.x - shift, inner.y, tw + 4.0f, inner.h), display, st, fg, HAlign::Left,
                       VAlign::Middle);
        ui.g->popClip();
    }
    if (enabled)
        ui.hit(id, r, true);
}

void textArea(Ui& ui, const std::string& id, Rect r, std::string& value, const std::string& placeholder,
              const Palette& t, bool mono, bool invalid, bool enabled) {
    bool focused = ui.isFocus(id);
    if (enabled) {
        ui.bindInput(id, &value, true);
        if (focused)
            ui.syncInputState();
    }
    Color border = invalid ? t.danger : focused ? t.focus : t.hairline;
    ui.g->fillRound(r, metrics::R_SM, t.input_bg);
    ui.g->strokeRound(r, metrics::R_SM, border, focused || invalid ? 1.5f : 1.0f);
    const TextStyle& st = mono ? ts::MONO : ts::BODY;
    Rect inner(r.x + 10.0f, r.y + 8.0f, r.w - 20.0f, r.h - 16.0f);
    std::vector<WrapLine> lines = wrapTextLines(*ui.g, value, st, inner.w);
    if (focused) {
        Ui::InputPointer ip;
        if (ui.consumeInputPointer(id, ip)) {
            size_t pressPos = textAreaOffsetAtPoint(*ui.g, value, lines, st, inner, ip.pressX, ip.pressY);
            size_t dragPos = textAreaOffsetAtPoint(*ui.g, value, lines, st, inner, ip.x, ip.y);
            if (ip.dragging)
                ui.setInputCaretAnchor(dragPos, pressPos);
            else
                ui.setInputCaretAnchor(pressPos, pressPos);
        }
    }

    ui.g->pushClip(inner);
    if (value.empty()) {
        if (!placeholder.empty())
            ui.g->drawText(inner, placeholder, st, t.faint, HAlign::Left, VAlign::Top, (unsigned)TextFlags::Wrap);
    } else {
        Color fg = enabled ? t.text : t.disabled;
        if (focused) {
            size_t caret = ui.inputCaretPos();
            size_t anchor = ui.inputAnchorPos();
            if (anchor != caret) {
                size_t selMin = std::min(anchor, caret), selMax = std::max(anchor, caret);
                Color hi = t.accent.withA(0.32f);
                for (size_t i = 0; i < lines.size(); ++i) {
                    const WrapLine& ln = lines[i];
                    float lineTop = inner.y + (float)i * st.lh;
                    size_t a = std::max(selMin, ln.start);
                    size_t b = std::min(selMax, ln.end);
                    if (a < b) {
                        float x0 = ui.g->textWidth(value.substr(ln.start, a - ln.start), st);
                        float x1 = ui.g->textWidth(value.substr(ln.start, b - ln.start), st);
                        ui.g->fillRect(
                            Rect(inner.x + x0, lineTop + 1.0f, std::max(1.0f, x1 - x0), std::max(4.0f, st.lh - 2.0f)),
                            hi);
                    }
                    // Selected newline at the end of a logical line: small marker past the last glyph.
                    if (ln.end < value.size() && value[ln.end] == '\n' && selMin <= ln.end && selMax > ln.end) {
                        float xe = ui.g->textWidth(value.substr(ln.start, ln.end - ln.start), st);
                        ui.g->fillRect(Rect(inner.x + xe, lineTop + 1.0f, 5.0f, std::max(4.0f, st.lh - 2.0f)), hi);
                    }
                }
            }
        }
        for (size_t i = 0; i < lines.size(); ++i) {
            const WrapLine& ln = lines[i];
            if (ln.end > ln.start)
                ui.g->drawTextAt(inner.x, inner.y + (float)i * st.lh, value.substr(ln.start, ln.end - ln.start), st,
                                 fg);
        }
    }
    if (focused) {
        size_t caret = ui.inputCaretPos();
        int li = 0;
        for (int i = 0; i < (int)lines.size(); ++i) {
            if (caret >= lines[(size_t)i].start && caret <= lines[(size_t)i].end)
                li = i;
        }
        const WrapLine& cl = lines[(size_t)li];
        size_t cpos = std::clamp(caret, cl.start, cl.end);
        float cx = cpos > cl.start ? ui.g->textWidth(value.substr(cl.start, cpos - cl.start), st) : 0.0f;
        float cy = inner.y + (float)li * st.lh + 2.0f;
        ui.g->fillRect(Rect(inner.x + cx, cy, 1.5f, std::max(8.0f, st.lh - 4.0f)), t.text);
    }
    ui.g->popClip();
    if (enabled)
        ui.hit(id, r, true);
}

float chipWidth(Ui& ui, const std::string& label) {
    return ui.g->textWidth(label, ts::SMALL_MEDIUM) + 18.0f;
}

float chip(Ui& ui, const std::string& id, float x, float y, const std::string& label, bool selected, const Palette& t,
           bool interactive) {
    float w = chipWidth(ui, label);
    Rect r(x, y, w, 24.0f);
    bool hover = interactive && ui.isHot(id), press = interactive && ui.isActive(id);
    Color fill = selected ? t.accent_soft : Color::transparent();
    if (interactive) {
        if (press)
            fill = t.press;
        else if (hover)
            fill = selected ? t.accent.withA(0.18f) : t.hover;
    }
    if (fill.a > 0)
        ui.g->fillRound(r, 12.0f, fill);
    ui.g->strokeRound(r, 12.0f, selected ? t.accent_line : t.hairline, 1.0f);
    ui.g->drawText(r, label, ts::SMALL_MEDIUM, selected ? t.accent_text : t.muted, HAlign::Center, VAlign::Middle);
    if (interactive)
        ui.hit(id, r);
    return w;
}

float filterChip(Ui& ui, const std::string& id, float x, float y, const std::string& label, bool selected,
                 const Palette& t) {
    return chip(ui, id, x, y, label, selected, t, true);
}

float drawBadge(Gfx& g, float x, float y, const std::string& label, BadgeTone tone, const Palette& t) {
    Color bg, fg;
    switch (tone) {
        case BadgeTone::Neutral:
            bg = t.raised_2;
            fg = t.text_soft;
            break;
        case BadgeTone::Accent:
            bg = t.accent_soft;
            fg = t.accent_text;
            break;
        case BadgeTone::Success:
            bg = t.success_soft;
            fg = t.success_text;
            break;
        case BadgeTone::Danger:
            bg = t.danger_soft;
            fg = t.danger_text;
            break;
        case BadgeTone::Info:
            bg = t.focus.withA(0.13f);
            fg = t.focus;
            break;
    }
    float w = badgeWidth(g, label);
    Rect r(x, y, w, 20.0f);
    g.fillRound(r, metrics::R_XS, bg);
    g.drawText(r, label, ts::MICRO, fg, HAlign::Center, VAlign::Middle);
    return w;
}
float badgeWidth(Gfx& g, const std::string& label) {
    return g.textWidth(label, ts::MICRO) + 14.0f;
}

float kbdWidth(Gfx& g, const std::string& label) {
    return g.textWidth(label, ts::MONO_MICRO) + 12.0f;
}
float drawKbd(Gfx& g, float x, float y, const std::string& label, const Palette& t) {
    float w = kbdWidth(g, label);
    Rect r(x, y, w, 20.0f);
    g.fillRound(r, metrics::R_XS, t.kbd_bg);
    g.strokeRound(r, metrics::R_XS, t.hairline, 1.0f);
    g.drawText(r, label, ts::MONO_MICRO, t.muted, HAlign::Center, VAlign::Middle);
    return w;
}

void dot(Gfx& g, float cx, float cy, float r, Color c) {
    g.fillCircle(cx, cy, r, c);
}

void switchVisual(Gfx& g, float x, float y, bool on, bool enabled, const Palette& t) {
    Color track = !enabled ? t.hairline_soft : on ? t.accent : t.raised_2;
    Color knob = !enabled ? t.faint : on ? t.accent_ink : t.muted;
    Color border = (on && enabled) ? Color::transparent() : t.hairline;
    Rect r(x, y, 34.0f, 20.0f);
    g.fillRound(r, 10.0f, track);
    if (border.a > 0)
        g.strokeRound(r, 10.0f, border, 1.0f);
    float kx = on ? (34.0f - 16.0f - 2.0f) : 2.0f;
    g.fillRound(Rect(x + kx, y + 2.0f, 16.0f, 16.0f), 8.0f, knob);
}

float switchRow(Ui& ui, const std::string& id, float x, float y, float w, const std::string& label,
                const std::string& help, bool on, bool enabled, const Palette& t) {
    float contentW = w - 20.0f - 34.0f - 12.0f;
    float helpH = help.empty() ? 0.0f : ui.g->measureText(help, ts::SMALL, contentW, (unsigned)TextFlags::Wrap).height;
    float h = 14.0f + ts::BODY_MEDIUM.lh + (help.empty() ? 0.0f : 2.0f + helpH);
    Rect r(x, y, w, h);
    bool hover = enabled && ui.isHot(id), press = enabled && ui.isActive(id);
    if (enabled && (hover || press))
        ui.g->fillRound(r, metrics::R_SM, press ? t.press : t.hover);
    ui.g->drawText(Rect(x + 10.0f, y + 7.0f, contentW, ts::BODY_MEDIUM.lh), label, ts::BODY_MEDIUM,
                   enabled ? t.text : t.disabled, HAlign::Left, VAlign::Middle, (unsigned)TextFlags::Ellipsis);
    if (!help.empty())
        ui.g->drawText(Rect(x + 10.0f, y + 7.0f + ts::BODY_MEDIUM.lh + 2.0f, contentW, helpH), help, ts::SMALL, t.muted,
                       HAlign::Left, VAlign::Top, (unsigned)TextFlags::Wrap);
    switchVisual(*ui.g, x + w - 10.0f - 34.0f, y + (h - 20.0f) * 0.5f, on, enabled, t);
    if (enabled)
        ui.hit(id, r);
    return h;
}

void switchRowOnly(Gfx& g, float x, float y, const std::string& label, const std::string& help, bool on, bool enabled,
                   const Palette& t) {
    // Simple drawing helper for non-interactive switch rows (no-wrap help).
    g.drawText(Rect(x, y, 300, ts::BODY_MEDIUM.lh), label, ts::BODY_MEDIUM, enabled ? t.text : t.disabled, HAlign::Left,
               VAlign::Middle);
    if (!help.empty())
        g.drawText(Rect(x, y + ts::BODY_MEDIUM.lh + 2.0f, 300, 17), help, ts::SMALL, t.muted, HAlign::Left,
                   VAlign::Top);
    switchVisual(g, x + 330.0f, y, on, enabled, t);
}

float inlineSwitch(Ui& ui, const std::string& id, float x, float y, bool on, const Palette& t) {
    Rect r(x, y, 42.0f, 28.0f);
    if (ui.isHot(id) || ui.isActive(id))
        ui.g->fillRound(r, metrics::R_XS, ui.isActive(id) ? t.press : t.hover);
    switchVisual(*ui.g, x + 4.0f, y + 4.0f, on, true, t);
    ui.hit(id, r);
    return 42.0f;
}

void segmented(Ui& ui, const std::string& prefix, float x, float y, float w, const std::vector<std::string>& options,
               int selected, const Palette& t) {
    const float H = 30.0f, pad = 2.0f;
    int n = std::max(1, (int)options.size());
    float segW = (w - 2.0f * pad) / n;
    int idx = std::clamp(selected, 0, n - 1);
    Rect track(x, y, w, H);
    ui.g->fillRound(track, metrics::R_SM, t.dark ? t.input_bg : t.raised_2);
    ui.g->strokeRound(track, metrics::R_SM, t.hairline, 1.0f);
    Rect ind(x + pad + idx * segW, y + pad, segW, H - 2 * pad);
    ui.g->fillRound(ind, metrics::R_XS, t.dark ? t.raised_2 : t.panel);
    ui.g->strokeRound(ind, metrics::R_XS, t.hairline, 1.0f);
    for (int i = 0; i < n; ++i) {
        Rect sr(x + pad + i * segW, y + pad, segW, H - 2 * pad);
        std::string id = prefix + ":" + std::to_string(i);
        if (i != idx && ui.isHot(id))
            ui.g->fillRound(sr, metrics::R_XS, t.hover);
        ui.g->drawText(sr, options[i], i == idx ? ts::SMALL_MEDIUM : ts::SMALL, i == idx ? t.text : t.muted,
                       HAlign::Center, VAlign::Middle);
        ui.hit(id, sr);
    }
}

void radioDot(Gfx& g, float x, float y, bool selected, const Palette& t, float size) {
    g.fillCircle(x + size * 0.5f, y + size * 0.5f, size * 0.5f - 1.0f, t.input_bg);
    if (selected)
        g.strokeCircle(x + size * 0.5f, y + size * 0.5f, size * 0.5f - 3.0f, t.accent, 5.0f);
    else
        g.strokeCircle(x + size * 0.5f, y + size * 0.5f, size * 0.5f - 0.75f, t.hairline, 1.5f);
}

float formSection(Gfx& g, float x, float y, const std::string& title, const Palette& t) {
    g.fillRound(Rect(x, y + 4.0f, 3.0f, 12.0f), 1.5f, t.accent);
    g.drawText(Rect(x + 10.0f, y, 500.0f, 20.0f), title, ts::SMALL_MEDIUM, t.text_soft, HAlign::Left, VAlign::Middle);
    return 20.0f;
}

float noteHeight(Gfx& g, float w, const std::string& title, const std::string& body, const Palette& t) {
    (void)t;
    float tw = w - 20.0f - 16.0f - 9.0f;
    float h = 20.0f + g.measureText(body, ts::SMALL, tw, (unsigned)TextFlags::Wrap).height;
    if (!title.empty())
        h += ts::SMALL_MEDIUM.lh + 2.0f;
    return h;
}

float note(Ui& ui, float x, float y, float w, NoteTone tone, Icon icon, const std::string& title,
           const std::string& body, const Palette& t) {
    Color bg, border, fg;
    switch (tone) {
        case NoteTone::Info:
            bg = t.raised;
            border = t.hairline;
            fg = t.text_soft;
            break;
        case NoteTone::Warning:
            bg = t.warning_soft;
            border = t.warning.withA(0.42f);
            fg = t.warning_text;
            break;
        case NoteTone::Danger:
            bg = t.danger_soft;
            border = t.danger.withA(0.36f);
            fg = t.danger_text;
            break;
        case NoteTone::Success:
            bg = t.success_soft;
            border = t.success.withA(0.34f);
            fg = t.success_text;
            break;
    }
    float tw = w - 20.0f - 16.0f - 9.0f;
    float bodyH = ui.g->measureText(body, ts::SMALL, tw, (unsigned)TextFlags::Wrap).height;
    float h = 20.0f + bodyH + (title.empty() ? 0.0f : ts::SMALL_MEDIUM.lh + 2.0f);
    Rect r(x, y, w, h);
    ui.g->fillRound(r, metrics::R_MD, bg);
    ui.g->strokeRound(r, metrics::R_MD, border, 1.0f);
    drawIcon(*ui.g, icon, Rect(x + 10.0f, y + 11.0f, 16.0f, 16.0f), fg);
    float cx = x + 10.0f + 16.0f + 9.0f, cy = y + 10.0f;
    if (!title.empty()) {
        ui.g->drawText(Rect(cx, cy, tw, ts::SMALL_MEDIUM.lh), title, ts::SMALL_MEDIUM, fg, HAlign::Left,
                       VAlign::Middle);
        cy += ts::SMALL_MEDIUM.lh + 2.0f;
    }
    ui.g->drawText(Rect(cx, cy, tw, bodyH), body, ts::SMALL, t.text_soft, HAlign::Left, VAlign::Top,
                   (unsigned)TextFlags::Wrap);
    return h;
}

void progressBar(Gfx& g, Rect r, float frac, Color fill, const Palette& t) {
    float radius = r.h * 0.5f;
    g.fillRound(r, radius, t.dark ? t.raised : t.raised_2);
    float f = std::clamp(frac, 0.0f, 1.0f);
    if (f > 0.0f)
        g.fillRound(Rect(r.x, r.y, std::max(r.h, r.w * f), r.h), radius, fill);
}

void scrim(Gfx& g, Rect full, const Palette& t) {
    g.fillRect(full, t.scrim);
}

void dialogBox(Gfx& g, Rect r, const Palette& t, bool dangerBorder) {
    g.shadow(r, metrics::R_XL, 10.0f, t.shadow);
    g.fillRound(r, metrics::R_XL, t.panel);
    g.strokeRound(r, metrics::R_XL, dangerBorder ? t.danger.withA(0.6f) : t.overlay_border, 1.0f);
}

float dialogHeader(Ui& ui, Rect r, const std::string& title, const std::string& subtitle, const Palette& t,
                   const std::string& closeId) {
    float x = r.x + 22.0f, y = r.y + 18.0f;
    float closeSize = 30.0f;
    float textW = r.w - 44.0f - closeSize - 6.0f;
    float subH =
        subtitle.empty() ? 0.0f : ui.g->measureText(subtitle, ts::SMALL, textW, (unsigned)TextFlags::Wrap).height;
    ui.g->drawText(Rect(x, y, textW, ts::H1.lh), title, ts::H1, t.text, HAlign::Left, VAlign::Middle);
    if (!subtitle.empty()) {
        ui.g->drawText(Rect(x, y + ts::H1.lh + 3.0f, textW, subH), subtitle, ts::SMALL, t.muted, HAlign::Left,
                       VAlign::Top, (unsigned)TextFlags::Wrap);
    }
    float bottom = y + ts::H1.lh + (subtitle.empty() ? 0.0f : 3.0f + subH) + 14.0f;
    if (!closeId.empty()) {
        iconBtn(ui, closeId, Rect(r.r() - 14.0f - closeSize, r.y + 12.0f, closeSize, closeSize), Icon::X,
                IconBtnKind::Ghost, t, 17.0f);
    }
    ui.g->fillRect(Rect(r.x, bottom, r.w, 1.0f), t.hairline_soft);
    return bottom;
}

float fieldLabel(Gfx& g, float x, float y, const std::string& label, const std::string& error, const Palette& t) {
    g.drawText(Rect(x, y, 600.0f, ts::LABEL.lh), label, ts::LABEL, error.empty() ? t.text_soft : t.danger_text,
               HAlign::Left, VAlign::Middle);
    float h = ts::LABEL.lh;
    if (!error.empty()) {
        auto tm = g.measureText(error, ts::SMALL, 800.0f, 0);
        g.drawText(Rect(x, y + h + 3.0f, 800.0f, tm.height), error, ts::SMALL, t.danger_text, HAlign::Left,
                   VAlign::Top);
        h += 3.0f + tm.height;
    }
    return h;
}

}  // namespace widgets
