#include "app/app.h"
#include "app/live.h"
#include <algorithm>

namespace {

float termLineH(const Tab& tab, const App& app) {
    (void)tab;
    float px = std::max(app.settings.termPx, 6.0f);
    return px * 1.52f;
}

// Advance width of one UTF-8 codepoint in the terminal font (monospace cell width).
float cellWidth(Gfx& g, const App& app) {
    TextStyle st = ts::term(std::max(app.settings.termPx, 6.0f));
    return g.textWidth("M", st);
}

std::string nextCodepoint(const std::string& s, size_t pos) {
    if (pos >= s.size())
        return " ";
    size_t e = pos + 1;
    while (e < s.size() && ((unsigned char)s[e] & 0xC0) == 0x80)
        ++e;
    return s.substr(pos, e - pos);
}

void drawStyledText(Gfx& g, float& cx, float y, const std::string& text, const TextStyle& base, Color color, bool bold,
                    bool underline, float lh) {
    if (text.empty())
        return;
    TextStyle st = base;
    if (bold)
        st.face = FontFace::MonoBold;
    float w = g.drawTextAt(cx, y, text, st, color);
    if (underline)
        g.fillRect(Rect(cx, y + lh - 3.0f, w, 1.2f), color);
    cx += w;
}

void paintConnecting(App& app, Ui& ui, const Palette& t, Tab& tab, Rect area) {
    Gfx& g = *ui.g;
    g.fillRect(area, t.term_bg);
    float cx = area.cx(), cy = area.cy() - 50.0f;
    drawIcon(g, Icon::Terminal, Rect(cx - 15, cy, 30, 30), t.term_dim);
    std::string title = "Connecting to " + tab.profile.targetFull();
    float tw = g.textWidth("Connecting to ", ts::BODY_MEDIUM) + g.textWidth(tab.profile.targetFull(), ts::BODY_MEDIUM);
    float tx = cx - tw * 0.5f;
    float x = tx + g.drawTextAt(tx, cy + 40.0f, "Connecting to ", ts::BODY_MEDIUM, t.term_white);
    g.drawTextAt(x, cy + 40.0f, tab.profile.targetFull(), ts::BODY_MEDIUM, t.term_cyan);
    std::string sub = "Negotiating host keys and opening a remote shell…";
    float sw = g.textWidth(sub, ts::SMALL);
    g.drawText(Rect(cx - sw * 0.5f, cy + 64.0f, sw + 2.0f, ts::SMALL.lh), sub, ts::SMALL, t.term_dim, HAlign::Left,
               VAlign::Top);
    std::string cancel = "Cancel";
    float bw = widgets::btnWidth(ui, cancel, false, false);
    std::string bid = "tab-cancel:" + std::to_string(tab.id);
    widgets::btn(ui, bid, Rect(cx - bw * 0.5f, cy + 98.0f, bw, 32.0f), cancel, BtnKind::Subtle, t, false, true);
    (void)app;
}

}  // namespace

struct DisplayRun {
    const std::string* text;
    TextStyle style;
    Color fg;
    Color bg;
    bool underline;
    bool strike;
};

Color vtIndexedColor(int idx, const Palette& p) {
    switch (idx) {
        case 0:
            return p.term_bg_soft;
        case 1:
        case 9:
            return p.term_red;
        case 2:
        case 10:
            return p.term_green;
        case 3:
        case 11:
            return p.term_yellow;
        case 4:
        case 12:
            return p.term_blue;
        case 5:
        case 13:
            return p.term_magenta;
        case 6:
        case 14:
            return p.term_cyan;
        case 7:
            return p.term_fg;
        case 8:
            return p.term_dim;
        case 15:
            return p.term_white;
        default:
            break;
    }
    if (idx >= 16 && idx <= 231) {
        int n = idx - 16;
        int r = n / 36, g = (n / 6) % 6, b = n % 6;
        auto level = [](int v) {
            return (uint8_t)(v == 0 ? 0 : 55 + v * 40);
        };
        return Color(level(r), level(g), level(b));
    }
    if (idx >= 232) {
        uint8_t g = (uint8_t)std::min(255, 8 + (idx - 232) * 10);
        return Color(g, g, g);
    }
    return p.term_fg;
}
Color vtToColor(const VtColor& c, Color def, const Palette& p) {
    switch (c.kind) {
        case VtColorKind::Default:
            return def;
        case VtColorKind::Indexed:
            return vtIndexedColor(c.r, p);
        case VtColorKind::Rgb:
            return Color(c.r, c.g, c.b);
    }
    return def;
}

