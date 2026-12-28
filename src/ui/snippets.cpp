// Snippets overlay (immediate-mode Qt implementation).
#include "app/app.h"
#include <algorithm>
#include <cctype>
#include <string>

namespace {

float wrapH(Gfx& g, const std::string& s, const TextStyle& st, float w) {
    if (s.empty())
        return 0.0f;
    return g.measureText(s, st, w, (unsigned)TextFlags::Wrap).height;
}

std::string trimStr(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace((unsigned char)s[a]))
        ++a;
    while (b > a && std::isspace((unsigned char)s[b - 1]))
        --b;
    return s.substr(a, b - a);
}

std::string lowerAscii(std::string s) {
    for (char& c : s)
        c = (char)std::tolower((unsigned char)c);
    return s;
}

// Clip a hit rect to a scrolling viewport so clipped rows are not clickable.
void hitClipped(Ui& ui, const std::string& id, Rect r, Rect vp) {
    float x0 = std::max(r.x, vp.x), y0 = std::max(r.y, vp.y);
    float x1 = std::min(r.r(), vp.r()), y1 = std::min(r.b(), vp.b());
    if (x1 > x0 && y1 > y0)
        ui.hit(id, Rect(x0, y0, x1 - x0, y1 - y0));
}

// Panel fill that keeps only the bottom-left (dialog) corner round.
void fillRoundLeft(Gfx& g, Rect r, float rad, Color c) {
    if (r.w <= 0 || r.h <= 0)
        return;
    g.fillRound(r, rad, c);
    g.fillRect(Rect(r.x, r.y, r.w, std::max(0.0f, r.h - rad)), c);
    g.fillRect(Rect(r.x, r.y + r.h - rad, std::max(0.0f, r.w - rad), rad), c);
}

// ============================ State helpers ============================

Tab* connectedFocusedTab(App& app) {
    Tab* tab = app.focusedTerminalTab();
    if (tab && tab->status == ConnStatus::Connected)
        return tab;
    return nullptr;
}

std::string sessionTarget(App& app) {
    if (Tab* tab = connectedFocusedTab(app))
        return tab->profile.username + "@" + tab->profile.label;
    return "";
}

void snippetClearForm(App& app) {
    SnippetState& sn = app.snippet;
    sn.editingId.reset();
    sn.name.clear();
    sn.command.clear();
    sn.description.clear();
    sn.error.clear();
    sn.actionError.clear();
    sn.confirmDelete = false;
    sn.runConfirm = false;
}

void snippetLoadInto(App& app, const Snippet& s) {
    SnippetState& sn = app.snippet;
    sn.editingId = s.id;
    sn.name = s.name;
    sn.command = s.command;
    sn.description = s.description;
    sn.error.clear();
    sn.actionError.clear();
    sn.confirmDelete = false;
    sn.runConfirm = false;
}

void snippetSave(App& app) {
    SnippetState& sn = app.snippet;
    std::string name = trimStr(sn.name);
    std::string command = trimStr(sn.command);  // also strips trailing CR/LF
    std::string description = trimStr(sn.description);

    if (name.empty()) {
        sn.error = "Give this snippet a name.";
        return;
    }
    if (command.empty()) {
        sn.error = "Add the command this snippet should run.";
        return;
    }
    for (const auto& s : app.data.snippets) {
        if (sn.editingId && s.id == *sn.editingId)
            continue;
        if (lowerAscii(s.name) == lowerAscii(name)) {
            sn.error = "A snippet with this name already exists.";
            return;
        }
    }

    int64_t stamp = nowMillis();
    std::string id;
    bool updated = false;
    if (sn.editingId) {
        int idx = app.snippetIndex(*sn.editingId);
        if (idx >= 0) {
            Snippet& s = app.data.snippets[(size_t)idx];
            s.name = name;
            s.command = command;
            s.description = description;
            s.updated_at = stamp;
            id = s.id;
            updated = true;
        }
    }
    if (!updated) {
        id = newUuid();
        app.data.snippets.push_back(Snippet{id, name, command, description, stamp, stamp});
    }

    sn.editingId = id;
    sn.name = name;
    sn.command = command;
    sn.description = description;
    sn.error.clear();
    sn.actionError.clear();
    sn.confirmDelete = false;
    sn.runConfirm = false;
    app.addToast(ToastKind::Success, "Snippet saved");
}

