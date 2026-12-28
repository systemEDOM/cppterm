#include "app/app.h"
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace {

// ---------------------------------------------------------------------------------------------
// Layout helpers
// ---------------------------------------------------------------------------------------------

float wrapH(Gfx& g, const std::string& s, const TextStyle& st, float w) {
    if (s.empty() || w <= 0.0f)
        return 0.0f;
    return g.measureText(s, st, w, (unsigned)TextFlags::Wrap).height;
}

std::string trimWs(const std::string& s) {
    const char* ws = " \t\r\n";
    size_t a = s.find_first_not_of(ws);
    if (a == std::string::npos)
        return "";
    size_t b = s.find_last_not_of(ws);
    return s.substr(a, b - a + 1);
}

float switchRowHeight(Gfx& g, const std::string& help, float w) {
    float contentW = w - 20.0f - 34.0f - 12.0f;
    float helpH = help.empty() ? 0.0f : wrapH(g, help, ts::SMALL, contentW);
    return 14.0f + ts::BODY_MEDIUM.lh + (help.empty() ? 0.0f : 2.0f + helpH);
}

float fieldBlockHeight(Gfx& g, const std::string& error, const std::string& hint, float w) {
    float h = ts::LABEL.lh + 5.0f + metrics::INPUT_H;
    if (!error.empty())
        h += 3.0f + wrapH(g, error, ts::SMALL, w);
    if (!hint.empty())
        h += 5.0f + wrapH(g, hint, ts::SMALL, w);
    return h;
}

// Labeled input (label + field + optional error + optional helper text). Returns height drawn.
float drawFormField(Ui& ui, const std::string& id, float x, float y, float w, const std::string& label,
                    std::string& value, const std::string& placeholder, const std::string& error,
                    const std::string& hint, const Palette& t, bool mono = false, bool secure = false) {
    Gfx& g = *ui.g;
    g.drawText(Rect(x, y, w, ts::LABEL.lh), label, ts::LABEL, error.empty() ? t.text_soft : t.danger_text, HAlign::Left,
               VAlign::Middle);
    float iy = y + ts::LABEL.lh + 5.0f;
    widgets::textField(ui, id, Rect(x, iy, w, metrics::INPUT_H), value, placeholder, t, mono, !error.empty(), secure,
                       false, true);
    float by = iy + metrics::INPUT_H;
    if (!error.empty()) {
        float eh = wrapH(g, error, ts::SMALL, w);
        g.drawText(Rect(x, by + 3.0f, w, eh + 1.0f), error, ts::SMALL, t.danger_text, HAlign::Left, VAlign::Top,
                   (unsigned)TextFlags::Wrap);
        by += 3.0f + eh;
    }
    if (!hint.empty()) {
        float hh = wrapH(g, hint, ts::SMALL, w);
        g.drawText(Rect(x, by + 5.0f, w, hh + 1.0f), hint, ts::SMALL, t.muted, HAlign::Left, VAlign::Top,
                   (unsigned)TextFlags::Wrap);
        by += 5.0f + hh;
    }
    return by - y;
}

// Clamp hit rectangles registered by scrolled content to the scroll viewport so hidden parts of
// partially scrolled controls cannot steal clicks from the header or footer.
void clipScrollHits(Ui& ui, size_t mark, Rect viewport) {
    if (mark >= ui.hits.size())
        return;
    std::vector<Hit> kept;
    kept.reserve(ui.hits.size() - mark);
    for (size_t i = mark; i < ui.hits.size(); ++i) {
        Hit h = ui.hits[i];
        float x0 = std::max(h.rect.x, viewport.x), y0 = std::max(h.rect.y, viewport.y);
        float x1 = std::min(h.rect.r(), viewport.r()), y1 = std::min(h.rect.b(), viewport.b());
        if (x1 - x0 > 0.5f && y1 - y0 > 0.5f) {
            h.rect = Rect(x0, y0, x1 - x0, y1 - y0);
            kept.push_back(h);
        }
    }
    ui.hits.resize(mark);
    ui.hits.insert(ui.hits.end(), kept.begin(), kept.end());
}

// ---------------------------------------------------------------------------------------------
// Scope chips
// ---------------------------------------------------------------------------------------------

struct ChipSpec {
    Icon icon;
    std::string label;
};

float ieChipW(Gfx& g, const ChipSpec& c) {
    return 9.0f + 14.0f + 6.0f + g.textWidth(c.label, ts::SMALL_MEDIUM) + 9.0f;
}

float ieChipsHeight(Gfx& g, const std::vector<ChipSpec>& chips, float width) {
    if (chips.empty())
        return 0.0f;
    float cx = 0.0f;
    int lines = 1;
    for (size_t i = 0; i < chips.size(); ++i) {
        float w = ieChipW(g, chips[i]);
        if (i == 0) {
            cx = w;
            continue;
        }
        if (cx + 6.0f + w > width) {
            ++lines;
            cx = w;
        } else
            cx += 6.0f + w;
    }
    return (float)lines * 30.0f + (float)(lines - 1) * 6.0f;
}

void ieDrawChips(Gfx& g, const Palette& t, float x, float y, float width, const std::vector<ChipSpec>& chips) {
    float cx = 0.0f, cy = 0.0f;
    for (size_t i = 0; i < chips.size(); ++i) {
        const ChipSpec& c = chips[i];
        float w = ieChipW(g, c);
        if (i > 0) {
            if (cx + 6.0f + w > width) {
                cy += 36.0f;
                cx = 0.0f;
            } else
                cx += 6.0f;
        }
        Rect r(x + cx, y + cy, w, 30.0f);
        g.fillRound(r, metrics::R_SM, t.panel);
        g.strokeRound(r, metrics::R_SM, t.hairline, 1.0f);
        drawIcon(g, c.icon, Rect(r.x + 9.0f, r.y + 8.0f, 14.0f, 14.0f), t.muted);
        g.drawText(Rect(r.x + 9.0f + 14.0f + 6.0f, r.y, w - 29.0f, 30.0f), c.label, ts::SMALL_MEDIUM, t.text_soft,
                   HAlign::Left, VAlign::Middle);
        cx += w;
    }
}

std::vector<ChipSpec> exportScopeChips(const DemoData& d) {
    return {
        {Icon::Server, std::to_string(d.hosts.size()) + " hosts"},
        {Icon::Key, std::to_string(d.keys.size()) + " SSH keys"},
        {Icon::ShieldCheck, std::to_string(d.known_hosts.size()) + " known hosts"},
        {Icon::Snippets, std::to_string(d.snippets.size()) + " snippets"},
        {Icon::Globe, std::to_string(d.groups.size()) + " groups"},
        {Icon::Forward, std::to_string(d.forwards.size()) + " forward rules"},
    };
}

std::vector<ChipSpec> exportDoneChips(const DemoData& d) {
    return {
        {Icon::Server, std::to_string(d.hosts.size()) + " hosts"},
        {Icon::Key, std::to_string(d.keys.size()) + " keys"},
        {Icon::ShieldCheck, std::to_string(d.known_hosts.size()) + " known hosts"},
        {Icon::Snippets, std::to_string(d.snippets.size()) + " snippets"},
        {Icon::Forward, std::to_string(d.forwards.size()) + " forwards"},
    };
}

// ---------------------------------------------------------------------------------------------
// Export form: scope, protection mode cards, password / ack, destination
// ---------------------------------------------------------------------------------------------

float modeCardHeight(Gfx& g, const std::string& body, float cardW) {
    return 12.0f + 20.0f + 6.0f + wrapH(g, body, ts::SMALL, cardW - 24.0f) + 12.0f;
}

void modeCard(Ui& ui, const std::string& id, Rect r, const std::string& title, const std::string& tag, BadgeTone tone,
              const std::string& body, bool selected, bool caution, const Palette& t) {
    Gfx& g = *ui.g;
    bool hover = ui.isHot(id), press = ui.isActive(id);
    Color base = selected ? (caution ? t.danger.withA(0.10f) : t.accent_soft) : t.raised;
    Color border = selected ? (caution ? t.danger.withA(0.5f) : t.accent_line) : t.hairline;
    g.fillRound(r, metrics::R_MD, base);
    if (press)
        g.fillRound(r, metrics::R_MD, caution ? t.danger.withA(0.15f) : t.accent.withA(0.18f));
    else if (hover)
        g.fillRound(r, metrics::R_MD, selected ? (caution ? t.danger.withA(0.15f) : t.accent.withA(0.18f)) : t.hover);
    g.strokeRound(r, metrics::R_MD, border, 1.0f);

    float ix = r.x + 12.0f, iy = r.y + 12.0f;
    if (caution && selected) {
        Palette tmp = t;
        tmp.accent = t.danger;
        widgets::radioDot(g, ix, iy + 2.0f, true, tmp, 16.0f);
    } else {
        widgets::radioDot(g, ix, iy + 2.0f, selected, t, 16.0f);
    }
    float bw = widgets::badgeWidth(g, tag);
    widgets::drawBadge(g, r.r() - 12.0f - bw, iy, tag, tone, t);
    float tx = ix + 16.0f + 8.0f;
    g.drawText(Rect(tx, iy, r.r() - 12.0f - bw - 8.0f - tx, 20.0f), title, ts::BODY_MEDIUM, t.text, HAlign::Left,
               VAlign::Middle, (unsigned)TextFlags::Ellipsis);
    g.drawText(Rect(ix, iy + 20.0f + 6.0f, r.w - 24.0f, r.b() - (iy + 26.0f) - 12.0f + 1.0f), body, ts::SMALL, t.muted,
               HAlign::Left, VAlign::Top, (unsigned)TextFlags::Wrap);
    ui.hit(id, r);
}

float exportForm(App& app, Ui& ui, const Palette& t, float x, float y, float cw, bool draw) {
    Gfx& g = *ui.g;
    auto& ie = app.ie;
    const auto& d = app.data;
    const float gap = 11.0f;
    float cy = y;
    bool first = true;
    auto next = [&](float h) -> float {
        if (!first)
            cy += gap;
        first = false;
        float top = cy;
        cy += h;
        return top;
    };

    // ---- What's included ----
    {
        auto chips = exportScopeChips(d);
        const std::string foot = "Settings, window layout, transfer history and session scrollback are never exported.";
        float inner = cw - 24.0f;
        float chipsH = ieChipsHeight(g, chips, inner);
        float footH = wrapH(g, foot, ts::SMALL, inner);
        float h = 12.0f + 20.0f + 8.0f + chipsH + 8.0f + footH + 12.0f;
        float top = next(h);
        if (draw) {
            Rect r(x, top, cw, h);
            g.fillRound(r, metrics::R_MD, t.raised);
            g.strokeRound(r, metrics::R_MD, t.hairline_soft, 1.0f);
            g.drawText(Rect(x + 12.0f, top + 12.0f, inner - 150.0f, 20.0f), "What's included", ts::BODY_SEMI, t.text,
                       HAlign::Left, VAlign::Middle);
            float bw = widgets::badgeWidth(g, "Settings excluded");
            widgets::drawBadge(g, r.r() - 12.0f - bw, top + 12.0f, "Settings excluded", BadgeTone::Neutral, t);
            float chY = top + 12.0f + 20.0f + 8.0f;
            ieDrawChips(g, t, x + 12.0f, chY, inner, chips);
            g.drawText(Rect(x + 12.0f, chY + chipsH + 8.0f, inner, footH + 1.0f), foot, ts::SMALL, t.muted,
                       HAlign::Left, VAlign::Top, (unsigned)TextFlags::Wrap);
        }
    }

    // ---- Protection ----
    {
        float top = next(20.0f);
        if (draw)
            widgets::formSection(g, x, top, "Protection", t);
    }
    {
        const float colGap = 10.0f;
        float cardW = (cw - colGap) * 0.5f;
        const std::string encBody =
            "Sealed with a password you choose. The same envelope as your vault: Argon2id + XChaCha20-Poly1305.";
        const std::string plainBody =
            "Anyone who opens the file can read your hosts, key metadata, snippets and tunnels.";
        float encH = modeCardHeight(g, encBody, cardW);
        float plainH = modeCardHeight(g, plainBody, cardW);
        float rowH = std::max(encH, plainH);
        float top = next(rowH);
        if (draw) {
            modeCard(ui, "ie:mode-encrypted", Rect(x, top, cardW, rowH), "Encrypted", "Recommended", BadgeTone::Accent,
                     encBody, !ie.exportPlain, false, t);
            modeCard(ui, "ie:mode-plain", Rect(x + cardW + colGap, top, cardW, rowH), "Plain text", "Not recommended",
                     BadgeTone::Danger, plainBody, ie.exportPlain, true, t);
        }
    }

    if (!ie.exportPlain) {
        // Password + confirm side by side.
        float pwW = (cw - 10.0f) * 0.5f;
        float rowH = std::max(fieldBlockHeight(g, ie.exportErrors.pw, "", pwW),
                              fieldBlockHeight(g, ie.exportErrors.confirm, "", pwW));
        float top = next(rowH);
        if (draw) {
            drawFormField(ui, "ie:export-pw", x, top, pwW, "Password", ie.exportPw, "At least 10 characters",
                          ie.exportErrors.pw, "", t, false, true);
            drawFormField(ui, "ie:export-pw2", x + pwW + 10.0f, top, pwW, "Confirm password", ie.exportPw2,
                          "Type it again", ie.exportErrors.confirm, "", t, false, true);
        }
        const std::string hint = "You'll need this password to import the file. It isn't stored anywhere.";
        float hintH = wrapH(g, hint, ts::SMALL, cw);
        float htop = next(hintH);
        if (draw)
            g.drawText(Rect(x, htop, cw, hintH + 1.0f), hint, ts::SMALL, t.muted, HAlign::Left, VAlign::Top,
                       (unsigned)TextFlags::Wrap);
    } else {
        // Plain text acknowledgement.
        const std::string ackLabel = "I understand secrets in this file will be readable";
        const std::string ackHelp = "Only use plain text for a temporary transfer you will delete right after.";
        float swH = switchRowHeight(g, ackHelp, cw);
        float top = next(swH);
        if (draw)
            widgets::switchRow(ui, "ie:export-ack", x, top, cw, ackLabel, ackHelp, ie.exportAck, true, t);
        if (!ie.exportErrors.ack.empty()) {
            float eh = wrapH(g, ie.exportErrors.ack, ts::SMALL, cw);
            float etop = next(eh);
            if (draw)
                g.drawText(Rect(x, etop, cw, eh + 1.0f), ie.exportErrors.ack, ts::SMALL, t.danger_text, HAlign::Left,
                           VAlign::Top, (unsigned)TextFlags::Wrap);
        }
    }

    // ---- Destination ----
    {
        float top = next(20.0f);
        if (draw)
            widgets::formSection(g, x, top, "Destination", t);
        const std::string destHint = "Saved to C:\\Users\\you\\Documents\\CppTerm. Demo build: kept in memory.";
        float fh = fieldBlockHeight(g, ie.exportErrors.name, destHint, cw);
        float ftop = next(fh);
        if (draw)
            drawFormField(ui, "ie:export-name", x, ftop, cw, "File name", ie.exportName,
                          "cppterm-export-2026-12-25.rustyterm", ie.exportErrors.name, destHint, t, false, false);
    }

    return cy - y;
}

// ---------------------------------------------------------------------------------------------
// Export ready view
// ---------------------------------------------------------------------------------------------

float exportDoneBody(App& app, Ui& ui, const Palette& t, float x, float y, float cw, bool draw) {
    Gfx& g = *ui.g;
    const auto& ie = app.ie;
    const auto& d = app.data;
    const float gap = 14.0f;
    float cy = y;
    bool first = true;
    auto next = [&](float h) -> float {
        if (!first)
            cy += gap;
        first = false;
        float top = cy;
        cy += h;
        return top;
    };

    std::string name = trimWs(ie.exportName);

    // Header row
    {
        float textH = ts::H1.lh + 2.0f + ts::SMALL.lh;
        float rowH = std::max(42.0f, textH);
        float top = next(rowH);
        if (draw) {
            float tileY = top + (rowH - 42.0f) * 0.5f;
            Rect tile(x, tileY, 42.0f, 42.0f);
            g.fillRound(tile, metrics::R_MD, t.success_soft);
            g.strokeRound(tile, metrics::R_MD, t.success.withA(0.4f), 1.0f);
            drawIcon(g, Icon::Check, Rect(tile.x + 10.5f, tile.y + 10.5f, 21.0f, 21.0f), t.success_text);
            float tx = x + 42.0f + 11.0f;
            float tw = cw - 53.0f;
            g.drawText(Rect(tx, top, tw, ts::H1.lh), "Export ready", ts::H1, t.text, HAlign::Left, VAlign::Middle);
            g.drawText(Rect(tx, top + ts::H1.lh + 2.0f, tw, ts::SMALL.lh), name + " · ready to save", ts::SMALL,
                       t.muted, HAlign::Left, VAlign::Middle, (unsigned)TextFlags::Ellipsis);
        }
    }

    // Destination card
    {
        float inner = cw - 24.0f;
        std::string path = "C:\\Users\\you\\Documents\\CppTerm\\" + name;
        float pathH = wrapH(g, path, ts::MONO, inner);
        const std::string hint = "Demo build: the file is assembled in memory and not written to disk.";
        float hintH = wrapH(g, hint, ts::SMALL, inner);
        float h = 12.0f + ts::LABEL.lh + 4.0f + pathH + 4.0f + hintH + 12.0f;
        float top = next(h);
        if (draw) {
            Rect r(x, top, cw, h);
            g.fillRound(r, metrics::R_MD, t.input_bg);
            g.strokeRound(r, metrics::R_MD, t.hairline, 1.0f);
            float ty = top + 12.0f;
            g.drawText(Rect(x + 12.0f, ty, inner, ts::LABEL.lh), "Destination", ts::LABEL, t.muted, HAlign::Left,
                       VAlign::Middle);
            ty += ts::LABEL.lh + 4.0f;
            g.drawText(Rect(x + 12.0f, ty, inner, pathH + 1.0f), path, ts::MONO, t.text_soft, HAlign::Left, VAlign::Top,
                       (unsigned)TextFlags::Wrap);
            ty += pathH + 4.0f;
            g.drawText(Rect(x + 12.0f, ty, inner, hintH + 1.0f), hint, ts::SMALL, t.muted, HAlign::Left, VAlign::Top,
                       (unsigned)TextFlags::Wrap);
        }
    }

    // Chips
    {
        auto chips = exportDoneChips(d);
        float h = ieChipsHeight(g, chips, cw);
        float top = next(h);
        if (draw)
            ieDrawChips(g, t, x, top, cw, chips);
    }

    // Protection note
    {
        bool plain = ie.exportPlain;
        std::string ntitle = plain ? "This file is plain text" : "Encrypted with your export password";
        std::string nbody = plain ? "Anyone who opens it can read your hosts, key metadata, snippets and tunnels. "
                                    "Delete it as soon as the transfer is done."
                                  : "Same v1 envelope as the vault: Argon2id key derivation, XChaCha20-Poly1305 "
                                    "authenticated encryption. Keep the password somewhere separate from the file.";
        float h = widgets::noteHeight(g, cw, ntitle, nbody, t);
        float top = next(h);
        if (draw)
            widgets::note(ui, x, top, cw, plain ? NoteTone::Warning : NoteTone::Success,
                          plain ? Icon::Warning : Icon::ShieldCheck, ntitle, nbody, t);
    }

    // Actions
    {
        float top = next(36.0f);
        if (draw) {
            float by = top + 2.0f;
            float doneW = widgets::btnWidth(ui, "Done", false, true);
            widgets::btn(ui, "overlay:close", Rect(x, by, doneW, 34.0f), "Done", BtnKind::Primary, t, false, true,
                         Icon::Check, 15.0f);
            float anotherW = widgets::btnWidth(ui, "Export another", false, true);
            widgets::btn(ui, "ie:export-another", Rect(x + doneW + 8.0f, by, anotherW, 34.0f), "Export another",
                         BtnKind::Secondary, t, false, true, Icon::Refresh, 15.0f);
        }
    }

    return cy - y;
}

// ---------------------------------------------------------------------------------------------
// Import: pick a file
// ---------------------------------------------------------------------------------------------

void fileOptionCard(Ui& ui, const std::string& id, Rect r, ImportFile file, bool selected, const Palette& t) {
    Gfx& g = *ui.g;
    bool hover = ui.isHot(id), press = ui.isActive(id);
    g.fillRound(r, metrics::R_MD, selected ? t.accent_soft : t.raised);
    if (press)
        g.fillRound(r, metrics::R_MD, t.press);
    else if (hover)
        g.fillRound(r, metrics::R_MD, selected ? t.accent.withA(0.18f) : t.hover);
    g.strokeRound(r, metrics::R_MD, selected ? t.accent_line : t.hairline, 1.0f);

    float rowY = r.y + 12.0f;
    float rowH = 20.0f;
    widgets::radioDot(g, r.x + 12.0f, rowY + (rowH - 16.0f) * 0.5f, selected, t, 16.0f);
    drawIcon(g, Icon::FileText, Rect(r.x + 12.0f + 16.0f + 8.0f, rowY + (rowH - 15.0f) * 0.5f, 15.0f, 15.0f),
             selected ? t.accent_text : t.muted);

    bool enc = file == ImportFile::Encrypted;
    const std::string badge = enc ? "Encrypted" : "Plain text";
    float bw = widgets::badgeWidth(g, badge);
    widgets::drawBadge(g, r.r() - 12.0f - bw, rowY, badge, enc ? BadgeTone::Success : BadgeTone::Danger, t);

    float fx = r.x + 12.0f + 16.0f + 8.0f + 15.0f + 8.0f;
    float fw = r.r() - 12.0f - bw - 8.0f - fx;
    g.drawText(Rect(fx, rowY, fw, rowH), importFileName(file), ts::MONO_MICRO, t.text, HAlign::Left, VAlign::Middle,
               (unsigned)TextFlags::Ellipsis);
    g.drawText(Rect(r.x + 12.0f, rowY + rowH + 5.0f, r.w - 24.0f, ts::SMALL.lh), importFileMeta(file), ts::SMALL,
               t.muted, HAlign::Left, VAlign::Middle, (unsigned)TextFlags::Ellipsis);
    ui.hit(id, r);
}

float importPickBody(App& app, Ui& ui, const Palette& t, float x, float y, float cw, bool draw) {
    Gfx& g = *ui.g;
    auto& ie = app.ie;
    const float gap = 14.0f;
    float cy = y;
    bool first = true;
    auto next = [&](float h) -> float {
        if (!first)
            cy += gap;
        first = false;
        float top = cy;
        cy += h;
        return top;
    };

    {
        float top = next(20.0f);
        if (draw)
            widgets::formSection(g, x, top, "Choose a file", t);
    }

    // File choices
    {
        float cardW = (cw - 10.0f) * 0.5f;
        float h = 12.0f + 20.0f + 5.0f + ts::SMALL.lh + 12.0f;
        float top = next(h);
        if (draw) {
            fileOptionCard(ui, "ie:file-encrypted", Rect(x, top, cardW, h), ImportFile::Encrypted,
                           ie.importFile == ImportFile::Encrypted, t);
            fileOptionCard(ui, "ie:file-plain", Rect(x + cardW + 10.0f, top, cardW, h), ImportFile::Plain,
                           ie.importFile == ImportFile::Plain, t);
        }
    }

    if (ie.importFile == ImportFile::Encrypted) {
        float fh = fieldBlockHeight(g, ie.importError, "", cw);
        float top = next(fh);
        if (draw)
            drawFormField(ui, "ie:import-pw", x, top, cw, "Export password", ie.importPw,
                          "Password used when exporting", ie.importError, "", t, false, true);

        const float hintH = 20.0f;
        float htop = next(hintH);
        if (draw) {
            const std::string a = "Demo build — use";
            const std::string c = "as the export password. Any other value fails to decrypt.";
            float aw = g.textWidth(a, ts::SMALL);
            float kw = widgets::kbdWidth(g, "demo");
            float hx = x;
            g.drawText(Rect(hx, htop, aw + 2.0f, hintH), a, ts::SMALL, t.muted, HAlign::Left, VAlign::Middle);
            hx += aw + 7.0f;
            widgets::drawKbd(g, hx, htop, "demo", t);
            hx += kw + 7.0f;
            g.drawText(Rect(hx, htop, std::max(0.0f, x + cw - hx), hintH), c, ts::SMALL, t.muted, HAlign::Left,
                       VAlign::Middle, (unsigned)TextFlags::Ellipsis);
        }
    } else {
        const std::string nt = "This file isn't encrypted";
        const std::string nb = "Anyone who can open it can read its contents. Preview still lets you pick what to "
                               "import — no password is needed.";
        float nh = widgets::noteHeight(g, cw, nt, nb, t);
        float top = next(nh);
        if (draw)
            widgets::note(ui, x, top, cw, NoteTone::Warning, Icon::Warning, nt, nb, t);
    }

    {
        const std::string nt = "Nothing changes until you confirm";
        const std::string nb = "Preview first: you'll see every new, replaced, skipped or conflicting item before "
                               "anything is written to your vault.";
        float nh = widgets::noteHeight(g, cw, nt, nb, t);
        float top = next(nh);
        if (draw)
            widgets::note(ui, x, top, cw, NoteTone::Info, Icon::ShieldCheck, nt, nb, t);
    }

    return cy - y;
}

// ---------------------------------------------------------------------------------------------
// Import: preview
// ---------------------------------------------------------------------------------------------

void countCell(Gfx& g, const Palette& t, float x, float y, float w, int n, bool zeroDash) {
    if (n == 0) {
        if (zeroDash)
            g.drawText(Rect(x, y, w, 42.0f), "—", ts::SMALL, t.faint, HAlign::Left, VAlign::Middle);
        else
            g.drawText(Rect(x, y, w, 42.0f), "0", ts::MONO_MICRO, t.faint, HAlign::Left, VAlign::Middle);
    } else {
        g.drawText(Rect(x, y, w, 42.0f), std::to_string(n), ts::MONO_MEDIUM, t.text, HAlign::Left, VAlign::Middle);
    }
}

void drawPreviewTable(Ui& ui, float x, float y, float cw, const Palette& t) {
    Gfx& g = *ui.g;
    const float colNew = 70.0f, colReplace = 70.0f, colSkip = 56.0f, colConflict = 128.0f;
    const float gap = 8.0f, px = 12.0f;
    float conflictX = x + cw - px - colConflict;
    float skipX = conflictX - gap - colSkip;
    float replaceX = skipX - gap - colReplace;
    float newX = replaceX - gap - colNew;
    float itemX = x + px + 23.0f + gap;
    float tableH = 32.0f + 5.0f * 42.0f;

    g.pushClip(Rect(x, y, cw, tableH));

    // Header
    g.fillRect(Rect(x, y, cw, 32.0f), t.raised);
    g.fillRect(Rect(x, y + 31.0f, cw, 1.0f), t.hairline_soft);
    auto head = [&](float hx, float hw, const std::string& label) {
        g.drawText(Rect(hx, y, hw, 32.0f), label, ts::LABEL, t.muted, HAlign::Left, VAlign::Middle);
    };
    head(itemX, newX - gap - itemX, "Item");
    head(newX, colNew, "New");
    head(replaceX, colReplace, "Replace");
    head(skipX, colSkip, "Skip");
    head(conflictX, colConflict, "Conflict");

    struct Row {
        Icon icon;
        const char* name;
        int nw, rp, sk, cf;
    };
    const Row rows[5] = {
        {Icon::Server, "Hosts", 3, 1, 0, 0},
        {Icon::Key, "SSH keys", 2, 0, 1, 0},
        {Icon::ShieldCheck, "Known hosts", 2, 0, 0, 1},
        {Icon::Snippets, "Snippets", 1, 1, 1, 0},
        {Icon::Forward, "Port forwards", 1, 0, 2, 0},
    };
    for (int i = 0; i < 5; ++i) {
        const Row& row = rows[i];
        float ry = y + 32.0f + (float)i * 42.0f;
        bool conflict = row.cf > 0;
        if (conflict)
            g.fillRect(Rect(x, ry, cw, 42.0f), t.danger.withA(0.10f));
        if (i < 4)
            g.fillRect(Rect(x, ry + 41.0f, cw, 1.0f), t.hairline_soft);
        drawIcon(g, row.icon, Rect(x + px, ry + (42.0f - 15.0f) * 0.5f, 15.0f, 15.0f),
                 conflict ? t.danger_text : t.muted);
        float nameX = x + px + 15.0f + gap;
        g.drawText(Rect(nameX, ry, newX - gap - nameX, 42.0f), row.name, ts::BODY_MEDIUM, t.text, HAlign::Left,
                   VAlign::Middle, (unsigned)TextFlags::Ellipsis);
        countCell(g, t, newX, ry, colNew, row.nw, false);
        countCell(g, t, replaceX, ry, colReplace, row.rp, true);
        countCell(g, t, skipX, ry, colSkip, row.sk, true);
        if (conflict) {
            std::string bl = std::to_string(row.cf) + " conflict";
            widgets::drawBadge(g, conflictX, ry + (42.0f - 20.0f) * 0.5f, bl, BadgeTone::Danger, t);
        } else {
            countCell(g, t, conflictX, ry, colConflict, 0, true);
        }
    }

    g.popClip();
    g.strokeRound(Rect(x, y, cw, tableH), metrics::R_MD, t.hairline, 1.0f);
}

float importPreviewBody(App& app, Ui& ui, const Palette& t, float x, float y, float cw, bool draw) {
    Gfx& g = *ui.g;
    auto& ie = app.ie;
    const float gap = 14.0f;
    float cy = y;
    bool first = true;
    auto next = [&](float h) -> float {
        if (!first)
            cy += gap;
        first = false;
        float top = cy;
        cy += h;
        return top;
    };

    // File summary
    {
        float h = 10.0f + ts::MONO_MICRO.lh + 1.0f + ts::SMALL.lh + 10.0f;
        float top = next(h);
        if (draw) {
            Rect r(x, top, cw, h);
            g.fillRound(r, metrics::R_MD, t.raised);
            g.strokeRound(r, metrics::R_MD, t.hairline_soft, 1.0f);
            drawIcon(g, Icon::FileText, Rect(r.x + 10.0f, r.cy() - 8.0f, 16.0f, 16.0f), t.accent_text);
            const std::string changeLabel = "Change file";
            float btnW = widgets::btnWidth(ui, changeLabel, true, false);
            float colX = r.x + 10.0f + 16.0f + 9.0f;
            float colW = std::max(0.0f, r.r() - 10.0f - btnW - 10.0f - colX);
            float ty = r.y + 10.0f;
            g.drawText(Rect(colX, ty, colW, ts::MONO_MICRO.lh), importFileName(ie.importFile), ts::MONO_MICRO, t.text,
                       HAlign::Left, VAlign::Middle, (unsigned)TextFlags::Ellipsis);
            g.drawText(Rect(colX, ty + ts::MONO_MICRO.lh + 1.0f, colW, ts::SMALL.lh), importFileMeta(ie.importFile),
                       ts::SMALL, t.muted, HAlign::Left, VAlign::Middle, (unsigned)TextFlags::Ellipsis);
            widgets::btn(ui, "ie:import-back", Rect(r.r() - 10.0f - btnW, r.y + (h - 28.0f) * 0.5f, btnW, 28.0f),
                         changeLabel, BtnKind::Subtle, t, true, true);
        }
    }

    {
        float top = next(20.0f);
        if (draw)
            widgets::formSection(g, x, top, "Preview", t);
    }

    // Host key conflict card
    {
        float innerW = cw - 26.0f;
        const std::string desc = "The file trusts a different host key for this server than your vault does. Importing "
                                 "it blindly would replace a trusted server identity.";
        float descH = wrapH(g, desc, ts::SMALL, innerW);
        float fpCardH = 9.0f + 17.0f + 4.0f + 17.0f + 9.0f;
        const std::string swLabel = "Keep my trusted key and skip the imported one";
        const std::string swHelp =
            "Recommended. The ci-runner-03 entry in the file is ignored; your trusted fingerprint stays in place.";
        float swH = switchRowHeight(g, swHelp, innerW);
        float h = 13.0f + 20.0f + 10.0f + descH + 10.0f + fpCardH + 10.0f + swH + 13.0f;
        float top = next(h);
        if (draw) {
            Rect r(x, top, cw, h);
            g.fillRound(r, metrics::R_MD, t.danger_soft);
            g.strokeRound(r, metrics::R_MD, t.danger.withA(0.45f), 1.0f);
            float ix = x + 13.0f, iw = cw - 26.0f;
            float ry = top + 13.0f;
            drawIcon(g, Icon::Warning, Rect(ix, ry + 2.0f, 16.0f, 16.0f), t.danger_text);
            float bw = widgets::badgeWidth(g, "Needs a decision");
            float tx = ix + 16.0f + 8.0f;
            g.drawText(Rect(tx, ry, std::max(0.0f, ix + iw - bw - 8.0f - tx), 20.0f),
                       "Host key conflict · ci-runner-03:22", ts::BODY_SEMI, t.danger_text, HAlign::Left,
                       VAlign::Middle, (unsigned)TextFlags::Ellipsis);
            widgets::drawBadge(g, ix + iw - bw, ry, "Needs a decision", BadgeTone::Danger, t);
            float ty = ry + 20.0f + 10.0f;
            g.drawText(Rect(ix, ty, iw, descH + 1.0f), desc, ts::SMALL, t.text_soft, HAlign::Left, VAlign::Top,
                       (unsigned)TextFlags::Wrap);
            ty += descH + 10.0f;
            Rect innerCard(ix, ty, iw, fpCardH);
            g.fillRound(innerCard, metrics::R_SM, t.panel);
            g.strokeRound(innerCard, metrics::R_SM, t.hairline_soft, 1.0f);
            float fy = innerCard.y + 9.0f;
            auto fpRow = [&](const std::string& label, const std::string& fp, Color col) {
                g.drawText(Rect(innerCard.x + 9.0f, fy, 88.0f, 17.0f), label, ts::SMALL, t.muted, HAlign::Left,
                           VAlign::Middle);
                float fx = innerCard.x + 9.0f + 88.0f + 8.0f;
                g.drawText(Rect(fx, fy, std::max(0.0f, innerCard.r() - 9.0f - fx), 17.0f), fp, ts::MONO_MICRO, col,
                           HAlign::Left, VAlign::Middle, (unsigned)TextFlags::Ellipsis);
                fy += 17.0f + 4.0f;
            };
            fpRow("This device", fps::CI_RUNNER, t.text_soft);
            fpRow("In the file", fps::CI_RUNNER_CHANGED, t.danger_text);
            ty += fpCardH + 10.0f;
            widgets::switchRow(ui, "ie:conflict-keep", ix, ty, iw, swLabel, swHelp, ie.importConflictKeep, true, t);
        }
    }

    // Counts table
    {
        float tableH = 32.0f + 5.0f * 42.0f;
        float top = next(tableH);
        if (draw)
            drawPreviewTable(ui, x, top, cw, t);
    }

    // Summary line
    {
        const std::string s = "16 items in the file · 4 identical items skipped · 11 will be applied";
        float h = wrapH(g, s, ts::SMALL, cw);
        float top = next(h);
        if (draw)
            g.drawText(Rect(x, top, cw, h + 1.0f), s, ts::SMALL, t.muted, HAlign::Left, VAlign::Top,
                       (unsigned)TextFlags::Wrap);
    }

    // Blocked hint
    if (!ie.importConflictKeep) {
        const std::string s = "Resolve the host key conflict above to enable importing.";
        float h = wrapH(g, s, ts::SMALL, cw);
        float top = next(h);
        if (draw)
            g.drawText(Rect(x, top, cw, h + 1.0f), s, ts::SMALL, t.danger_text, HAlign::Left, VAlign::Top,
                       (unsigned)TextFlags::Wrap);
    }

    // Local-only note
    {
        const std::string nt = "Local-only items are kept";
        const std::string nb = "Anything already in this vault that isn't in the file — other hosts, keys, snippets, "
                               "forward rules and every setting — stays exactly as it is.";
        float nh = widgets::noteHeight(g, cw, nt, nb, t);
        float top = next(nh);
        if (draw)
            widgets::note(ui, x, top, cw, NoteTone::Info, Icon::ShieldCheck, nt, nb, t);
    }

    return cy - y;
}

// ---------------------------------------------------------------------------------------------
// Import: done
// ---------------------------------------------------------------------------------------------

float importDoneBody(App& app, Ui& ui, const Palette& t, float x, float y, float cw, bool draw) {
    Gfx& g = *ui.g;
    const float gap = 14.0f;
    float cy = y;
    bool first = true;
    auto next = [&](float h) -> float {
        if (!first)
            cy += gap;
        first = false;
        float top = cy;
        cy += h;
        return top;
    };

    // Header row
    {
        float textH = ts::H1.lh + 2.0f + ts::SMALL.lh;
        float rowH = std::max(42.0f, textH);
        float top = next(rowH);
        if (draw) {
            float tileY = top + (rowH - 42.0f) * 0.5f;
            Rect tile(x, tileY, 42.0f, 42.0f);
            g.fillRound(tile, metrics::R_MD, t.success_soft);
            g.strokeRound(tile, metrics::R_MD, t.success.withA(0.4f), 1.0f);
            drawIcon(g, Icon::Check, Rect(tile.x + 10.5f, tile.y + 10.5f, 21.0f, 21.0f), t.success_text);
            float tx = x + 42.0f + 11.0f;
            float tw = cw - 53.0f;
            g.drawText(Rect(tx, top, tw, ts::H1.lh), "Import complete", ts::H1, t.text, HAlign::Left, VAlign::Middle);
            g.drawText(Rect(tx, top + ts::H1.lh + 2.0f, tw, ts::SMALL.lh),
                       "11 items applied from " + importFileName(app.ie.importFile), ts::SMALL, t.muted, HAlign::Left,
                       VAlign::Middle, (unsigned)TextFlags::Ellipsis);
        }
    }

    // Results card
    {
        struct Line {
            Icon icon;
            const char* label;
            const char* detail;
            bool accent;
        };
        const Line lines[5] = {
            {Icon::Server, "Hosts", "3 added · 1 replaced · kept every other host", false},
            {Icon::Key, "SSH keys", "2 added · 1 identical skipped", false},
            {Icon::ShieldCheck, "Known hosts", "2 added · ci-runner-03 kept this device's trusted key", true},
            {Icon::Snippets, "Snippets", "1 added · 1 replaced · 1 identical skipped", false},
            {Icon::Forward, "Port forwards", "1 added · 2 identical skipped", false},
        };
        float inner = cw - 24.0f;
        float detailW = std::max(0.0f, inner - 26.0f - 9.0f - 126.0f - 9.0f);
        float rowsH = 0.0f;
        float rowHs[5];
        float detailHs[5];
        for (int i = 0; i < 5; ++i) {
            detailHs[i] = wrapH(g, lines[i].detail, ts::SMALL, detailW);
            rowHs[i] = 7.0f + std::max(26.0f, detailHs[i]) + 7.0f;
            rowsH += rowHs[i];
        }
        float h = 12.0f + rowsH + 12.0f;
        float top = next(h);
        if (draw) {
            Rect r(x, top, cw, h);
            g.fillRound(r, metrics::R_MD, t.raised);
            g.strokeRound(r, metrics::R_MD, t.hairline_soft, 1.0f);
            float ry = top + 12.0f;
            for (int i = 0; i < 5; ++i) {
                bool accent = lines[i].accent;
                float contentH = std::max(26.0f, detailHs[i]);
                Rect tile(x + 12.0f, ry + 7.0f + (contentH - 26.0f) * 0.5f, 26.0f, 26.0f);
                g.fillRound(tile, metrics::R_SM, accent ? t.accent_soft : t.success_soft);
                drawIcon(g, lines[i].icon, Rect(tile.cx() - 6.5f, tile.cy() - 6.5f, 13.0f, 13.0f),
                         accent ? t.accent_text : t.success_text);
                float lx = x + 12.0f + 26.0f + 9.0f;
                g.drawText(Rect(lx, ry + 7.0f + (contentH - 26.0f) * 0.5f, 126.0f, 26.0f), lines[i].label,
                           ts::BODY_MEDIUM, t.text, HAlign::Left, VAlign::Middle, (unsigned)TextFlags::Ellipsis);
                float dx = lx + 126.0f + 9.0f;
                g.drawText(Rect(dx, ry + 7.0f, detailW, contentH), lines[i].detail, ts::SMALL, t.text_soft,
                           HAlign::Left, VAlign::Middle, (unsigned)TextFlags::Wrap);
                ry += rowHs[i];
            }
        }
    }

    // Note
    {
        const std::string nt = "Local-only items were kept";
        const std::string nb =
            "Settings, other hosts, keys, snippets and tunnels are unchanged. New hosts are already in your sidebar.";
        float nh = widgets::noteHeight(g, cw, nt, nb, t);
        float top = next(nh);
        if (draw)
            widgets::note(ui, x, top, cw, NoteTone::Info, Icon::Info, nt, nb, t);
    }

    // Done
    {
        float top = next(34.0f);
        if (draw) {
            float bw = widgets::btnWidth(ui, "Done", false, true);
            widgets::btn(ui, "overlay:close", Rect(x, top, bw, 34.0f), "Done", BtnKind::Primary, t, false, true,
                         Icon::Check, 15.0f);
        }
    }

    return cy - y;
}

// ---------------------------------------------------------------------------------------------
// Footers (outside the scroll area)
// ---------------------------------------------------------------------------------------------

void exportFooter(App& app, Ui& ui, const Palette& t, Rect dlg, float footerTop) {
    Gfx& g = *ui.g;
    const auto& ie = app.ie;
    const auto& d = app.data;
    g.fillRect(Rect(dlg.x, footerTop, dlg.w, 1.0f), t.hairline_soft);

    const float bh = 34.0f;
    float by = footerTop + 14.0f;
    bool plain = ie.exportPlain;
    std::string primaryLabel = plain ? "Export plain text" : "Export vault";
    Icon primaryIcon = plain ? Icon::Download : Icon::Lock;
    float primaryW = widgets::btnWidth(ui, primaryLabel, false, true);
    float cancelW = widgets::btnWidth(ui, "Cancel", false, false);
    float rx = dlg.r() - 24.0f;
    Rect rPrimary(rx - primaryW, by, primaryW, bh);
    Rect rCancel(rx - primaryW - 10.0f - cancelW, by, cancelW, bh);

    float sx = dlg.x + 24.0f;
    drawIcon(g, plain ? Icon::Warning : Icon::Lock, Rect(sx, by + (bh - 14.0f) * 0.5f, 14.0f, 14.0f),
             plain ? t.danger_text : t.muted);
    std::string summary = std::to_string(d.hosts.size()) + " hosts · " + std::to_string(d.keys.size()) + " keys · " +
                          std::to_string(d.snippets.size()) + " snippets · " + std::to_string(d.forwards.size()) +
                          " forwards · " + (plain ? "plain text" : "encrypted");
    float tx = sx + 14.0f + 6.0f;
    float tw = std::max(0.0f, rCancel.x - 10.0f - tx);
    g.drawText(Rect(tx, by, tw, bh), summary, ts::SMALL, t.muted, HAlign::Left, VAlign::Middle,
               (unsigned)TextFlags::Ellipsis);

    widgets::btn(ui, "overlay:close", rCancel, "Cancel", BtnKind::Ghost, t, false, true);
    widgets::btn(ui, "ie:export-submit", rPrimary, primaryLabel, BtnKind::Primary, t, false, true, primaryIcon, 15.0f);
}

void importPickFooter(Ui& ui, const Palette& t, Rect dlg, float footerTop) {
    Gfx& g = *ui.g;
    g.fillRect(Rect(dlg.x, footerTop, dlg.w, 1.0f), t.hairline_soft);

    const float bh = 34.0f;
    float by = footerTop + 14.0f;
    float previewW = widgets::btnWidth(ui, "Preview import", false, true);
    float cancelW = widgets::btnWidth(ui, "Cancel", false, false);
    float rx = dlg.r() - 24.0f;
    Rect rPreview(rx - previewW, by, previewW, bh);
    Rect rCancel(rx - previewW - 10.0f - cancelW, by, cancelW, bh);

    float sx = dlg.x + 24.0f;
    g.drawText(Rect(sx, by, std::max(0.0f, rCancel.x - 10.0f - sx), bh), "The file stays on this device.", ts::SMALL,
               t.muted, HAlign::Left, VAlign::Middle, (unsigned)TextFlags::Ellipsis);

    widgets::btn(ui, "overlay:close", rCancel, "Cancel", BtnKind::Ghost, t, false, true);
    widgets::btn(ui, "ie:import-preview", rPreview, "Preview import", BtnKind::Primary, t, false, true, Icon::Search,
                 15.0f);
}

void importPreviewFooter(App& app, Ui& ui, const Palette& t, Rect dlg, float footerTop) {
    Gfx& g = *ui.g;
    bool blocked = !app.ie.importConflictKeep;
    g.fillRect(Rect(dlg.x, footerTop, dlg.w, 1.0f), t.hairline_soft);

    const float bh = 34.0f;
    float by = footerTop + 14.0f;
    const std::string confirmLabel = "Import 11 items";
    float confirmW = widgets::btnWidth(ui, confirmLabel, false, true);
    float backW = widgets::btnWidth(ui, "Back", false, false);
    float rx = dlg.r() - 24.0f;
    Rect rConfirm(rx - confirmW, by, confirmW, bh);
    Rect rBack(rx - confirmW - 10.0f - backW, by, backW, bh);

    std::string summary =
        blocked ? "1 host key conflict blocks the import" : "11 items will be applied · 1 trusted key kept";
    float sx = dlg.x + 24.0f;
    g.drawText(Rect(sx, by, std::max(0.0f, rBack.x - 10.0f - sx), bh), summary, ts::SMALL,
               blocked ? t.danger_text : t.muted, HAlign::Left, VAlign::Middle, (unsigned)TextFlags::Ellipsis);

    widgets::btn(ui, "ie:import-back", rBack, "Back", BtnKind::Ghost, t, false, true);
    widgets::btn(ui, "ie:import-confirm", rConfirm, confirmLabel, BtnKind::Primary, t, false, !blocked, Icon::Check,
                 15.0f);
}

// ---------------------------------------------------------------------------------------------
// Commands / state transitions
// ---------------------------------------------------------------------------------------------

void ieExportSubmit(App& app) {
    auto& ie = app.ie;
    IeErrors e;
    std::string name = trimWs(ie.exportName);
    if (name.empty())
        e.name = "Name the export file.";
    else if (name.size() < 10 || name.compare(name.size() - 10, 10, ".rustyterm") != 0)
        e.name = "Export files end in .rustyterm.";
    if (ie.exportPlain) {
        if (!ie.exportAck)
            e.ack = "Confirm that you understand the file will be readable.";
    } else {
        size_t n = 0;
        for (unsigned char c : ie.exportPw)
            if ((c & 0xC0) != 0x80)
                ++n;
        if (n < 10)
            e.pw = "Use at least 10 characters for the export password.";
        if (ie.exportPw2 != ie.exportPw || ie.exportPw2.empty())
            e.confirm = "Passwords don't match.";
    }
    ie.exportErrors = e;
    if (e.any())
        return;
    ie.exportName = name;
    ie.exportDone = true;
    ie.exportPw.clear();
    ie.exportPw2.clear();
    app.addToast(ToastKind::Success, ie.exportPlain ? "Plain-text export ready" : "Encrypted export ready");
}

void ieImportPreview(App& app) {
    auto& ie = app.ie;
    if (ie.importFile == ImportFile::Encrypted) {
        if (ie.importPw.empty()) {
            ie.importError = "Enter the export password to decrypt this file.";
            return;
        }
        if (ie.importPw != DEMO_PASSWORD) {
            ie.importError = "That password didn't decrypt this file. Check it and try again.";
            return;
        }
    }
    ie.importError.clear();
    ie.importConflictKeep = false;
    ie.importStage = ImportStage::Preview;
    ie.importDone.reset();
}

// Applies the demo import to app.data. Returns false when the conflict is unresolved or the import
// already ran.
bool ieApplyDemoImport(App& app) {
    auto& ie = app.ie;
    if (!ie.importConflictKeep || ie.importDone.has_value())
        return false;
    DemoData& d = app.data;
    const int64_t stamp = nowMillis();

    auto groupId = [&](const char* name) -> std::optional<std::string> {
        for (const auto& g : d.groups)
            if (g.name == name)
                return g.id;
        return std::nullopt;
    };
    auto keyId = [&](const char* name) -> std::optional<std::string> {
        for (const auto& k : d.keys)
            if (k.name == name)
                return k.id;
        return std::nullopt;
    };
    auto hasHost = [&](const std::string& label) {
        for (const auto& h : d.hosts)
            if (h.label == label)
                return true;
        return false;
    };
    auto addHost = [&](const std::string& label, const std::string& hostname, const std::string& user,
                       const std::string& auth, const std::optional<std::string>& key,
                       const std::optional<std::string>& group, std::vector<std::string> tags,
                       const std::string& notes) {
        if (hasHost(label))
            return;
        Host h;
        h.id = newUuid();
        h.label = label;
        h.hostname = hostname;
        h.port = 22;
        h.username = user;
        h.auth_method = auth;
        h.key_id = key;
        h.group_id = group;
        h.tags = std::move(tags);
        h.favorite = false;
        h.notes = notes;
        h.created_at = stamp;
        h.updated_at = stamp;
        d.hosts.push_back(std::move(h));
    };

    // New hosts from the export.
    std::optional<std::string> prodKey = keyId("prod-deploy");
    addHost("edge-cache-01", "10.24.8.60", "deploy", "key", prodKey, groupId("Production"), {"cache", "edge"},
            "Edge cache imported from cppterm-export-2026-12-25.");
    addHost("queue-worker-02", "10.24.8.61", "deploy", "key", prodKey, groupId("Staging"), {"queue", "worker"},
            "Queue worker imported from cppterm-export-2026-12-25.");
    addHost("dev-sandbox", "10.24.50.7", "dev", "password", std::nullopt, groupId("Data"), {"sandbox"},
            "Development sandbox imported from cppterm-export-2026-12-25.");

    // Replaced host: identity stays, notes are updated from the file.
    for (auto& h : d.hosts) {
        if (h.label == "staging-api") {
            h.notes = "Staging runs the same compose stack as production, one release ahead. Updated from import.";
            h.updated_at = stamp;
            break;
        }
    }

    // New keys from the file (ops-ed25519 is identical and skipped).
    auto addKey = [&](const std::string& name, const std::string& comment) {
        for (const auto& k : d.keys)
            if (k.name == name)
                return;
        std::string fp = synthFingerprint("import-" + name);
        SshKey k;
        k.id = newUuid();
        k.name = name;
        k.key_type = "ssh-ed25519";
        k.fingerprint_sha256 = fp;
        k.public_key = synthPublicKey("ssh-ed25519", fp, comment);
        k.has_passphrase = false;
        k.created_at = stamp;
        k.updated_at = stamp;
        d.keys.push_back(k);
    };
    addKey("imported-cache", "cache@laptop");
    addKey("imported-worker", "worker@laptop");

    // Known hosts: trust the new servers; the ci-runner-03 entry is skipped (local key kept).
    auto addKnown = [&](const std::string& hostname, int port) {
        for (const auto& k : d.known_hosts)
            if (k.port == port && k.hostname == hostname)
                return;
        std::string fp = synthFingerprint(hostname + ":" + std::to_string(port));
        KnownHost k;
        k.id = newUuid();
        k.hostname = hostname;
        k.port = port;
        k.key_type = "ssh-ed25519";
        k.fingerprint_sha256 = fp;
        k.public_key = synthPublicKey("ssh-ed25519", fp, hostname + ":" + std::to_string(port));
        k.added_at = stamp;
        d.known_hosts.push_back(k);
    };
    addKnown("10.24.8.60", 22);
    addKnown("10.24.8.61", 22);

    // Snippet: one new.
    {
        bool exists = false;
        for (const auto& s : d.snippets)
            if (s.name == "Check TLS certificate expiry") {
                exists = true;
                break;
            }
        if (!exists) {
            Snippet sn;
            sn.id = newUuid();
            sn.name = "Check TLS certificate expiry";
            sn.command = "echo | openssl s_client -connect $HOST:443 2>/dev/null | openssl x509 -noout -dates";
            sn.description = "Read the notBefore and notAfter dates of a TLS certificate.";
            sn.created_at = stamp;
            sn.updated_at = stamp;
            d.snippets.push_back(sn);
        }
    }

    // Port forward: one new rule on the imported edge cache.
    {
        bool exists = false;
        for (const auto& f : d.forwards)
            if (f.name == "Preview site") {
                exists = true;
                break;
            }
        const Host* edge = nullptr;
        for (const auto& h : d.hosts)
            if (h.label == "edge-cache-01") {
                edge = &h;
                break;
            }
        if (!exists && edge) {
            PortForward f;
            f.id = newUuid();
            f.host_id = edge->id;
            f.name = "Preview site";
            f.kind = "local";
            f.bind_host = "127.0.0.1";
            f.bind_port = 4321;
            f.target_host = std::string("localhost");
            f.target_port = 4321;
            f.auto_start = false;
            f.created_at = stamp;
            f.updated_at = stamp;
            d.forwards.push_back(f);
        }
    }

    ImportReport r;
    r.hostsAdded = 3;
    r.hostsReplaced = 1;
    r.keysAdded = 2;
    r.knownAdded = 2;
    r.knownConflictSkipped = true;
    r.snippetsAdded = 1;
    r.snippetsReplaced = 1;
    r.forwardsAdded = 1;
    r.skipped = 4;
    ie.importDone = r;
    return true;
}

void ieImportConfirm(App& app) {
    if (ieApplyDemoImport(app)) {
        app.addToast(ToastKind::Success, "Import complete — 11 items applied, 1 trusted key kept");
    }
}

}  // namespace

