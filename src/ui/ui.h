// Immediate-mode UI helper layer: hit testing, focus, inputs and shared CppTerm widgets.
#pragma once
#include "platform/gfx.h"
#include "ui/icons.h"
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <string>
#include <functional>
#include <optional>

enum class BtnKind { Primary, Secondary, Ghost, Subtle, Active, Danger, SoftDanger };
enum class IconBtnKind { Ghost, Subtle, Active, Accent, DangerGhost };
enum class BadgeTone { Neutral, Accent, Success, Danger, Info };
enum class NoteTone { Info, Warning, Danger, Success };
// Cursor shape the Qt canvas shows while hovering a hit (focusable hits default to the I-beam).
enum class UiCursor { Default, ResizeH };
// Logical caret movement for text inputs.
enum class CaretMove { Left, Right, WordLeft, WordRight, Home, End, DocStart, DocEnd, Up, Down };

struct Hit {
    std::string id;
    Rect rect;
    bool focusable = false;
    UiCursor cursor = UiCursor::Default;
};

struct ScrollAreaInfo {
    std::string id;
    Rect rect;
    float contentH = 0;
    int parent = -1;  // index of the enclosing scroll area in the same frame (-1 = top-level)
};

class Ui {
public:
    Gfx* g = nullptr;
    const Palette* t = nullptr;
    std::vector<Hit> hits, prevHits;
    std::vector<ScrollAreaInfo> scrollAreas, prevScrollAreas;
    std::vector<int> scrollStack;
    std::unordered_map<std::string, float> scrollOffsets;
    std::string hot, active, focus, focusReturn;
    float mx = -10000, my = -10000;
    float wheelAccum = 0;
    // Animated by the Qt presentation layer (1.0 = fully shown).
    float overlayAnim = 1.0f;
    float toastAnim = 1.0f;
    float hoverAnim = 1.0f;

    void beginFrame(Gfx& gfx, const Palette& pal, float mouseX, float mouseY);
    void endFrame();

    void hit(const std::string& id, Rect r, bool focusable = false, UiCursor cursor = UiCursor::Default);
    bool isHot(const std::string& id) const { return hot == id; }
    bool isActive(const std::string& id) const { return active == id; }
    bool isFocus(const std::string& id) const { return focus == id; }
    std::string hitAt(float x, float y) const;
    void mouseMove(float x, float y);
    // Returns true if focus changed, sets active to the hit under cursor.
    void mouseDown(float x, float y);
    // Returns true if focus changed to a focusable control (active still holds the pressed id).
    // Returns the clicked id via outId; empty when released outside the pressed hit.
    void mouseUp(float x, float y, std::string& outClicked);

    // Scroll helpers (logical coords). scrollBegin returns the current Y offset; contentH must be total height.
    float scrollBegin(const std::string& id, Rect viewport, float contentH);
    void scrollEnd();
    // Wheel event at logical mouse position; delta>0 scrolls up. Returns true if anything scrolled.
    bool onWheel(float delta);

    // Text input bindings for the focused field.
    void clearBindings();
    void bindInput(const std::string& id, std::string* value, bool multiline = false);
    std::string* focusedInput() const;
    bool focusedInputIsMultiline() const;
    bool insertFocused(const std::string& utf8);
    bool backspaceFocused();
    bool deleteFocused();
    bool deleteWordBackFocused();
    bool deleteWordForwardFocused();
    bool moveFocusedCaret(CaretMove move, bool extendSelection);
    bool selectAllFocused();
    std::string selectedFocusedText() const;
    bool deleteFocusedSelection();
    size_t inputCaretPos() const;
    size_t inputAnchorPos() const;
    void syncInputState();
    // Snap caret/anchor into the focused value (used by text widgets when mapping a click/drag).
    void setInputCaretAnchor(size_t caret, size_t anchor);
    // Pending pointer press/drag on a focused input, consumed during paint by textField/textArea.
    struct InputPointer {
        std::string id;
        float pressX = 0, pressY = 0;
        float x = 0, y = 0;
        bool dragging = false;
    };
    InputPointer inputPointer;
    bool consumeInputPointer(const std::string& id, InputPointer& out);
    // Horizontal scroll offset for the focused single-line input (kept across frames).
    float inputScrollX = 0.0f;

private:
    struct BoundInput {
        std::string* value = nullptr;
        bool multiline = false;
    };
    struct InputEdit {
        std::string id;
        std::string* value = nullptr;
        size_t caret = 0;
        size_t anchor = 0;
        bool multiline = false;
        std::string snapshot;  // last value this state was synced/edited against
    };
    std::unordered_map<std::string, BoundInput> bindings;
    std::unordered_set<std::string> bindingsTouched;
    InputEdit edit;
    // Press position retained across frames so drag selection keeps its original anchor even
    // when a paint consumes inputPointer between mouseDown and the first drag move.
    std::string inputPressId;
    float inputPressX = 0.0f;
    float inputPressY = 0.0f;
};