// Joins newlines with spaces, strips control characters and trims the ends so the command can be
// typed or run as a single terminal line.
std::string snippetTerminalCommand(const std::string& raw) {
    std::string joined;
    joined.reserve(raw.size());
    for (char c : raw)
        joined.push_back((c == '\n' || c == '\r') ? ' ' : c);
    return trimStr(sanitizePaste(joined, true));
}

void snippetExecuteRun(App& app) {
    SnippetState& sn = app.snippet;
    sn.runConfirm = false;
    Tab* tab = connectedFocusedTab(app);
    if (!tab) {
        app.addToast(ToastKind::Info, "Connect to a host before running snippets");
        return;
    }
    std::string cmd = snippetTerminalCommand(sn.command);
    if (cmd.empty()) {
        sn.error = "Add the command this snippet should run.";
        return;
    }
    if (app.live) {
        app.addToast(ToastKind::Info, "Running snippets in a live session isn't available yet");
        return;
    }
    int tabId = tab->id;
    bool close = tab->runCommand(cmd);
    app.view = MainView::Terminal;
    app.overlay = Overlay::None;
    if (close)
        app.closeTab(tabId);
}

// ============================ Paint ============================

void paintSnippetsImpl(App& app, Ui& ui, const Palette& t, float w, float h) {
    Gfx& g = *ui.g;
    Rect full(0, 0, w, h);
    widgets::scrim(g, full, t);
    ui.hit("overlay:scrim", full);

    float dw = std::min(900.0f, w - 40.0f);
    float dh = std::min(600.0f, h - 40.0f);
    if (dw < 320.0f || dh < 220.0f) {
        ui.hit("snippets:dialog", full);
        return;
    }
    Rect dlg((w - dw) * 0.5f, (h - dh) * 0.5f, dw, dh);

    widgets::dialogBox(g, dlg, t);
    ui.hit("snippets:dialog", dlg);
    float headerBottom = widgets::dialogHeader(
        ui, dlg, "Snippets", "Reusable commands you can paste into or run in the focused session.", t);
    float bodyY = headerBottom + 1.0f;
    SnippetState& sn = app.snippet;

    const float footerH = 1.0f + 12.0f + 28.0f + 12.0f;
    float footerY = dlg.b() - footerH;
    float bodyH = std::max(0.0f, footerY - bodyY);

    // ---------------- Left column: list ----------------
    const float leftW = 276.0f;
    Rect left(dlg.x, bodyY, leftW, bodyH);
    fillRoundLeft(g, left, metrics::R_XL, t.bg);
    g.fillRect(Rect(left.r() - 1.0f, bodyY, 1.0f, bodyH), t.hairline_soft);

    const float toolbarH = 48.0f;
    {
        float bx = left.x + 12.0f, by = bodyY + 10.0f;
        float nw = widgets::btnWidth(ui, "New snippet", true, true);
        widgets::btn(ui, "snippet:new", Rect(bx, by, nw, 28.0f), "New snippet", BtnKind::Primary, t, true, true,
                     Icon::Plus, 14.0f);
        std::string saved = std::to_string(app.data.snippets.size()) + " saved";
        g.drawText(Rect(left.x + 12.0f, by, leftW - 1.0f - 24.0f, 28.0f), saved, ts::SMALL, t.muted, HAlign::Right,
                   VAlign::Middle);
        g.fillRect(Rect(left.x, bodyY + toolbarH - 1.0f, leftW - 1.0f, 1.0f), t.hairline_soft);
    }

    Rect listVp(left.x, bodyY + toolbarH, leftW - 1.0f, std::max(0.0f, bodyH - toolbarH));
    if (app.data.snippets.empty()) {
        float tw = listVp.w - 28.0f;
        float y = listVp.y + 28.0f;
        g.drawText(Rect(listVp.x + 14.0f, y, tw, ts::BODY_MEDIUM.lh), "No snippets yet", ts::BODY_MEDIUM, t.text_soft,
                   HAlign::Center, VAlign::Middle);
        y += ts::BODY_MEDIUM.lh + 6.0f;
        std::string sub = "Save a command you reach for often, then paste or run it in any session.";
        float sh = wrapH(g, sub, ts::SMALL, tw);
        g.drawText(Rect(listVp.x + 14.0f, y, tw, sh + 1.0f), sub, ts::SMALL, t.muted, HAlign::Center, VAlign::Top,
                   (unsigned)TextFlags::Wrap);
    } else {
        const float pad = 8.0f, gap = 2.0f, rowH = 53.0f;
        size_t n = app.data.snippets.size();
        float contentH = pad * 2.0f + (float)n * rowH + (float)(n - 1) * gap;
        float off = ui.scrollBegin("snippet-list", listVp, contentH);
        float rowW = listVp.w - pad * 2.0f;
        float rowY = listVp.y + pad - off;
        for (size_t i = 0; i < n; ++i) {
            const Snippet& s = app.data.snippets[i];
            Rect row(listVp.x + pad, rowY, rowW, rowH);
            if (row.b() > listVp.y && row.y < listVp.b()) {
                bool selected = sn.editingId && *sn.editingId == s.id;
                std::string rowId = "snippet-row:" + s.id;
                bool hover = ui.isHot(rowId), press = ui.isActive(rowId);
                Color fill = Color::transparent();
                if (selected)
                    fill = press ? t.press : hover ? t.accent.withA(0.18f) : t.accent_soft;
                else
                    fill = press ? t.press : hover ? t.hover : Color::transparent();
                if (fill.a > 0)
                    g.fillRound(row, metrics::R_SM, fill);
                if (selected)
                    g.strokeRound(row, metrics::R_SM, t.accent_line, 1.0f);
                Rect tile(row.x + 9.0f, row.y + (rowH - 28.0f) * 0.5f, 28.0f, 28.0f);
                g.fillRound(tile, metrics::R_SM, selected ? t.panel : t.raised);
                g.strokeRound(tile, metrics::R_SM, t.hairline_soft, 1.0f);
                drawIcon(g, Icon::Snippets, Rect(tile.cx() - 7.0f, tile.cy() - 7.0f, 14.0f, 14.0f),
                         selected ? t.accent_text : t.muted);
                float tx = tile.r() + 8.0f, tw = row.r() - 9.0f - tx;
                g.drawText(Rect(tx, row.y + 8.0f, tw, ts::BODY_MEDIUM.lh), s.name, ts::BODY_MEDIUM, t.text,
                           HAlign::Left, VAlign::Middle, (unsigned)TextFlags::Ellipsis);
                g.drawText(Rect(tx, row.y + 8.0f + ts::BODY_MEDIUM.lh + 2.0f, tw, ts::MONO_MICRO.lh), s.command,
                           ts::MONO_MICRO, t.muted, HAlign::Left, VAlign::Middle, (unsigned)TextFlags::Ellipsis);
                hitClipped(ui, rowId, row, listVp);
            }
            rowY += rowH + gap;
        }
        ui.scrollEnd();
    }

    // ---------------- Right column: editor ----------------
    Rect rightVp(left.r(), bodyY, dlg.r() - left.r(), bodyH);
    float cx = rightVp.x + 20.0f;
    float cw = std::max(120.0f, rightVp.w - 40.0f);
    bool editing = sn.editingId.has_value();
    std::string errLower = lowerAscii(sn.error);
    bool nameErr = !sn.error.empty() && errLower.find("name") != std::string::npos;
    bool cmdErr = !sn.error.empty() && errLower.find("command") != std::string::npos;
    bool noteErr = !sn.error.empty() && !nameErr && !cmdErr;

    const float gap = 12.0f, labelGap = 5.0f, inputH = metrics::INPUT_H, areaH = 112.0f;
    const std::string cmdHelp =
        "Runs in the focused terminal exactly as written. Newlines are joined with spaces when pasted.";

    // ---- measure ----
    float captionH = ts::SMALL_MEDIUM.lh;
    float nameErrH = nameErr ? wrapH(g, sn.error, ts::SMALL, cw) : 0.0f;
    float nameFieldH = ts::LABEL.lh + labelGap + inputH + (nameErr ? labelGap + nameErrH : 0.0f);
    float cmdHelpH = wrapH(g, cmdErr ? sn.error : cmdHelp, ts::SMALL, cw);
    float cmdFieldH = ts::LABEL.lh + labelGap + areaH + labelGap + cmdHelpH;
    float descFieldH = ts::LABEL.lh + labelGap + inputH;

    float errNotesH = 0.0f;
    float actionNoteH = 0.0f, errNoteH = 0.0f;
    if (!sn.actionError.empty())
        actionNoteH = widgets::noteHeight(g, cw, "", sn.actionError, t);
    if (noteErr)
        errNoteH = widgets::noteHeight(g, cw, "", sn.error, t);
    if (actionNoteH > 0.0f)
        errNotesH += actionNoteH;
    if (errNoteH > 0.0f)
        errNotesH += (actionNoteH > 0.0f ? gap : 0.0f) + errNoteH;

    std::string target = sessionTarget(app);
    std::string stripText =
        "Paste and Run act in the focused terminal: " + (target.empty() ? std::string("no connected session") : target);
    float stripTextW = cw - 20.0f - 15.0f - 8.0f;
    float stripTextH = wrapH(g, stripText, ts::SMALL, stripTextW);
    float stripInnerH = std::max(15.0f, stripTextH);
    float stripH = 10.0f + stripInnerH + 10.0f;

    float confirmH = 0.0f, confirmInnerH = 0.0f;
    std::string confirmText =
        "Run this command in " + (target.empty() ? std::string("the focused terminal") : target) + "?";
    float runW = widgets::btnWidth(ui, "Run command", true, true);
    float runCanW = widgets::btnWidth(ui, "Cancel", true, false);
    float confirmTextW = cw - 22.0f - 16.0f - 9.0f - runCanW - 8.0f - 8.0f - runW;
    if (sn.runConfirm) {
        float tH = wrapH(g, confirmText, ts::SMALL_MEDIUM, confirmTextW);
        confirmInnerH = std::max({16.0f, tH, 28.0f});
        confirmH = 11.0f + confirmInnerH + 11.0f;
    }

    float contentH = 16.0f + captionH + gap + nameFieldH + gap + cmdFieldH + gap + descFieldH + gap + stripH;
    if (errNotesH > 0.0f)
        contentH += gap + errNotesH;
    if (sn.runConfirm)
        contentH += gap + confirmH;
    contentH += 16.0f;

    // ---- draw ----
    float off = ui.scrollBegin("snippet-editor-scroll", rightVp, contentH);
    float y = rightVp.y - off + 16.0f;

    g.drawText(Rect(cx, y, cw, captionH), editing ? "Edit snippet" : "New snippet", ts::SMALL_MEDIUM, t.muted,
               HAlign::Left, VAlign::Middle);
    y += captionH + gap;

    // Name
    g.drawText(Rect(cx, y, cw, ts::LABEL.lh), "Name", ts::LABEL, nameErr ? t.danger_text : t.text_soft, HAlign::Left,
               VAlign::Middle);
    y += ts::LABEL.lh + labelGap;
    widgets::textField(ui, "snippets:name", Rect(cx, y, cw, inputH), sn.name, "e.g. Tail nginx errors", t, false,
                       nameErr);
    y += inputH;
    if (nameErr) {
        y += labelGap;
        g.drawText(Rect(cx, y, cw, nameErrH + 1.0f), sn.error, ts::SMALL, t.danger_text, HAlign::Left, VAlign::Top,
                   (unsigned)TextFlags::Wrap);
        y += nameErrH;
    }
    y += gap;

    // Command
    g.drawText(Rect(cx, y, cw, ts::LABEL.lh), "Command", ts::LABEL, cmdErr ? t.danger_text : t.text_soft, HAlign::Left,
               VAlign::Middle);
    y += ts::LABEL.lh + labelGap;
    widgets::textArea(ui, "snippets:command", Rect(cx, y, cw, areaH), sn.command, "uptime", t, true, cmdErr);
    y += areaH + labelGap;
    g.drawText(Rect(cx, y, cw, cmdHelpH + 1.0f), cmdErr ? sn.error : cmdHelp, ts::SMALL,
               cmdErr ? t.danger_text : t.muted, HAlign::Left, VAlign::Top, (unsigned)TextFlags::Wrap);
    y += cmdHelpH + gap;

    // Description
    g.drawText(Rect(cx, y, cw, ts::LABEL.lh), "Description", ts::LABEL, t.text_soft, HAlign::Left, VAlign::Middle);
    y += ts::LABEL.lh + labelGap;
    widgets::textField(ui, "snippets:description", Rect(cx, y, cw, inputH), sn.description,
                       "What does it do, and when do you reach for it?", t);
    y += inputH + gap;

    // Error notes
    if (errNotesH > 0.0f) {
        if (actionNoteH > 0.0f) {
            widgets::note(ui, cx, y, cw, NoteTone::Danger, Icon::Warning, "", sn.actionError, t);
            y += actionNoteH;
            if (errNoteH > 0.0f)
                y += gap;
        }
        if (errNoteH > 0.0f)
            widgets::note(ui, cx, y, cw, NoteTone::Danger, Icon::Warning, "", sn.error, t);
        y += gap;
    }

    // Focused-terminal info strip
    {
        Rect strip(cx, y, cw, stripH);
        g.fillRound(strip, metrics::R_MD, t.raised);
        g.strokeRound(strip, metrics::R_MD, t.hairline_soft, 1.0f);
        drawIcon(g, Icon::Terminal, Rect(cx + 10.0f, y + 10.0f + (stripInnerH - 15.0f) * 0.5f, 15.0f, 15.0f), t.muted);
        g.drawText(Rect(cx + 10.0f + 15.0f + 8.0f, y + 10.0f, stripTextW, stripInnerH), stripText, ts::SMALL, t.muted,
                   HAlign::Left, VAlign::Middle, (unsigned)TextFlags::Wrap);
        y += stripH;
    }

    // Run confirmation
    if (sn.runConfirm) {
        y += gap;
        Rect bar(cx, y, cw, confirmH);
        g.fillRound(bar, metrics::R_MD, t.accent_soft);
        g.strokeRound(bar, metrics::R_MD, t.accent_line, 1.0f);
        float by = y + 11.0f + (confirmInnerH - 28.0f) * 0.5f;
        float rx = cx + cw - 11.0f - runW;
        float cnx = rx - 8.0f - runCanW;
        float tx = cx + 11.0f + 16.0f + 9.0f;
        float tw = std::max(0.0f, cnx - 8.0f - tx);
        drawIcon(g, Icon::Bolt, Rect(cx + 11.0f, y + 11.0f + (confirmInnerH - 16.0f) * 0.5f, 16.0f, 16.0f),
                 t.accent_text);
        g.drawText(Rect(tx, y + 11.0f, tw, confirmInnerH), confirmText, ts::SMALL_MEDIUM, t.text, HAlign::Left,
                   VAlign::Middle, (unsigned)TextFlags::Wrap);
        widgets::btn(ui, "snippet:run-cancel", Rect(cnx, by, runCanW, 28.0f), "Cancel", BtnKind::Ghost, t, true);
        widgets::btn(ui, "snippet:run-confirm", Rect(rx, by, runW, 28.0f), "Run command", BtnKind::Primary, t, true,
                     true, Icon::Bolt, 14.0f);
    }
    ui.scrollEnd();

    // ---------------- Footer ----------------
    g.fillRect(Rect(dlg.x, footerY, dw, 1.0f), t.hairline_soft);
    float fy = footerY + 1.0f + 12.0f;
    float fx = dlg.x + 20.0f, fr = dlg.r() - 20.0f;
    if (sn.confirmDelete && editing) {
        float delW = widgets::btnWidth(ui, "Delete snippet", true, true);
        float canW = widgets::btnWidth(ui, "Cancel", true, false);
        float rx = fr - delW, cnx = rx - 8.0f - canW;
        g.drawText(Rect(fx, fy, std::max(0.0f, cnx - 8.0f - fx), 28.0f), "Delete this snippet? This can't be undone.",
                   ts::SMALL_MEDIUM, t.danger_text, HAlign::Left, VAlign::Middle, (unsigned)TextFlags::Ellipsis);
        widgets::btn(ui, "snippet:delete-cancel", Rect(cnx, fy, canW, 28.0f), "Cancel", BtnKind::Ghost, t, true);
        widgets::btn(ui, "snippet:delete-confirm", Rect(rx, fy, delW, 28.0f), "Delete snippet", BtnKind::Danger, t,
                     true, true, Icon::Trash, 14.0f);
    } else {
        if (editing) {
            float delW = widgets::btnWidth(ui, "Delete", true, true);
            widgets::btn(ui, "snippet:delete-ask", Rect(fx, fy, delW, 28.0f), "Delete", BtnKind::SoftDanger, t, true,
                         true, Icon::Trash, 14.0f);
        }
        float saveW = widgets::btnWidth(ui, "Save snippet", true, true);
        float runBtnW = widgets::btnWidth(ui, "Run", true, true);
        float pasteW = widgets::btnWidth(ui, "Paste", true, true);
        float rx = fr - saveW;
        widgets::btn(ui, "snippet:save", Rect(rx, fy, saveW, 28.0f), "Save snippet", BtnKind::Primary, t, true, true,
                     Icon::Check, 14.0f);
        rx -= 8.0f + runBtnW;
        widgets::btn(ui, "snippet:run", Rect(rx, fy, runBtnW, 28.0f), "Run", BtnKind::Subtle, t, true, true, Icon::Bolt,
                     14.0f);
        rx -= 8.0f + pasteW;
        widgets::btn(ui, "snippet:paste", Rect(rx, fy, pasteW, 28.0f), "Paste", BtnKind::Subtle, t, true, true,
                     Icon::Copy, 14.0f);
    }

    g.strokeRound(dlg, metrics::R_XL, t.overlay_border, 1.0f);
}

}  // namespace