// Count display cells and actual glyph width for a UTF-8 span (wide chars = 2 cells).
int utf8Cols(const std::string& s) {
    int cols = 0;
    for (size_t i = 0; i < s.size();) {
        unsigned char c = (unsigned char)s[i];
        uint32_t cp = 0;
        int len = 1;
        if (c < 0x80) {
            cp = c;
            len = 1;
        } else if ((c & 0xE0) == 0xC0) {
            cp = c & 0x1F;
            len = 2;
        } else if ((c & 0xF0) == 0xE0) {
            cp = c & 0x0F;
            len = 3;
        } else if ((c & 0xF8) == 0xF0) {
            cp = c & 0x07;
            len = 4;
        }
        for (int k = 1; k < len && i + k < s.size(); ++k)
            cp = (cp << 6) | ((unsigned char)s[i + k] & 0x3F);
        i += len;
        bool wide = (cp >= 0x1100 && cp <= 0x115F) || (cp >= 0x2E80 && cp <= 0xA4CF) ||
                    (cp >= 0xAC00 && cp <= 0xD7A3) || (cp >= 0xF900 && cp <= 0xFAFF) ||
                    (cp >= 0xFF00 && cp <= 0xFF60) || (cp >= 0x1F300 && cp <= 0x1FAFF) ||
                    (cp >= 0x20000 && cp <= 0x3FFFD);
        cols += wide ? 2 : 1;
    }
    return cols;
}