// ---- shared widgets (all coordinates logical px) ----
namespace widgets {
// Buttons. When enabled=false the control is drawn disabled and registers no hit.
void btn(Ui& ui, const std::string& id, Rect r, const std::string& label, BtnKind kind, const Palette& t,
         bool small = false, bool enabled = true, std::optional<Icon> icon = std::nullopt, float iconSize = 14.0f,
         HAlign align = HAlign::Center);
void iconBtn(Ui& ui, const std::string& id, Rect r, Icon icon, IconBtnKind kind, const Palette& t,
             float iconSize = 17.0f);
float btnWidth(Ui& ui, const std::string& label, bool small = false, bool icon = false);

// Text inputs (register focusable hit + bind value).
void textField(Ui& ui, const std::string& id, Rect r, std::string& value, const std::string& placeholder,
               const Palette& t, bool mono = false, bool invalid = false, bool secure = false, bool revealed = false,
               bool enabled = true);
void textArea(Ui& ui, const std::string& id, Rect r, std::string& value, const std::string& placeholder,
              const Palette& t, bool mono = false, bool invalid = false, bool enabled = true);

// Small pieces.
float chip(Ui& ui, const std::string& id, float x, float y, const std::string& label, bool selected, const Palette& t,
           bool interactive = true);
float chipWidth(Ui& ui, const std::string& label);
float filterChip(Ui& ui, const std::string& id, float x, float y, const std::string& label, bool selected,
                 const Palette& t);
float drawBadge(Gfx& g, float x, float y, const std::string& label, BadgeTone tone, const Palette& t);
float badgeWidth(Gfx& g, const std::string& label);
float drawKbd(Gfx& g, float x, float y, const std::string& label, const Palette& t);
float kbdWidth(Gfx& g, const std::string& label);
void dot(Gfx& g, float cx, float cy, float r, Color c);
void switchVisual(Gfx& g, float x, float y, bool on, bool enabled, const Palette& t);
float switchRow(Ui& ui, const std::string& id, float x, float y, float w, const std::string& label,
                const std::string& help, bool on, bool enabled, const Palette& t);
void switchRowOnly(Gfx& g, float x, float y, const std::string& label, const std::string& help, bool on, bool enabled,
                   const Palette& t);
float inlineSwitch(Ui& ui, const std::string& id, float x, float y, bool on, const Palette& t);
// Segmented control: total width w, height 30. Registers segment hits with ids prefix + ":0..n-1".
void segmented(Ui& ui, const std::string& prefix, float x, float y, float w, const std::vector<std::string>& options,
               int selected, const Palette& t);
void radioDot(Gfx& g, float x, float y, bool selected, const Palette& t, float size = 16.0f);
float formSection(Gfx& g, float x, float y, const std::string& title, const Palette& t);
// Callout box. Returns height drawn.
float note(Ui& ui, float x, float y, float w, NoteTone tone, Icon icon, const std::string& title,
           const std::string& body, const Palette& t);
float noteHeight(Gfx& g, float w, const std::string& title, const std::string& body, const Palette& t);
void progressBar(Gfx& g, Rect r, float frac, Color fill, const Palette& t);
// Overlay scrim + dialog surface. Returns the dialog rect. Height is computed/clamped by caller.
void scrim(Gfx& g, Rect full, const Palette& t);
void dialogBox(Gfx& g, Rect r, const Palette& t, bool dangerBorder = false);
// Dialog header; returns the y just below its bottom divider.
float dialogHeader(Ui& ui, Rect r, const std::string& title, const std::string& subtitle, const Palette& t,
                   const std::string& closeId = "overlay:close");
// Label + error/helper text helper. Returns total height.
float fieldLabel(Gfx& g, float x, float y, const std::string& label, const std::string& error, const Palette& t);
}  // namespace widgets