// =============================================================================================
// Overlay paint
// =============================================================================================

void paintImportExport(App& app, Ui& ui, const Palette& t, float w, float h) {
    Gfx& g = *ui.g;
    auto& ie = app.ie;

    // Scrim first so clicks outside the dialog close it.
    widgets::scrim(g, Rect(0, 0, w, h), t);
    ui.hit("overlay:scrim", Rect(0, 0, w, h));

    float dw = std::min(900.0f, w - 32.0f);
    float dh = std::min(664.0f, h - 32.0f);
    Rect dlg((w - dw) * 0.5f, (h - dh) * 0.5f, dw, dh);
    widgets::dialogBox(g, dlg, t);
    // Swallow clicks inside the dialog surface so only the scrim outside it closes the overlay.
    ui.hit("ie:dialog", dlg);

    // Header band (px22 pt18 pb14, close 30x30, bottom hairline).
    float headerBottom = widgets::dialogHeader(
        ui, dlg, "Import & export",
        "Move your vault between devices with a portable .rustyterm file. Nothing is uploaded anywhere.", t,
        "overlay:close");

    // Tabs band (px24 py10, bottom hairline_soft).
    float tabsY = headerBottom;
    bool importTab = ie.tab == IeTab::Import;
    widgets::segmented(ui, "ie:tab", dlg.x + 24.0f, tabsY + 10.0f, 252.0f, {"Export vault", "Import file"},
                       importTab ? 1 : 0, t);
    const std::string tabNote = importTab ? "Preview every change before anything is written."
                                          : "A portable .rustyterm file of this vault's data.";
    float noteX = dlg.x + 24.0f + 252.0f + 10.0f;
    g.drawText(Rect(noteX, tabsY + 10.0f, std::max(0.0f, dlg.r() - 24.0f - noteX), 30.0f), tabNote, ts::SMALL, t.muted,
               HAlign::Left, VAlign::Middle, (unsigned)TextFlags::Ellipsis);
    g.fillRect(Rect(dlg.x, tabsY + 50.0f, dw, 1.0f), t.hairline_soft);
    float bodyTop = tabsY + 51.0f;

    bool hasFooter = importTab ? !ie.importDone.has_value() : !ie.exportDone;
    float footerH = 61.0f;
    float footerTop = dlg.b() - (hasFooter ? footerH : 0.0f);
    Rect viewport(dlg.x, bodyTop, dw, std::max(0.0f, footerTop - bodyTop));

    float contentX = dlg.x + 24.0f;
    float cw = dw - 48.0f;

    // Decide which body is shown, measure it, then draw it inside the scroll area.
    enum class Body { ExportForm, ExportDone, ImportPick, ImportPreview, ImportDone };
    Body body = Body::ExportForm;
    float padTop = 18.0f, padBottom = 18.0f;
    const char* scrollId = "ie:import-pick-scroll";
    if (!importTab) {
        if (!ie.exportDone) {
            body = Body::ExportForm;
            padTop = 14.0f;
            padBottom = 14.0f;
            scrollId = "ie:export-scroll";
        } else {
            body = Body::ExportDone;
            scrollId = "ie:export-done-scroll";
        }
    } else if (ie.importDone.has_value()) {
        body = Body::ImportDone;
        scrollId = "ie:import-done-scroll";
    } else if (ie.importStage == ImportStage::Preview) {
        body = Body::ImportPreview;
        scrollId = "ie:import-preview-scroll";
    } else {
        body = Body::ImportPick;
        scrollId = "ie:import-pick-scroll";
    }

    auto drawBody = [&](float by, bool draw) -> float {
        switch (body) {
            case Body::ExportForm:
                return exportForm(app, ui, t, contentX, by, cw, draw);
            case Body::ExportDone:
                return exportDoneBody(app, ui, t, contentX, by, cw, draw);
            case Body::ImportPick:
                return importPickBody(app, ui, t, contentX, by, cw, draw);
            case Body::ImportPreview:
                return importPreviewBody(app, ui, t, contentX, by, cw, draw);
            case Body::ImportDone:
                return importDoneBody(app, ui, t, contentX, by, cw, draw);
        }
        return 0.0f;
    };

    float innerH = drawBody(0.0f, false);
    size_t mark = ui.hits.size();
    float off = ui.scrollBegin(scrollId, viewport, padTop + innerH + padBottom);
    drawBody(viewport.y - off + padTop, true);
    ui.scrollEnd();
    clipScrollHits(ui, mark, viewport);

    if (hasFooter) {
        if (!importTab)
            exportFooter(app, ui, t, dlg, footerTop);
        else if (ie.importStage == ImportStage::Preview)
            importPreviewFooter(app, ui, t, dlg, footerTop);
        else
            importPickFooter(ui, t, dlg, footerTop);
    }
}