void paintLiveStatus(App& app, Ui& ui, const Palette& t, Tab& tab, Rect area, bool focused) {
    Gfx& g = *ui.g;
    (void)focused;
    g.fillRect(area, t.term_bg);
    std::string hitId = "terminal:" + std::to_string(tab.id);
    ui.hit(hitId, area, true);
    float cx = area.cx(), cy = area.cy() - 70.0f;
    auto centered = [&](float y, const std::string& s, const TextStyle& st, Color color, float maxW) -> float {
        float w = std::min(g.textWidth(s, st), maxW);
        g.drawText(Rect(cx - maxW * 0.5f, y, maxW, st.lh + 2.0f), s, st, color, HAlign::Center, VAlign::Top,
                   (unsigned)TextFlags::Ellipsis);
        (void)w;
        return st.lh;
    };
    if (tab.status == ConnStatus::Connected) {
        drawIcon(g, Icon::Terminal, Rect(cx - 15.0f, cy, 30.0f, 30.0f), t.term_dim);
        std::string msg = "Connected — waiting for the first screen from the remote shell…";
        centered(cy + 48.0f, msg, ts::SMALL, t.term_dim, area.w - 48.0f);
        return;
    }
    if (tab.status == ConnStatus::Connecting || tab.status == ConnStatus::WaitingHostKey) {
        bool waiting = tab.status == ConnStatus::WaitingHostKey;
        drawIcon(g, waiting ? Icon::Shield : Icon::Terminal, Rect(cx - 15.0f, cy, 30.0f, 30.0f), t.term_dim);
        std::string title = waiting ? "Waiting for host-key confirmation" : "Connecting";
        float tw = g.textWidth(title, ts::BODY_MEDIUM);
        g.drawText(Rect(cx - tw * 0.5f - 4.0f, cy + 42.0f, tw + 8.0f, ts::BODY_MEDIUM.lh), title, ts::BODY_MEDIUM,
                   t.term_white, HAlign::Center, VAlign::Middle);
        std::string target = tab.profile.targetFull();
        float tgw = g.textWidth(target, ts::MONO_MEDIUM);
        g.drawText(Rect(cx - tgw * 0.5f - 6.0f, cy + 64.0f, tgw + 12.0f, ts::MONO_MEDIUM.lh), target, ts::MONO_MEDIUM,
                   t.term_cyan, HAlign::Center, VAlign::Middle);
        std::string detail = waiting ? "Review the fingerprint in the host key dialog before this session continues."
                                     : "Negotiating host keys and opening a remote shell…";
        float maxW = std::min(520.0f, area.w - 48.0f);
        auto tm = g.measureText(detail, ts::SMALL, maxW, (unsigned)TextFlags::Wrap);
        g.drawText(Rect(cx - maxW * 0.5f, cy + 86.0f, maxW, tm.height + 2.0f), detail, ts::SMALL, t.term_dim,
                   HAlign::Center, VAlign::Top, (unsigned)TextFlags::Wrap);
        std::string cancel = "Cancel";
        float bw = widgets::btnWidth(ui, cancel, false, false);
        widgets::btn(ui, "tab-cancel:" + std::to_string(tab.id),
                     Rect(cx - bw * 0.5f, cy + 86.0f + tm.height + 14.0f, bw, 32.0f), cancel, BtnKind::Subtle, t, false,
                     true);
        return;
    }
    bool failed = tab.status == ConnStatus::Failed;
    if (failed) {
        drawIcon(g, Icon::Warning, Rect(cx - 15.0f, cy, 30.0f, 30.0f), t.term_red);
    } else {
        drawIcon(g, Icon::Terminal, Rect(cx - 15.0f, cy, 30.0f, 30.0f), t.term_dim);
    }
    std::string title = failed ? "Connection failed" : "Session not connected";
    float tw = g.textWidth(title, ts::BODY_MEDIUM);
    g.drawText(Rect(cx - tw * 0.5f - 4.0f, cy + 42.0f, tw + 8.0f, ts::BODY_MEDIUM.lh), title, ts::BODY_MEDIUM,
               t.term_white, HAlign::Center, VAlign::Middle);
    std::string detail =
        failed ? (tab.error.empty() ? "Couldn't open the session." : tab.error)
               : (tab.error.empty() ? "Restored from your saved workspace. Connect to open a fresh shell." : tab.error);
    float maxW = std::min(560.0f, area.w - 48.0f);
    auto tm = g.measureText(detail, ts::SMALL, maxW, (unsigned)TextFlags::Wrap);
    g.drawText(Rect(cx - maxW * 0.5f, cy + 68.0f, maxW, tm.height + 2.0f), detail, ts::SMALL, t.term_dim,
               HAlign::Center, VAlign::Top, (unsigned)TextFlags::Wrap);
    bool mismatch = failed && tab.error.rfind("Host key mismatch", 0) == 0;
    std::vector<std::pair<std::string, std::pair<BtnKind, Icon>>> buttons;
    buttons.push_back(
        {failed ? "Reconnect" : "Connect", {mismatch ? BtnKind::Secondary : BtnKind::Primary, Icon::Refresh}});
    if (mismatch)
        buttons.push_back({"Open Known hosts", {BtnKind::Secondary, Icon::ShieldCheck}});
    else if (!failed)
        buttons.push_back({"Close pane", {BtnKind::Secondary, Icon::X}});
    std::vector<float> widths;
    float total = 0;
    for (auto& b : buttons) {
        float w = widgets::btnWidth(ui, b.first, false, true);
        widths.push_back(w);
        total += w;
    }
    total += 8.0f * (buttons.size() - 1);
    float bx = cx - total * 0.5f, by = cy + 68.0f + tm.height + 14.0f;
    for (size_t i = 0; i < buttons.size(); ++i) {
        std::string id = i == 0 ? "live-reconnect:" + std::to_string(tab.id)
                                : (mismatch ? "live-known-hosts" : "tab-close:" + std::to_string(tab.id));
        widgets::btn(ui, id, Rect(bx, by, widths[i], 32.0f), buttons[i].first, buttons[i].second.first, t, false, true,
                     buttons[i].second.second, 15.0f);
        bx += widths[i] + 8.0f;
    }
    std::string meta = tab.profile.label + "  ·  " + tab.profile.targetShort();
    float mw = g.textWidth(meta, ts::MONO_MICRO);
    g.drawText(Rect(cx - mw * 0.5f - 4.0f, by + 44.0f, mw + 8.0f, ts::MONO_MICRO.lh), meta, ts::MONO_MICRO,
               t.term_faint, HAlign::Center, VAlign::Middle);
}

