#include "ui/ui.h"
#include <algorithm>
#include <cmath>

// ============================ Ui core ============================

void Ui::beginFrame(Gfx& gfx, const Palette& pal, float mouseX, float mouseY) {
    g = &gfx;
    t = &pal;
    mx = mouseX;
    my = mouseY;
    hits.clear();
    scrollAreas.clear();
    bindings.clear();
    // Refresh hover from the last painted frame so hover styles are current during paint.
    std::string h = hitAt(mx, my);
    if (h != hot)
        hot = h;
}

void Ui::endFrame() {
    prevHits = hits;
    prevScrollAreas = scrollAreas;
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
}

void Ui::mouseDown(float x, float y) {
    mx = x;
    my = y;
    std::string id = hitAt(x, y);
    active = id;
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
}

void Ui::mouseUp(float x, float y, std::string& outClicked) {
    mx = x;
    my = y;
    outClicked.clear();
    if (!active.empty() && hitAt(x, y) == active)
        outClicked = active;
    active.clear();
}

float Ui::scrollBegin(const std::string& id, Rect viewport, float contentH) {
    contentH = std::max(contentH, 0.0f);
    float maxOff = std::max(0.0f, contentH - viewport.h);
    float& off = scrollOffsets[id];
    off = std::clamp(off, 0.0f, maxOff);
    scrollAreas.push_back(ScrollAreaInfo{id, viewport, contentH});
    g->pushClip(viewport);
    return off;
}

void Ui::scrollEnd() {
    g->popClip();
}

bool Ui::onWheel(float delta) {
    for (auto it = prevScrollAreas.rbegin(); it != prevScrollAreas.rend(); ++it) {
        if (it->rect.contains(mx, my)) {
            float maxOff = std::max(0.0f, it->contentH - it->rect.h);
            if (maxOff <= 0)
                return false;
            float& off = scrollOffsets[it->id];
            float next = std::clamp(off - delta, 0.0f, maxOff);
            if (next != off) {
                off = next;
                return true;
            }
            return false;
        }
    }
    return false;
}

void Ui::clearBindings() {
    bindings.clear();
}
void Ui::bindInput(const std::string& id, std::string* value) {
    bindings[id] = value;
}
std::string* Ui::focusedInput() const {
    auto it = bindings.find(focus);
    return it == bindings.end() ? nullptr : it->second;
}
static void popUtf8(std::string& s) {
    while (!s.empty()) {
        unsigned char c = (unsigned char)s.back();
        s.pop_back();
        if ((c & 0xC0) != 0x80)
            break;
    }
}
bool Ui::insertFocused(const std::string& utf8) {
    std::string* s = focusedInput();
    if (!s)
        return false;
    s->append(utf8);
    return true;
}
bool Ui::backspaceFocused() {
    std::string* s = focusedInput();
    if (!s || s->empty())
        return false;
    popUtf8(*s);
    return true;
}
bool Ui::deleteFocused() {
    return false;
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
    Color border = invalid ? t.danger : focused ? t.focus : t.hairline;
    ui.g->fillRound(r, metrics::R_SM, t.input_bg);
    ui.g->strokeRound(r, metrics::R_SM, border, focused || invalid ? 1.5f : 1.0f);
    std::string display = value;
    if (secure && !revealed) {
        // one bullet per UTF-8 codepoint
        size_t n = 0;
        for (unsigned char c : value)
            if ((c & 0xC0) != 0x80)
                ++n;
        display.assign(n, '*');
        // Use a nicer bullet in UTF-8.
        display.clear();
        for (size_t i = 0; i < n; ++i)
            display += "\xE2\x80\xA2";
    }
    const TextStyle& st = mono ? ts::MONO : ts::BODY;
    Color fg = enabled ? t.text : t.disabled;
    float padX = 10.0f;
    Rect inner(r.x + padX, r.y, r.w - 2 * padX, r.h);
    if (display.empty()) {
        if (!placeholder.empty())
            ui.g->drawText(inner, placeholder, st, t.faint, HAlign::Left, VAlign::Middle,
                           (unsigned)TextFlags::Ellipsis);
    } else {
        float tw = ui.g->textWidth(display, st);
        float avail = inner.w;
        float shift = tw > avail ? tw - avail : 0.0f;
        ui.g->pushClip(Rect(inner.x - 1.0f, inner.y, inner.w + 1.0f, inner.h));
        ui.g->drawText(Rect(inner.x - shift, inner.y, tw + 4.0f, inner.h), display, st, fg, HAlign::Left,
                       VAlign::Middle);
        ui.g->popClip();
    }
    if (focused) {
        std::string shown = display;
        float tw = shown.empty() ? 0.0f : ui.g->textWidth(shown, st);
        float avail = inner.w;
        float cx = inner.x + std::min(tw, avail) + 1.0f;
        ui.g->fillRect(Rect(cx, r.cy() - 9.0f, 1.5f, 18.0f), t.text);
    }
    if (enabled) {
        ui.bindInput(id, &value);
        ui.hit(id, r, true);
    }
}

void textArea(Ui& ui, const std::string& id, Rect r, std::string& value, const std::string& placeholder,
              const Palette& t, bool mono, bool invalid, bool enabled) {
    bool focused = ui.isFocus(id);
    Color border = invalid ? t.danger : focused ? t.focus : t.hairline;
    ui.g->fillRound(r, metrics::R_SM, t.input_bg);
    ui.g->strokeRound(r, metrics::R_SM, border, focused || invalid ? 1.5f : 1.0f);
    const TextStyle& st = mono ? ts::MONO : ts::BODY;
    Rect inner(r.x + 10.0f, r.y + 8.0f, r.w - 20.0f, r.h - 16.0f);
    if (value.empty()) {
        if (!placeholder.empty())
            ui.g->drawText(inner, placeholder, st, t.faint, HAlign::Left, VAlign::Top, (unsigned)TextFlags::Wrap);
    } else {
        ui.g->drawText(inner, value, st, enabled ? t.text : t.disabled, HAlign::Left, VAlign::Top,
                       (unsigned)TextFlags::Wrap);
    }
    if (focused && !value.empty()) {
        // caret after the last line
        auto tm = ui.g->measureText(value, st, inner.w, (unsigned)TextFlags::Wrap);
        ui.g->fillRect(
            Rect(inner.x +
                     (tm.lines ? std::min(inner.w - 2.0f,
                                          ui.g->textWidth(value.substr(value.find_last_of('\n') == std::string::npos
                                                                           ? 0
                                                                           : value.find_last_of('\n') + 1),
                                                          st))
                               : 0.0f) +
                     1.0f,
                 inner.y + std::max(0, tm.lines - 1) * st.lh + 2.0f, 1.5f, 16.0f),
            t.text);
    }
    if (enabled) {
        ui.bindInput(id, &value);
        ui.hit(id, r, true);
    }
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