// =============================================================================================
// Commands
// =============================================================================================

bool cmdImportExport(App& app, const std::string& id) {
    if (app.overlay != Overlay::ImportExport)
        return false;
    auto& ie = app.ie;

    // ---- Tabs ----
    if (id == "ie:tab:0" || id == "ie:tab:1") {
        IeTab want = id == "ie:tab:1" ? IeTab::Import : IeTab::Export;
        if (ie.tab != want) {
            ie.tab = want;
            ie.exportErrors = IeErrors{};
            ie.importError.clear();
            if (want == IeTab::Import) {
                ie.importPw.clear();
                ie.importStage = ImportStage::Pick;
                ie.importDone.reset();
                ie.importConflictKeep = false;
            } else {
                ie.exportDone = false;
            }
        }
        return true;
    }

    // ---- Export ----
    if (id == "ie:mode-encrypted") {
        ie.exportPlain = false;
        ie.exportErrors = IeErrors{};
        return true;
    }
    if (id == "ie:mode-plain") {
        ie.exportPlain = true;
        ie.exportErrors = IeErrors{};
        ie.exportDone = false;
        return true;
    }
    if (id == "ie:export-ack") {
        ie.exportAck = !ie.exportAck;
        ie.exportErrors.ack.clear();
        return true;
    }
    if (id == "submit:ie:export-pw" || id == "submit:ie:export-pw2" || id == "submit:ie:export-name") {
        if (ie.tab == IeTab::Export && !ie.exportDone)
            ieExportSubmit(app);
        return true;
    }
    if (id == "ie:export-submit") {
        if (!ie.exportDone)
            ieExportSubmit(app);
        return true;
    }
    if (id == "ie:export-another") {
        ie.exportDone = false;
        ie.exportPw.clear();
        ie.exportPw2.clear();
        ie.exportErrors = IeErrors{};
        ie.exportPlain = false;
        ie.exportAck = false;
        return true;
    }

    // ---- Import ----
    if (id == "ie:file-encrypted" || id == "ie:file-plain") {
        ie.importFile = id == "ie:file-encrypted" ? ImportFile::Encrypted : ImportFile::Plain;
        ie.importError.clear();
        ie.importStage = ImportStage::Pick;
        ie.importDone.reset();
        ie.importConflictKeep = false;
        return true;
    }
    if (id == "ie:import-preview") {
        if (ie.tab == IeTab::Import && !ie.importDone.has_value())
            ieImportPreview(app);
        return true;
    }
    if (id == "ie:import-back") {
        ie.importStage = ImportStage::Pick;
        ie.importError.clear();
        return true;
    }
    if (id == "ie:conflict-keep") {
        if (!ie.importDone.has_value() && ie.importStage == ImportStage::Preview)
            ie.importConflictKeep = !ie.importConflictKeep;
        return true;
    }
    if (id == "ie:import-confirm") {
        if (ie.tab == IeTab::Import)
            ieImportConfirm(app);
        return true;
    }
    if (id == "submit:ie:import-pw") {
        if (ie.tab == IeTab::Import && !ie.importDone.has_value()) {
            if (ie.importStage == ImportStage::Pick)
                ieImportPreview(app);
            else
                ieImportConfirm(app);
        }
        return true;
    }

    return false;
}