// ============================ Entry points ============================

void paintSnippets(App& app, Ui& ui, const Palette& t, float w, float h) {
    paintSnippetsImpl(app, ui, t, w, h);
}

bool cmdSnippets(App& app, const std::string& id) {
    SnippetState& sn = app.snippet;
    if (id == "snippets:dialog")
        return true;

    if (id == "snippet:new") {
        snippetClearForm(app);
        return true;
    }
    if (id.rfind("snippet-row:", 0) == 0) {
        std::string sid = id.substr(std::string("snippet-row:").size());
        int idx = app.snippetIndex(sid);
        if (idx >= 0)
            snippetLoadInto(app, app.data.snippets[(size_t)idx]);
        return true;
    }
    if (id == "snippet:save" || id == "submit:snippets:name" || id == "submit:snippets:command" ||
        id == "submit:snippets:description") {
        snippetSave(app);
        return true;
    }
    if (id == "snippet:delete-ask") {
        if (sn.editingId)
            sn.confirmDelete = true;
        return true;
    }
    if (id == "snippet:delete-cancel") {
        sn.confirmDelete = false;
        return true;
    }
    if (id == "snippet:delete-confirm") {
        if (sn.editingId) {
            int idx = app.snippetIndex(*sn.editingId);
            if (idx >= 0)
                app.data.snippets.erase(app.data.snippets.begin() + idx);
            if (!app.data.snippets.empty())
                snippetLoadInto(app, app.data.snippets.front());
            else
                snippetClearForm(app);
            app.addToast(ToastKind::Success, "Snippet deleted");
        }
        return true;
    }
    if (id == "snippet:paste") {
        Tab* tab = connectedFocusedTab(app);
        if (!tab) {
            app.addToast(ToastKind::Info, "Connect to a host before running snippets");
            return true;
        }
        std::string cmd = snippetTerminalCommand(sn.command);
        if (cmd.empty()) {
            sn.error = "Add the command this snippet should run.";
            return true;
        }
        if (app.live) {
            app.addToast(ToastKind::Info, "Pasting snippets in a live session isn't available yet");
            return true;
        }
        tab->insertText(cmd);
        app.view = MainView::Terminal;
        app.overlay = Overlay::None;
        app.addToast(ToastKind::Info, "Snippet pasted \xE2\x80\x94 press Enter to run");
        return true;
    }
    if (id == "snippet:run") {
        Tab* tab = connectedFocusedTab(app);
        if (!tab) {
            app.addToast(ToastKind::Info, "Connect to a host before running snippets");
            return true;
        }
        if (snippetTerminalCommand(sn.command).empty()) {
            sn.error = "Add the command this snippet should run.";
            return true;
        }
        sn.actionError.clear();
        if (app.settings.confirmSnippetRun)
            sn.runConfirm = true;
        else
            snippetExecuteRun(app);
        return true;
    }
    if (id == "snippet:run-cancel") {
        sn.runConfirm = false;
        return true;
    }
    if (id == "snippet:run-confirm") {
        snippetExecuteRun(app);
        return true;
    }
    return false;
}