void paintLiveGrid(App& app, Ui& ui, const Palette& t, Tab& tab, Rect area, bool focused) {
    Gfx& g = *ui.g;
    g.fillRect(area, t.term_bg);
    std::string hitId = "terminal:" + std::to_string(tab.id);
    ui.hit(hitId, area, true);
    if (!app.backend)
        return;
    auto* pane = app.backend->paneForTab(tab.id);
    if (!pane || !pane->vt || !pane->ssh)
        return;
    float px = std::max(app.settings.termPx, 6.0f);
    float cellW = px * 0.60f, lh = px * 1.52f;
    int cols = std::clamp((int)std::floor((area.w - 30.0f) / cellW), 20, 400);
    int rows = std::clamp((int)std::floor((area.h - 26.0f) / lh), 4, 200);
    if (cols != pane->cols || rows != pane->rows) {
        pane->cols = cols;
        pane->rows = rows;
        pane->vt->resize(cols, rows);
        pane->ssh->requestResize(cols, rows);
        tab.liveCols = cols;
        tab.liveRows = rows;
    }
    const VtSnapshot& snap = pane->vt->snapshotRef();
    Rect view(area.x + 15.0f, area.y + 13.0f, area.w - 30.0f, area.h - 26.0f);
    g.pushClip(view);
    TextStyle base = ts::term(px);
    Color defFg = t.term_fg, defBg = t.term_bg;
    for (int r = 0; r < (int)snap.lines.size() && r < rows; ++r) {
        float y = view.y + r * lh;
        float cx = view.x;
        for (auto& sp : snap.lines[r]) {
            const VtStyle& st = sp.style;
            Color fg = vtToColor(st.fg, defFg, t);
            Color bg = vtToColor(st.bg, defBg, t);
            if (st.inverse) {
                Color nf = (st.bg.kind == VtColorKind::Default) ? defBg : bg;
                Color nb = (st.fg.kind == VtColorKind::Default) ? defFg : fg;
                fg = nf;
                bg = nb;
            }
            if (st.dim)
                fg = fg.withA(0.62f);
            int colsSpan = sp.cols > 0 ? sp.cols : std::max(1, utf8Cols(sp.text));
            float spanW = colsSpan * cellW;
            if (bg != defBg)
                g.fillRect(Rect(cx, y, spanW, lh), bg);
            TextStyle ts2 = base;
            if (st.bold)
                ts2.face = FontFace::MonoBold;
            std::string concealed;
            const std::string* shown = &sp.text;
            if (st.concealed) {
                concealed.assign(sp.text.size(), ' ');
                shown = &concealed;
            }
            g.drawTextAt(cx, y, *shown, ts2, fg);
            if (st.underline)
                g.fillRect(Rect(cx, y + lh - 3.0f, spanW, 1.2f), fg);
            if (st.strike)
                g.fillRect(Rect(cx, y + lh * 0.55f, spanW, 1.0f), fg);
            cx += spanW;
        }
    }
    if (snap.cursorVisible && snap.displayOffset == 0 && snap.cursorRow >= 0 && snap.cursorRow < rows &&
        snap.cursorCol >= 0 && snap.cursorCol < cols) {
        float ccx = view.x + snap.cursorCol * cellW;
        float cy = view.y + snap.cursorRow * lh;
        Color cur = t.term_fg;
        if (!focused) {
            g.fillRect(Rect(ccx, cy + lh - 2.5f, cellW, 1.5f), cur);
        } else if (snap.cursorStyle == 1) {
            g.fillRect(Rect(ccx, cy + 1.0f, 2.0f, lh - 2.0f), cur);
        } else if (snap.cursorStyle == 2) {
            g.fillRect(Rect(ccx, cy + lh - 3.0f, cellW, 2.0f), cur);
        } else {
            // Block cursor: draw the block, then redraw the character under it in background colour.
            char glyph[8];
            int glen = 0;
            if (snap.cursorRow < (int)snap.lines.size()) {
                int col = 0;
                for (auto& sp : snap.lines[snap.cursorRow]) {
                    int sc = std::max(1, utf8Cols(sp.text));
                    if (snap.cursorCol >= col && snap.cursorCol < col + sc) {
                        // locate the UTF-8 codepoint at offset (cursorCol-col) columns (ASCII/wide)
                        size_t off = 0;
                        int c = col;
                        while (off < sp.text.size() && c < snap.cursorCol) {
                            unsigned char b = (unsigned char)sp.text[off];
                            size_t len = b < 0x80 ? 1 : (b & 0xE0) == 0xC0 ? 2 : (b & 0xF0) == 0xE0 ? 3 : 4;
                            bool wide = false;
                            if (len > 1) {
                                uint32_t cp = 0;
                                for (size_t k = 0; k < len && off + k < sp.text.size(); ++k)
                                    cp = (cp << 6) | ((unsigned char)sp.text[off + k] & (k == 0 ? 0x1F : 0x3F));
                                wide =
                                    cp >= 0x1100 && ((cp >= 0x2E80 && cp <= 0xA4CF) || (cp >= 0xAC00 && cp <= 0xD7A3) ||
                                                     (cp >= 0xF900 && cp <= 0xFAFF) || (cp >= 0xFF00 && cp <= 0xFF60) ||
                                                     (cp >= 0x1F300 && cp <= 0x1FAFF));
                            }
                            c += wide ? 2 : 1;
                            off += len;
                        }
                        if (off < sp.text.size()) {
                            unsigned char b = (unsigned char)sp.text[off];
                            size_t len = b < 0x80 ? 1 : (b & 0xE0) == 0xC0 ? 2 : (b & 0xF0) == 0xE0 ? 3 : 4;
                            if (len > sizeof(glyph))
                                len = 1;
                            memcpy(glyph, sp.text.data() + off, len);
                            glen = (int)len;
                        }
                        break;
                    }
                    col += sc;
                }
            }
            float cw = (glen > 0 && (unsigned char)glyph[0] >= 0x80) ? cellW * 2.0f : cellW;
            g.fillRect(Rect(ccx - 1.0f, cy + (lh - px * 1.36f) * 0.5f, cw + 2.0f, px * 1.36f), cur);
            if (glen > 0)
                g.drawTextAt(ccx, cy, std::string(glyph, glen), base, t.term_bg);
        }
    }
    g.popClip();
}

void paintTerminalSurface(App& app, Ui& ui, const Palette& t, Tab& tab, Rect area, bool focused, bool dark) {
    Gfx& g = *ui.g;
    (void)dark;
    if (tab.live) {
        if (tab.status == ConnStatus::Connected && app.backend && app.backend->paneForTab(tab.id) &&
            app.backend->paneForTab(tab.id)->vt) {
            paintLiveGrid(app, ui, t, tab, area, focused);
        } else {
            paintLiveStatus(app, ui, t, tab, area, focused);
        }
        return;
    }
    std::string hitId = "terminal:" + std::to_string(tab.id);
    if (tab.status != ConnStatus::Connected) {
        paintConnecting(app, ui, t, tab, area);
        ui.hit(hitId, area, true);
        return;
    }
    g.fillRect(area, t.term_bg);
    float px = std::max(app.settings.termPx, 6.0f);
    TextStyle base = ts::term(px);
    float lh = tab.live ? base.lh : termLineH(tab, app);
    float padL = 14.0f, padR = 16.0f, padT = 14.0f, padB = 12.0f;
    Rect view(area.x + padL, area.y + padT, area.w - padL - padR, area.h - padT - padB);
    if (view.w <= 0 || view.h <= 0) {
        ui.hit(hitId, area, true);
        return;
    }
    ui.hit(hitId, area, true);
    g.pushClip(view);
    int maxLines = std::max(1, (int)std::floor(view.h / lh));

    // Demo terminal: vector<Line> plus editable prompt line.
    int totalLines = (int)tab.lines.size() + 1;
    int startLine = std::max(0, totalLines - maxLines);
    float y = view.y;
    float x0 = view.x;
    for (int i = startLine; i < totalLines; ++i) {
        float cx = x0;
        if (i < (int)tab.lines.size()) {
            for (auto& r : tab.lines[i]) {
                drawStyledText(g, cx, y, r.text, base, toneColor(r.tone, t), r.bold, r.underline, lh);
            }
        } else {
            // Prompt line: prompt runs + input with cursor cell.
            drawStyledText(g, cx, y, tab.profile.username + "@" + tab.profile.label, base, t.term_green, true, false,
                           lh);
            drawStyledText(g, cx, y, ":", base, t.term_dim, false, false, lh);
            drawStyledText(g, cx, y, "~", base, t.term_cyan, false, false, lh);
            drawStyledText(g, cx, y, "$ ", base, t.term_fg, false, false, lh);
            size_t cur = std::min(tab.cursor, tab.input.size());
            drawStyledText(g, cx, y, tab.input.substr(0, cur), base, t.term_fg, false, false, lh);
            std::string glyph = nextCodepoint(tab.input, cur);
            float cw = cellWidth(g, app);
            size_t gEnd = cur + (glyph == " " && cur >= tab.input.size() ? 0 : glyph.size());
            size_t afterStart = (glyph == " " && cur >= tab.input.size()) ? cur : gEnd;
            if (focused) {
                float cwh = g.textWidth(glyph == " " ? "M" : glyph, base);
                Rect cell(cx - 1.5f, y + (lh - px * 1.36f) * 0.5f, std::max(cw, cwh) + 3.0f, px * 1.36f);
                g.fillRect(cell, t.term_fg);
                TextStyle bst = base;
                if (glyph != " ")
                    g.drawTextAt(cx, y, glyph, bst, t.term_bg);
                cx += std::max(cw, cwh);
            } else {
                float cwh = g.textWidth(glyph == " " ? "M" : glyph, base);
                g.fillRect(Rect(cx, y + lh - 2.5f, std::max(cw, cwh), 1.5f), t.term_fg);
                if (glyph != " ")
                    drawStyledText(g, cx, y, glyph, base, t.term_fg, false, false, lh);
                else
                    cx += cwh;
            }
            if (afterStart <= tab.input.size()) {
                drawStyledText(g, cx, y, tab.input.substr(afterStart), base, t.term_fg, false, false, lh);
            }
        }
        y += lh;
    }
    g.popClip();
}
