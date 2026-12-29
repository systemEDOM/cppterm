#include "app/app.h"
#include "ui/screen_helpers.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <utility>

// SFTP / Files lane: full-window dual-pane browser, docked Files panel, transfer queue and commands.
// All coordinates are logical pixels; paint functions fill the rects handed to them by shell.cpp.

using namespace cppterm::ui;
namespace fs = std::filesystem;

namespace {

// UTF-8 punctuation for labels and toasts (escapes keep the source encoding-independent).
constexpr const char* SEP = "  \xC2\xB7  ";     // "  ·  "
constexpr const char* MDASH = "\xE2\x80\x94";   // "—"
constexpr const char* ARROW = "\xE2\x86\x92";   // "→"
constexpr const char* LQUOTE = "\xE2\x80\x9C";  // "“"
constexpr const char* RQUOTE = "\xE2\x80\x9D";  // "”"

// ---------------------------------------------------------------------------------------------
// State helpers
// ---------------------------------------------------------------------------------------------

std::string remoteKeyOf(const SftpState& s) {
    return "/" + SftpState::joinPath(s.remotePath, "/");
}
std::string localKeyOf(const SftpState& s) {
    return "/" + SftpState::joinPath(s.localPath, "/");
}
std::string paneKey(const SftpState& s, Side side) {
    return side == Side::Local ? localKeyOf(s) : remoteKeyOf(s);
}

std::vector<FileEntry>& dirList(SftpState& s, Side side, const std::string& key) {
    return (side == Side::Local ? s.localDirs : s.remoteDirs)[key];
}
std::optional<std::string>& selRef(SftpState& s, Side side) {
    return side == Side::Local ? s.localSel : s.remoteSel;
}
std::vector<std::string>& pathRef(SftpState& s, Side side) {
    return side == Side::Local ? s.localPath : s.remotePath;
}
const std::vector<std::string>& pathRef(const SftpState& s, Side side) {
    return side == Side::Local ? s.localPath : s.remotePath;
}
const std::optional<std::string>& selRef(const SftpState& s, Side side) {
    return side == Side::Local ? s.localSel : s.remoteSel;
}

const FileEntry* selectedEntryOf(const SftpState& s, Side side) {
    const std::optional<std::string>& sel = selRef(s, side);
    if (!sel)
        return nullptr;
    const std::vector<FileEntry>* list = side == Side::Local ? s.localEntries() : s.remoteEntries();
    if (!list)
        return nullptr;
    for (const auto& e : *list)
        if (e.name == *sel)
            return &e;
    return nullptr;
}

bool activeHasSelection(const App& app) {
    return selectedEntryOf(app.sftp, app.sftp.activeSide) != nullptr;
}
bool hasBadNameChars(const std::string& n) {
    for (unsigned char c : n)
        if (c == '/' || c == '\\' || c < 0x20 || c == 0x7F)
            return true;
    return false;
}

bool ieq(const std::string& a, const std::string& b) {
    if (a.size() != b.size())
        return false;
    for (size_t i = 0; i < a.size(); ++i) {
        unsigned char ca = (unsigned char)a[i], cb = (unsigned char)b[i];
        if (ca >= 'A' && ca <= 'Z')
            ca = (unsigned char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z')
            cb = (unsigned char)(cb - 'A' + 'a');
        if (ca != cb)
            return false;
    }
    return true;
}
bool parseIndex(const std::string& id, const std::string& prefix, int& out) {
    if (id.rfind(prefix, 0) != 0)
        return false;
    std::string tail = id.substr(prefix.size());
    if (tail.empty() || tail.size() > 9)
        return false;
    int v = 0;
    for (char c : tail) {
        if (c < '0' || c > '9')
            return false;
        v = v * 10 + (c - '0');
    }
    out = v;
    return true;
}

// ---------------------------------------------------------------------------------------------
// Paint helpers
// ---------------------------------------------------------------------------------------------

struct ConnInfo {
    std::string target;  // "deploy@10.24.8.11" or "deploy@host:2222"
    std::string word;    // "Connected", "Connecting", ... (empty when there is no session)
    Color dot;
};

ConnInfo connectionInfo(App& app, const Palette& t) {
    ConnInfo c;
    c.dot = t.muted;
    Tab* tab = app.focusedTab();
    if (!tab) {
        c.target = "No active session";
        return c;
    }
    const SessionProfile& p = tab->profile;
    c.target = p.username + "@" + p.hostname;
    if (p.port != 22)
        c.target += ":" + std::to_string(p.port);
    if (app.live) {
        // Live SFTP has its own connection state, separate from the SSH session.
        if (app.sftp.connecting) {
            c.word = "Connecting";
            c.dot = t.accent;
        } else if (!app.sftp.connected) {
            c.word = app.sftp.error.empty() ? "Disconnected" : "Failed";
            c.dot = app.sftp.error.empty() ? t.muted : t.danger;
        } else {
            c.word = "Connected";
            c.dot = t.success;
        }
        return c;
    }
    switch (tab->status) {
        case ConnStatus::Connected:
            c.word = "Connected";
            c.dot = t.success;
            break;
        case ConnStatus::Connecting:
            c.word = "Connecting";
            c.dot = t.accent;
            break;
        case ConnStatus::WaitingHostKey:
            c.word = "Checking host key";
            c.dot = t.accent;
            break;
        case ConnStatus::Disconnected:
            c.word = "Disconnected";
            c.dot = t.muted;
            break;
        case ConnStatus::Failed:
            c.word = "Failed";
            c.dot = t.danger;
            break;
    }
    return c;
}

std::string connectionLine(const ConnInfo& c) {
    return c.word.empty() ? c.target : c.target + SEP + c.word;
}

std::pair<Icon, Color> fileIcon(FileKind kind, const Palette& t) {
    switch (kind) {
        case FileKind::Dir:
            return {Icon::Folder, t.accent_text};
        case FileKind::File:
            return {Icon::File, t.muted};
        case FileKind::Config:
            return {Icon::Sliders, t.focus};
        case FileKind::Script:
            return {Icon::FileScript, t.success_text};
        case FileKind::Markdown:
            return {Icon::FileText, t.muted};
        case FileKind::Archive:
            return {Icon::Archive, t.accent_text};
        case FileKind::Image:
            return {Icon::ImageFile, t.muted};
        case FileKind::Binary:
            return {Icon::File, t.text_soft};
    }
    return {Icon::File, t.muted};
}

void paintSftpHeader(App& app, Ui& ui, const Palette& t, Rect r) {
    Gfx& g = *ui.g;
    g.fillRect(r, t.bg);
    g.fillRect(Rect(r.x, r.b() - 1.0f, r.w, 1.0f), t.hairline_soft);

    // Right side: "Split" (dock Files beside the terminal) and "Maximize terminal" (leave Files).
    float rightEdge = r.r() - 16.0f;
    float termW = widgets::btnWidth(ui, "Maximize terminal", true, true);
    Rect termR(rightEdge - termW, r.cy() - 14.0f, termW, 28.0f);
    float splitW = widgets::btnWidth(ui, "Split", true, true);
    Rect splitR(termR.x - 8.0f - splitW, r.cy() - 14.0f, splitW, 28.0f);

    // The connection badge sits left of the buttons and drops out when the title column would get
    // too tight for the "SFTP" title and connection line.
    const float colX = r.x + 16.0f + 32.0f + 10.0f;
    std::string badgeLabel = "Remote " + remoteKeyOf(app.sftp);
    float badgeW = widgets::badgeWidth(g, badgeLabel);
    float badgeX = splitR.x - 8.0f - badgeW;
    const bool showBadge = badgeX - 12.0f - colX >= 180.0f;
    if (!showBadge)
        badgeX = splitR.x - 12.0f;

    // Left side: folder tile + title column.
    Rect tile(r.x + 16.0f, r.cy() - 16.0f, 32.0f, 32.0f);
    g.fillRound(tile, metrics::R_SM, t.raised);
    g.strokeRound(tile, metrics::R_SM, t.hairline, 1.0f);
    drawIcon(g, Icon::Folder, Rect(tile.cx() - 8.5f, tile.cy() - 8.5f, 17.0f, 17.0f), t.accent_text);

    float colW = std::max(0.0f, badgeX - 12.0f - colX);
    float colY = r.cy() - (ts::H2.lh + 1.0f + ts::SMALL.lh) * 0.5f;
    g.drawText(Rect(colX, colY, colW, ts::H2.lh), "SFTP", ts::H2, t.text, HAlign::Left, VAlign::Middle,
               (unsigned)TextFlags::Ellipsis);

    ConnInfo ci = connectionInfo(app, t);
    float rowY = colY + ts::H2.lh + 1.0f;
    if (colW > 18.0f) {
        widgets::dot(g, colX + 3.0f, rowY + ts::SMALL.lh * 0.5f, 3.0f, ci.dot);
        g.drawText(Rect(colX + 12.0f, rowY, colW - 12.0f, ts::SMALL.lh), connectionLine(ci), ts::SMALL, t.muted,
                   HAlign::Left, VAlign::Middle, (unsigned)TextFlags::Ellipsis);
    }

    if (showBadge)
        widgets::drawBadge(g, badgeX, r.cy() - 10.0f, badgeLabel, BadgeTone::Neutral, t);
    // On a narrow window the split layout falls back to full-window Files, so Split reads as active.
    BtnKind splitKind = app.filesDock ? BtnKind::Active : BtnKind::Subtle;
    widgets::btn(ui, "layout:split", splitR, "Split", splitKind, t, true, true, Icon::PanelRight, 14.0f);
    widgets::btn(ui, "layout:terminal", termR, "Maximize terminal", BtnKind::Subtle, t, true, true, Icon::Terminal,
                 14.0f);
}

void paintDockHeader(App& app, Ui& ui, const Palette& t, Rect r) {
    Gfx& g = *ui.g;
    g.fillRect(r, t.bg);
    g.fillRect(Rect(r.x, r.b() - 1.0f, r.w, 1.0f), t.hairline_soft);

    // Right side: maximize Files (full-window SFTP) then close the dock (terminal only).
    Rect closeR(r.r() - 10.0f - 26.0f, r.cy() - 13.0f, 26.0f, 26.0f);
    Rect maxR(closeR.x - 4.0f - 26.0f, r.cy() - 13.0f, 26.0f, 26.0f);
    Rect tile(r.x + 10.0f, r.cy() - 14.0f, 28.0f, 28.0f);
    g.fillRound(tile, metrics::R_SM, t.raised);
    g.strokeRound(tile, metrics::R_SM, t.hairline, 1.0f);
    drawIcon(g, Icon::Folder, Rect(tile.cx() - 7.5f, tile.cy() - 7.5f, 15.0f, 15.0f), t.accent_text);

    float colX = tile.r() + 8.0f;
    float colW = std::max(0.0f, maxR.x - 6.0f - colX);
    float colY = r.cy() - (ts::H2.lh + 1.0f + ts::SMALL.lh) * 0.5f;
    g.drawText(Rect(colX, colY, colW, ts::H2.lh), "Files", ts::H2, t.text, HAlign::Left, VAlign::Middle,
               (unsigned)TextFlags::Ellipsis);

    ConnInfo ci = connectionInfo(app, t);
    float rowY = colY + ts::H2.lh + 1.0f;
    if (colW > 18.0f) {
        widgets::dot(g, colX + 3.0f, rowY + ts::SMALL.lh * 0.5f, 3.0f, ci.dot);
        g.drawText(Rect(colX + 12.0f, rowY, colW - 12.0f, ts::SMALL.lh), connectionLine(ci), ts::SMALL, t.muted,
                   HAlign::Left, VAlign::Middle, (unsigned)TextFlags::Ellipsis);
    }

    widgets::iconBtn(ui, "layout:sftp", maxR, Icon::ArrowRight, IconBtnKind::Ghost, t, 14.0f);
    widgets::iconBtn(ui, "layout:terminal", closeR, Icon::X, IconBtnKind::Ghost, t, 14.0f);
}

// Toolbar: single row in the full view (returns 44), two compact rows in the dock (returns 71).
float paintToolbar(App& app, Ui& ui, const Palette& t, float x, float y, float w, bool dock) {
    Gfx& g = *ui.g;
    bool hasSel = activeHasSelection(app);
    const float gap = 6.0f;

    auto button = [&](float cx, float cy, const char* id, const char* label, Icon icon, bool enabled) -> float {
        float bw = widgets::btnWidth(ui, label, true, true);
        widgets::btn(ui, id, Rect(cx, cy, bw, 28.0f), label, BtnKind::Subtle, t, true, enabled, icon, 14.0f);
        return bw;
    };
    auto divider = [&](float cx, float rowY) -> float {
        // 1x18 hairline_soft divider with 2px horizontal margin, centred in the 28px row.
        g.fillRect(Rect(cx + 2.0f, rowY + 5.0f, 1.0f, 18.0f), t.hairline_soft);
        return 1.0f + 4.0f;
    };

    if (dock) {
        // Two compact rows normally. When the dock is dragged very narrow the file actions wrap
        // onto a third row so none of the buttons are clipped.
        const float padX = 10.0f;
        const float fileRowNeed = padX + widgets::btnWidth(ui, "New folder", true, true) + gap +
                                  widgets::btnWidth(ui, "Refresh", true, true) + gap + (1.0f + 4.0f) + gap +
                                  widgets::btnWidth(ui, "Rename", true, true) + gap +
                                  widgets::btnWidth(ui, "Delete", true, true) + padX;
        const bool wrap = fileRowNeed > w;
        const float totalH = 5.0f + 28.0f + 4.0f + 28.0f + (wrap ? 4.0f + 28.0f : 0.0f) + 5.0f + 1.0f;
        g.fillRect(Rect(x, y + totalH - 1.0f, w, 1.0f), t.hairline_soft);
        float ry = y + 5.0f;
        float cx = x + padX;
        cx += button(cx, ry, "sftp:upload", "Upload", Icon::Upload, true) + gap;
        cx += button(cx, ry, "sftp:download", "Download", Icon::Download, true) + gap;
        // remaining space in row 1 stays empty (grow)
        ry += 28.0f + 4.0f;
        cx = x + padX;
        cx += button(cx, ry, "sftp:new-folder", "New folder", Icon::Plus, true) + gap;
        cx += button(cx, ry, "sftp:refresh", "Refresh", Icon::Refresh, true) + gap;
        if (wrap) {
            ry += 28.0f + 4.0f;
            cx = x + padX;
        } else {
            cx += divider(cx, ry) + gap;
        }
        cx += button(cx, ry, "sftp:rename", "Rename", Icon::Pencil, hasSel) + gap;
        cx += button(cx, ry, "sftp:delete", "Delete", Icon::Trash, hasSel) + gap;
        return totalH;
    }

    const float totalH = 44.0f;
    g.fillRect(Rect(x, y + totalH - 1.0f, w, 1.0f), t.hairline_soft);
    float ry = y + 8.0f;
    float cx = x + 16.0f;
    cx += button(cx, ry, "sftp:upload", "Upload", Icon::Upload, true) + gap;
    cx += button(cx, ry, "sftp:download", "Download", Icon::Download, true) + gap;
    cx += divider(cx, ry) + gap;
    cx += button(cx, ry, "sftp:new-folder", "New folder", Icon::Plus, true) + gap;
    cx += button(cx, ry, "sftp:refresh", "Refresh", Icon::Refresh, true) + gap;
    cx += divider(cx, ry) + gap;
    cx += button(cx, ry, "sftp:rename", "Rename", Icon::Pencil, hasSel) + gap;
    cx += button(cx, ry, "sftp:delete", "Delete", Icon::Trash, hasSel) + gap;

    const std::string hint = "Click a pane header to aim Rename, Delete, New folder";
    float hintW = g.textWidth(hint, ts::SMALL);
    float hintX = x + w - 16.0f - hintW;
    if (hintX > cx + 8.0f) {
        g.drawText(Rect(hintX, ry, hintW + 2.0f, 28.0f), hint, ts::SMALL, t.muted, HAlign::Right, VAlign::Middle,
                   (unsigned)TextFlags::Ellipsis);
    }
    return totalH;
}

// Inline create-folder / rename bar. Returns the bar height (including the 1px bottom border).
float paintInlineBar(App& app, Ui& ui, const Palette& t, float x, float y, float w, bool dock) {
    Gfx& g = *ui.g;
    SftpState& s = app.sftp;
    bool isFolder = s.folderOpen;
    Side side = isFolder ? s.activeSide : s.renameSide;
    std::string where = side == Side::Local ? "local folder" : "remote folder";
    std::string title = isFolder ? ("New folder in " + where)
                                 : (std::string("Rename ") + LQUOTE + s.renameFrom + RQUOTE + " in " + where);
    std::string& value = isFolder ? s.folderEdit : s.renameEdit;
    const std::string& error = isFolder ? s.folderError : s.renameError;
    const char* inputId = isFolder ? "sftp:folder-input" : "sftp:rename-input";
    const char* placeholder = isFolder ? "Folder name" : "New name";
    const char* applyLabel = isFolder ? "Create folder" : "Rename";

    const float padX = dock ? 10.0f : 16.0f;
    const float py = dock ? 6.0f : 8.0f;
    const float gap = dock ? 6.0f : 8.0f;
    const float inputH = dock ? 30.0f : 34.0f;
    const float errGap = dock ? 3.0f : 4.0f;
    const float errH = error.empty() ? 0.0f : errGap + ts::SMALL.lh;

    const float totalH =
        dock ? (py + ts::SMALL_MEDIUM.lh + 4.0f + inputH + errH + py + 1.0f) : (py + inputH + errH + py + 1.0f);
    g.fillRect(Rect(x, y, w, totalH), t.raised);

    float applyW = widgets::btnWidth(ui, applyLabel, true, false);
    float cancelW = widgets::btnWidth(ui, "Cancel", true, false);
    float contentRight = x + w - padX;
    float applyX = contentRight - applyW;
    float cancelX = applyX - gap - cancelW;

    if (dock) {
        // Title above the input row so the field keeps usable width.
        float titleY = y + py;
        g.drawText(Rect(x + padX, titleY, std::max(0.0f, w - padX * 2.0f), ts::SMALL_MEDIUM.lh), title,
                   ts::SMALL_MEDIUM, t.text_soft, HAlign::Left, VAlign::Middle, (unsigned)TextFlags::Ellipsis);
        float rowY = titleY + ts::SMALL_MEDIUM.lh + 4.0f;
        float colX = x + padX;
        float colW = std::max(40.0f, cancelX - gap - colX);
        widgets::textField(ui, inputId, Rect(colX, rowY, colW, inputH), value, placeholder, t, false, !error.empty());
        if (!error.empty()) {
            g.drawText(Rect(colX, rowY + inputH + errGap, colW, ts::SMALL.lh), error, ts::SMALL, t.danger_text,
                       HAlign::Left, VAlign::Middle, (unsigned)TextFlags::Ellipsis);
        }
        widgets::btn(ui, "sftp:inline-apply", Rect(applyX, rowY, applyW, 28.0f), applyLabel, BtnKind::Primary, t, true,
                     true);
        widgets::btn(ui, "sftp:inline-cancel", Rect(cancelX, rowY, cancelW, 28.0f), "Cancel", BtnKind::Ghost, t, true,
                     true);
    } else {
        // Full view: title | input column | apply | cancel on one row.
        float titleW = std::min(g.textWidth(title, ts::SMALL_MEDIUM), 230.0f);
        float titleX = x + padX;
        float colX = titleX + titleW + gap;
        float colW = std::max(60.0f, cancelX - gap - colX);
        float inputY = y + py;
        g.drawText(Rect(titleX, inputY + 8.0f, titleW + 2.0f, ts::SMALL_MEDIUM.lh), title, ts::SMALL_MEDIUM,
                   t.text_soft, HAlign::Left, VAlign::Middle, (unsigned)TextFlags::Ellipsis);
        widgets::textField(ui, inputId, Rect(colX, inputY, colW, inputH), value, placeholder, t, false, !error.empty());
        if (!error.empty()) {
            g.drawText(Rect(colX, inputY + inputH + errGap, colW, ts::SMALL.lh), error, ts::SMALL, t.danger_text,
                       HAlign::Left, VAlign::Middle, (unsigned)TextFlags::Ellipsis);
        }
        widgets::btn(ui, "sftp:inline-apply", Rect(applyX, inputY + 1.0f, applyW, 28.0f), applyLabel, BtnKind::Primary,
                     t, true, true);
        widgets::btn(ui, "sftp:inline-cancel", Rect(cancelX, inputY + 1.0f, cancelW, 28.0f), "Cancel", BtnKind::Ghost,
                     t, true, true);
    }

    g.fillRect(Rect(x, y + totalH - 1.0f, w, 1.0f), t.hairline);
    return totalH;
}

void paintEmptyFolder(Gfx& g, const Palette& t, Rect view, bool isLocal, bool dock) {
    float top = view.y + (dock ? 14.0f : 46.0f);
    float cx = view.cx();
    Rect tile(cx - 23.0f, top, 46.0f, 46.0f);
    g.fillRound(tile, metrics::R_LG, t.raised);
    g.strokeRound(tile, metrics::R_LG, t.hairline, 1.0f);
    drawIcon(g, Icon::Folder, Rect(tile.cx() - 11.0f, tile.cy() - 11.0f, 22.0f, 22.0f), t.muted);

    float y = top + 46.0f + 6.0f;
    g.drawText(Rect(view.x + 24.0f, y, std::max(0.0f, view.w - 48.0f), ts::BODY_MEDIUM.lh), "This folder is empty",
               ts::BODY_MEDIUM, t.text_soft, HAlign::Center, VAlign::Middle);

    y += ts::BODY_MEDIUM.lh + 6.0f;
    std::string sub = isLocal ? "Nothing to show here yet. Use the breadcrumbs above to go back."
                              : "Upload a file or create a folder to put something here.";
    float maxW = std::min(260.0f, std::max(0.0f, view.w - 48.0f));
    if (maxW < 60.0f)
        return;
    float subH = g.measureText(sub, ts::SMALL, maxW, (unsigned)TextFlags::Wrap).height;
    if (y + subH > view.b() + 2.0f)
        return;  // not enough vertical room in compact panes
    g.drawText(Rect(cx - maxW * 0.5f, y, maxW, subH + 2.0f), sub, ts::SMALL, t.muted, HAlign::Center, VAlign::Top,
               (unsigned)TextFlags::Wrap);
}

// One file pane: header (40) + breadcrumbs (34) + column header (26) + scrolling file list.
void paintFilePane(App& app, Ui& ui, const Palette& t, Rect area, Side side, bool dock) {
    if (area.w <= 0.0f || area.h <= 8.0f)
        return;
    Gfx& g = *ui.g;
    SftpState& s = app.sftp;
    const bool isLocal = side == Side::Local;
    const char* sname = isLocal ? "local" : "remote";
    const bool active = s.activeSide == side;

    // Remember the pane geometry for in-flight row drags (drop hit-testing happens outside paint).
    app.sftpPaneArea[(int)side] = area;
    app.sftpPaneAreaValid[(int)side] = true;
    app.sftpRows[(int)side].clear();

    g.fillRect(area, active ? t.panel : t.bg);

    const std::vector<FileEntry>* entriesPtr = isLocal ? s.localEntries() : s.remoteEntries();
    std::vector<FileEntry> emptyVec;
    const std::vector<FileEntry>& entries = entriesPtr ? *entriesPtr : emptyVec;
    const std::vector<std::string>& path = pathRef(s, side);
    const std::optional<std::string>& sel = selRef(s, side);

    // ---- Pane header (40) ----
    Rect hr(area.x, area.y, area.w, 40.0f);
    std::string aimId = std::string("sftp:aim-") + sname;
    if (ui.isHot(aimId))
        g.fillRect(hr, t.hover);
    g.fillRect(Rect(hr.x, hr.b() - 1.0f, hr.w, 1.0f), t.hairline_soft);

    Icon paneIcon = isLocal ? Icon::Terminal : Icon::Server;
    Color paneIconCol = isLocal ? t.muted : (active ? t.accent_text : t.muted);
    drawIcon(g, paneIcon, Rect(hr.x + 14.0f, hr.cy() - 8.0f, 16.0f, 16.0f), paneIconCol);

    float tx = hr.x + 14.0f + 16.0f + 8.0f;
    std::string label = isLocal ? "Local" : "Remote";
    float labelW = g.textWidth(label, ts::BODY_SEMI);
    g.drawText(Rect(tx, hr.y, labelW + 2.0f, hr.h), label, ts::BODY_SEMI, t.text, HAlign::Left, VAlign::Middle);
    tx += labelW + 8.0f;
    if (active)
        tx += widgets::drawBadge(g, tx, hr.cy() - 10.0f, "Active", BadgeTone::Accent, t);

    std::string countLabel = std::to_string(entries.size()) + (entries.size() == 1 ? " item" : " items");
    float countW = g.textWidth(countLabel, ts::MONO_MICRO);
    g.drawText(Rect(hr.r() - 14.0f - countW - 2.0f, hr.y, countW + 2.0f, hr.h), countLabel, ts::MONO_MICRO, t.muted,
               HAlign::Right, VAlign::Middle);
    ui.hit(aimId, hr);

    // ---- Breadcrumbs (34) ----
    Rect cr(area.x, hr.b(), area.w, 34.0f);
    g.fillRect(Rect(cr.x, cr.b() - 1.0f, cr.w, 1.0f), t.hairline_soft);
    {
        float cx = cr.x + 10.0f;
        float limit = cr.r() - 8.0f;
        auto crumb = [&](const std::string& text, int depth, bool last) -> bool {
            float tw = g.textWidth(text, ts::SMALL_MEDIUM);
            float cw = tw + 12.0f;
            if (cx + cw > limit)
                return false;
            Rect c(cx, cr.cy() - 11.0f, cw, 22.0f);
            std::string id = std::string("sftp:crumb-") + sname + ":" + std::to_string(depth);
            if (ui.isHot(id))
                g.fillRound(c, metrics::R_XS, t.hover);
            g.drawText(c, text, ts::SMALL_MEDIUM, last ? t.text : t.muted, HAlign::Center, VAlign::Middle,
                       (unsigned)TextFlags::Ellipsis);
            ui.hit(id, c);
            cx += cw;
            return true;
        };
        bool ok = crumb(isLocal ? "C:" : "/", 0, path.empty());
        for (size_t i = 0; ok && i < path.size(); ++i) {
            if (cx + 13.0f > limit)
                break;
            drawIcon(g, Icon::ChevronRight, Rect(cx + 1.0f, cr.cy() - 5.5f, 11.0f, 11.0f), t.faint);
            cx += 13.0f;
            ok = crumb(path[i], (int)i + 1, i + 1 == path.size());
        }
    }

    // ---- Column header (26) ----
    Rect ch(area.x, cr.b(), area.w, 26.0f);
    g.fillRect(Rect(ch.x, ch.b() - 1.0f, ch.w, 1.0f), t.hairline_soft);
    {
        float right = ch.r() - 14.0f;
        Rect modR(right - 86.0f, ch.y, 86.0f, ch.h);
        Rect sizeR(modR.x - 8.0f - 76.0f, ch.y, 76.0f, ch.h);
        float nameX = ch.x + 32.0f;
        float nameW = std::max(0.0f, sizeR.x - 8.0f - nameX);
        g.drawText(Rect(nameX, ch.y, nameW, ch.h), "Name", ts::MICRO, t.faint, HAlign::Left, VAlign::Middle);
        g.drawText(sizeR, "Size", ts::MICRO, t.faint, HAlign::Right, VAlign::Middle, (unsigned)TextFlags::Ellipsis);
        g.drawText(modR, "Modified", ts::MICRO, t.faint, HAlign::Right, VAlign::Middle, (unsigned)TextFlags::Ellipsis);
    }

    // ---- File list ----
    Rect view(area.x, ch.b(), area.w, area.b() - ch.b());
    if (view.h <= 1.0f)
        return;

    if (entries.empty()) {
        g.pushClip(view);
        paintEmptyFolder(g, t, view, isLocal, dock);
        g.popClip();
        return;
    }

    const float pad = 6.0f, rowH = 34.0f, rowGap = 1.0f;
    float contentH = pad * 2.0f + entries.size() * rowH + (entries.size() > 1 ? (entries.size() - 1) * rowGap : 0.0f);
    float off = ui.scrollBegin(std::string("sftp-list-") + sname, view, contentH);

    float rx = area.x + pad;
    float rw = std::max(0.0f, area.w - pad * 2.0f);
    float ry = view.y + pad - off;
    for (size_t i = 0; i < entries.size(); ++i) {
        const FileEntry& e = entries[i];
        Rect r(rx, ry, rw, rowH);
        float visTop = std::max(r.y, view.y), visBot = std::min(r.b(), view.b());
        if (visBot > visTop) {
            std::string rowId = std::string("sftp:row-") + sname + ":" + std::to_string(i);
            bool selected = sel && *sel == e.name;
            bool hover = ui.isHot(rowId);

            Color fill = Color::transparent(), border = Color::transparent();
            if (selected) {
                fill = active ? t.accent_soft : t.raised;
                border = active ? t.accent_line : t.hairline;
                if (hover)
                    fill = t.accent.withA(0.18f);
            } else if (hover) {
                fill = t.hover;
            }
            if (fill.a > 0)
                g.fillRound(r, metrics::R_XS, fill);
            if (border.a > 0)
                g.strokeRound(r, metrics::R_XS, border, 1.0f);

            auto [fi, fc] = fileIcon(e.kind, t);
            drawIcon(g, fi, Rect(r.x + 8.0f, r.cy() - 8.0f, 16.0f, 16.0f), fc);

            float innerRight = r.r() - 8.0f;
            Rect modR(innerRight - 86.0f, r.y, 86.0f, r.h);
            Rect sizeR(modR.x - 8.0f - 76.0f, r.y, 76.0f, r.h);
            float nameX = r.x + 8.0f + 16.0f + 8.0f;
            float nameW = std::max(0.0f, sizeR.x - 8.0f - nameX);

            bool isDir = e.kind == FileKind::Dir;
            g.drawText(Rect(nameX, r.y, nameW, r.h), e.name, isDir ? ts::SMALL_MEDIUM : ts::SMALL,
                       isDir ? t.text : t.text_soft, HAlign::Left, VAlign::Middle, (unsigned)TextFlags::Ellipsis);
            std::string sizeText = isDir ? std::string(MDASH) : formatSize(e.size);
            g.drawText(sizeR, sizeText, ts::MONO_MICRO, t.muted, HAlign::Right, VAlign::Middle,
                       (unsigned)TextFlags::Ellipsis);
            g.drawText(modR, e.modified, ts::MONO_MICRO, t.faint, HAlign::Right, VAlign::Middle,
                       (unsigned)TextFlags::Ellipsis);

            // Clip the hit rect to the viewport so scrolled-out rows never cover other controls.
            ui.hit(rowId, Rect(r.x, visTop, r.w, visBot - visTop));
            app.sftpRows[(int)side].push_back(
                SftpDragRow{Rect(r.x, visTop, r.w, visBot - visTop), (int)i, e.kind == FileKind::Dir});
        }
        ry += rowH + rowGap;
    }
    ui.scrollEnd();
}

// Highlights the destination pane (and folder row) while a row or OS file drag hovers a valid
// drop target. External OS drops always target the Remote pane.
void paintSftpDropMarks(App& app, Ui& ui, const Palette& t) {
    int dst = -1;
    int targetFolder = -1;
    const SftpDrag& d = app.sftp.drag;
    if (d.active() && d.targetValid) {
        dst = (int)d.target;
        targetFolder = d.targetFolder;
    } else if (app.sftp.externalDrag.active && app.sftp.externalDrag.targetValid) {
        dst = (int)Side::Remote;
        targetFolder = app.sftp.externalDrag.targetFolder;
    }
    if (dst < 0 || !app.sftpPaneAreaValid[dst])
        return;
    Gfx& g = *ui.g;
    Rect area = app.sftpPaneArea[dst];
    Rect inner(area.x + 2.0f, area.y + 2.0f, std::max(0.0f, area.w - 4.0f), std::max(0.0f, area.h - 4.0f));
    g.fillRound(inner, metrics::R_MD, t.accent.withA(0.06f));
    g.strokeRound(inner, metrics::R_MD, t.accent.withA(0.9f), 1.5f);
    if (targetFolder >= 0) {
        // Dropping onto a folder row: outline the exact row that will receive the file.
        for (const auto& row : app.sftpRows[dst]) {
            if (row.index == targetFolder) {
                g.fillRound(row.rect, metrics::R_XS, t.accent.withA(0.20f));
                g.strokeRound(row.rect, metrics::R_XS, t.accent, 1.5f);
                break;
            }
        }
    }
}

void drawTransferRow(Ui& ui, const Palette& t, Rect r, Rect view, const Transfer& tr) {
    Gfx& g = *ui.g;
    std::string rowId = "sftp:transfer-row:" + std::to_string(tr.id);
    if (ui.isHot(rowId))
        g.fillRound(r, metrics::R_SM, t.hover);

    const bool knownTotal = tr.total > 0;
    float frac = knownTotal ? (float)std::clamp(tr.done / (double)tr.total, 0.0, 1.0)
                            : (tr.status == TransferStatus::Done ? 1.0f : 0.0f);

    std::string stateWord;
    Color stateCol = t.muted, barCol = t.accent, iconCol = t.accent_text;
    switch (tr.status) {
        case TransferStatus::Active:
            if (knownTotal) {
                char buf[32];
                std::snprintf(buf, sizeof buf, "%.0f%%", frac * 100.0f);
                stateWord = buf;
            } else {
                stateWord = "Active";
            }
            stateCol = t.accent_text;
            barCol = t.accent;
            iconCol = t.accent_text;
            break;
        case TransferStatus::Done:
            stateWord = "Done";
            stateCol = t.success_text;
            barCol = t.success;
            iconCol = t.success_text;
            break;
        case TransferStatus::Cancelled:
            stateWord = "Cancelled";
            stateCol = t.danger_text;
            barCol = t.danger;
            iconCol = t.danger_text;
            break;
        case TransferStatus::Failed:
            stateWord = "Failed";
            stateCol = t.danger_text;
            barCol = t.danger;
            iconCol = t.danger_text;
            break;
    }

    const bool isUpload = tr.dir == TransferDir::Upload;
    Icon dirIcon = isUpload ? Icon::Upload : Icon::Download;
    const char* dirWord = isUpload ? "Upload" : "Download";
    double speed = std::max(0.0, tr.speed);
    double done = std::max(0.0, tr.done);
    const std::string speedSuffix = tr.speed > 0.5 ? (SEP + formatSize((uint64_t)speed) + "/s") : std::string();
    std::string bytesText;
    switch (tr.status) {
        case TransferStatus::Active:
            if (knownTotal) {
                bytesText = formatSize((uint64_t)std::min(done, (double)tr.total)) + " / " + formatSize(tr.total) +
                            SEP + formatSize((uint64_t)speed) + "/s";
            } else {
                bytesText = formatSize((uint64_t)done) + " transferred";
            }
            break;
        case TransferStatus::Done:
            bytesText = formatSize(knownTotal ? tr.total : (uint64_t)done) + speedSuffix;
            break;
        case TransferStatus::Cancelled:
        case TransferStatus::Failed:
            if (knownTotal)
                bytesText = formatSize((uint64_t)std::min(done, (double)tr.total)) + " of " + formatSize(tr.total);
            else
                bytesText = formatSize((uint64_t)done) + " transferred";
            break;
    }

    // Geometry: icon | body column (name/state, progress bar, dest/bytes).
    drawIcon(g, dirIcon, Rect(r.x + 8.0f, r.cy() - 7.5f, 15.0f, 15.0f), iconCol);
    float bx = r.x + 8.0f + 15.0f + 10.0f;
    float br = r.r() - 8.0f;
    float bw = br - bx;
    if (bw <= 24.0f)
        return;

    const bool active = tr.status == TransferStatus::Active;
    float topY = r.y + 5.0f;
    float stateW = g.textWidth(stateWord, ts::SMALL_MEDIUM);
    float stateRight = br;
    Rect cancelR;
    if (active) {
        cancelR = Rect(br - 22.0f, topY + ts::SMALL_MEDIUM.lh * 0.5f - 11.0f, 22.0f, 22.0f);
        stateRight = cancelR.x - 2.0f;
    }
    float nameW = std::max(0.0f, stateRight - 8.0f - stateW - bx);
    if (nameW > 4.0f) {
        g.drawText(Rect(bx, topY, nameW, ts::SMALL_MEDIUM.lh), tr.name, ts::SMALL_MEDIUM, t.text, HAlign::Left,
                   VAlign::Middle, (unsigned)TextFlags::Ellipsis);
    }
    g.drawText(Rect(stateRight - stateW - 1.0f, topY, stateW + 2.0f, ts::SMALL_MEDIUM.lh), stateWord, ts::SMALL_MEDIUM,
               stateCol, HAlign::Right, VAlign::Middle);

    Rect barR(bx, topY + ts::SMALL_MEDIUM.lh + 3.0f, bw, 5.0f);
    widgets::progressBar(g, barR, frac, barCol, t);

    float botY = barR.b() + 3.0f;
    const float botH = 16.0f;
    float bytesW = g.textWidth(bytesText, ts::MONO_MICRO);
    float destW = std::max(0.0f, bw - 6.0f - bytesW);
    std::string destText = std::string(dirWord) + " " + ARROW + " " + tr.destLabel;
    if (!tr.error.empty())
        destText += SEP + tr.error;
    if (destW > 8.0f) {
        g.drawText(Rect(bx, botY, destW, botH), destText, ts::MICRO, t.muted, HAlign::Left, VAlign::Middle,
                   (unsigned)TextFlags::Ellipsis);
    }
    g.drawText(Rect(br - bytesW - 1.0f, botY, bytesW + 2.0f, botH), bytesText, ts::MONO_MICRO, t.muted, HAlign::Right,
               VAlign::Middle);

    if (active) {
        // 22x22 Ghost X cancel button (matches widgets::iconBtn Ghost styling; hit clipped to the viewport).
        std::string cancelId = "sftp:cancel:" + std::to_string(tr.id);
        bool chot = ui.isHot(cancelId), cpress = ui.isActive(cancelId);
        if (chot || cpress)
            g.fillRound(cancelR, metrics::R_XS, cpress ? t.press : t.hover);
        drawIcon(g, Icon::X, Rect(cancelR.cx() - 6.0f, cancelR.cy() - 6.0f, 12.0f, 12.0f), t.muted);
    }

    // Register hits only for the visible part of the row; cancel wins over the row (registered later).
    float visTop = std::max(r.y, view.y), visBot = std::min(r.b(), view.b());
    if (visBot <= visTop)
        return;
    ui.hit(rowId, Rect(r.x, visTop, r.w, visBot - visTop));
    if (active) {
        float cy1 = std::max(cancelR.y, view.y), cy2 = std::min(cancelR.b(), view.b());
        if (cy2 > cy1)
            ui.hit("sftp:cancel:" + std::to_string(tr.id), Rect(cancelR.x, cy1, cancelR.w, cy2 - cy1));
    }
}

// Transfer queue: top border + header (34) + scrolling transfer rows. `area` includes the 1px top border.
void paintTransferQueue(App& app, Ui& ui, const Palette& t, Rect area, bool dock) {
    if (area.h <= 2.0f)
        return;
    Gfx& g = *ui.g;
    SftpState& s = app.sftp;
    g.fillRect(area, t.panel);
    g.fillRect(Rect(area.x, area.y, area.w, 1.0f), t.hairline);

    Rect header(area.x, area.y + 1.0f, area.w, 34.0f);
    g.fillRect(Rect(area.x, header.b(), area.w, 1.0f), t.hairline_soft);
    Rect body(area.x, header.b() + 1.0f, area.w, std::max(0.0f, area.b() - (header.b() + 1.0f)));

    const float padX = dock ? 10.0f : 16.0f;
    int activeCount = 0, finishedCount = 0;
    for (const auto& tr : s.transfers) {
        if (tr.status == TransferStatus::Active)
            ++activeCount;
        else
            ++finishedCount;
    }

    float clearW = widgets::btnWidth(ui, "Clear finished", true, true);
    Rect clearR(header.r() - padX - clearW, header.cy() - 14.0f, clearW, 28.0f);
    widgets::btn(ui, "sftp:clear-done", clearR, "Clear finished", BtnKind::Ghost, t, true, finishedCount > 0, Icon::X,
                 14.0f);

    float cx = header.x + padX;
    drawIcon(g, Icon::Transfer, Rect(cx, header.cy() - 7.5f, 15.0f, 15.0f), t.accent_text);
    cx += 15.0f + 8.0f;
    float titleW = g.textWidth("Transfers", ts::LABEL);
    g.drawText(Rect(cx, header.y, titleW + 2.0f, header.h), "Transfers", ts::LABEL, t.text_soft, HAlign::Left,
               VAlign::Middle);
    cx += titleW + 8.0f;
    if (activeCount > 0) {
        std::string label = std::to_string(activeCount) + " active";
        float bw = widgets::badgeWidth(g, label);
        if (cx + bw <= clearR.x - 8.0f) {
            widgets::drawBadge(g, cx, header.cy() - 10.0f, label, BadgeTone::Accent, t);
            cx += bw + 8.0f;
        }
    }
    if (cx < clearR.x - 12.0f) {
        std::string queueLabel = std::to_string(s.transfers.size()) + " in queue";
        g.drawText(Rect(cx, header.y, clearR.x - 12.0f - cx, header.h), queueLabel, ts::SMALL, t.muted, HAlign::Left,
                   VAlign::Middle, (unsigned)TextFlags::Ellipsis);
    }

    if (body.h <= 0.0f)
        return;

    if (s.transfers.empty()) {
        g.drawText(Rect(body.x + 20.0f, body.y, std::max(0.0f, body.w - 40.0f), body.h),
                   "No transfers yet \xE2\x80\x94 upload or download a file to see progress here.", ts::SMALL, t.muted,
                   HAlign::Center, VAlign::Middle, (unsigned)TextFlags::Ellipsis);
        return;
    }

    const float rowH = 54.0f, rowGap = 2.0f, pad = 6.0f;
    const size_t n = s.transfers.size();
    float contentH = pad * 2.0f + n * rowH + (n > 1 ? (n - 1) * rowGap : 0.0f);
    float off = ui.scrollBegin("sftp-transfer-list", body, contentH);
    float ry = body.y + pad - off;
    for (size_t i = 0; i < n; ++i) {
        Rect r(body.x + pad, ry, std::max(0.0f, body.w - pad * 2.0f), rowH);
        if (r.b() > body.y && r.y < body.b())
            drawTransferRow(ui, t, r, body, s.transfers[i]);
        ry += rowH + rowGap;
    }
    ui.scrollEnd();
}

// ---------------------------------------------------------------------------------------------
// Commands
// ---------------------------------------------------------------------------------------------

// Queues a demo transfer. Toolbar buttons use the selected source entry (rowIndex < 0); drag &
// drop names the dragged row explicitly. folderRow >= 0 targets that folder row in the destination
// pane instead of its current directory.
void enqueueTransfer(App& app, TransferDir dir, int rowIndex = -1, int folderRow = -1) {
    SftpState& s = app.sftp;
    const bool upload = dir == TransferDir::Upload;
    const Side source = upload ? Side::Local : Side::Remote;
    const bool viaDrop = rowIndex >= 0;
    const char* noFileMsg = upload ? "Select a file to upload \xE2\x80\x94 folder transfer isn't supported yet."
                                   : "Select a file to download \xE2\x80\x94 folder transfer isn't supported yet.";
    const FileEntry* e = nullptr;
    if (viaDrop) {
        const std::vector<FileEntry>* list = upload ? s.localEntries() : s.remoteEntries();
        if (list && rowIndex < (int)list->size())
            e = &(*list)[(size_t)rowIndex];
        if (!e)
            return;  // source listing changed under the drag: drop is a silent no-op
        if (e->kind == FileKind::Dir) {
            app.addToast(ToastKind::Info, "Folder transfer isn't supported yet.");
            return;
        }
    } else {
        e = selectedEntryOf(s, source);
        if (!e || e->kind == FileKind::Dir) {
            app.addToast(ToastKind::Info, noFileMsg);
            return;
        }
    }
    std::string folderName;
    if (folderRow >= 0) {
        const std::vector<FileEntry>* destList = upload ? s.remoteEntries() : s.localEntries();
        if (destList && folderRow < (int)destList->size() && (*destList)[(size_t)folderRow].kind == FileKind::Dir)
            folderName = (*destList)[(size_t)folderRow].name;
    }
    FileEntry entry = *e;
    Side destSide = upload ? Side::Remote : Side::Local;
    std::string destPath = upload ? remoteKeyOf(s) : localKeyOf(s);
    std::string destLabel = upload ? destPath : (s.localPath.empty() ? std::string("C:") : s.localPath.back());
    if (!folderName.empty()) {
        destPath = (destPath == "/" ? "/" + folderName : destPath + "/" + folderName);
        destLabel = upload ? destPath : folderName;
    }

    int id = s.takeId();
    uint64_t total = std::max<uint64_t>(entry.size, 1);
    double duration = 1.6 + (double)(id % 4) * 0.45;
    double speed = (double)total / duration;

    FileEntry destEntry = entry;
    destEntry.modified = "25 Dec 2026";
    std::string name = entry.name;

    Transfer tr;
    tr.id = id;
    tr.name = name;
    tr.dir = dir;
    tr.destSide = destSide;
    tr.destPath = destPath;
    tr.destLabel = destLabel;
    tr.entry = destEntry;
    tr.total = total;
    tr.done = 0.0;
    tr.speed = speed;
    tr.status = TransferStatus::Active;
    tr.error.clear();
    s.transfers.push_back(tr);

    app.addToast(ToastKind::Info, std::string(upload ? "Uploading " : "Downloading ") + LQUOTE + name + RQUOTE + " " +
                                      ARROW + " " + destLabel);
}

void createFolder(App& app) {
    SftpState& s = app.sftp;
    if (!s.folderOpen)
        return;
    std::string name = trim(s.folderEdit);
    if (name.empty()) {
        s.folderError = "Enter a folder name.";
        return;
    }
    if (hasBadNameChars(name) || name == "." || name == "..") {
        s.folderError = "Folder names can't contain slashes.";
        return;
    }
    Side side = s.activeSide;
    auto& list = dirList(s, side, paneKey(s, side));
    for (const auto& e : list) {
        if (ieq(e.name, name)) {
            s.folderError = "A folder or file with this name already exists.";
            return;
        }
    }
    list.push_back(FileEntry{name, FileKind::Dir, 0, "today"});
    s.folderOpen = false;
    s.folderError.clear();
    app.addToast(ToastKind::Success, "Folder created");
}

void applyRename(App& app) {
    SftpState& s = app.sftp;
    if (!s.renameOpen)
        return;
    Side side = s.renameSide;
    std::string from = s.renameFrom;
    std::string name = trim(s.renameEdit);
    if (name.empty()) {
        s.renameError = "Enter a name.";
        return;
    }
    if (hasBadNameChars(name) || name == "." || name == "..") {
        s.renameError = "Names can't contain slashes.";
        return;
    }
    if (name == from) {
        s.renameOpen = false;
        s.renameError.clear();
        return;
    }
    auto& list = dirList(s, side, paneKey(s, side));
    for (const auto& e : list) {
        if (e.name != from && ieq(e.name, name)) {
            s.renameError = "An item with this name already exists.";
            return;
        }
    }
    for (auto& e : list) {
        if (e.name == from) {
            e.name = name;
            if (e.kind != FileKind::Dir)
                e.kind = kindForName(name);
            break;
        }
    }
    selRef(s, side) = name;
    s.activeSide = side;
    s.renameOpen = false;
    s.renameError.clear();
    app.addToast(ToastKind::Success, std::string("Renamed to ") + LQUOTE + name + RQUOTE);
}

void closeInline(SftpState& s) {
    s.folderOpen = false;
    s.renameOpen = false;
    s.folderError.clear();
    s.renameError.clear();
}

}  // namespace

// =============================================================================================
// Full-window SFTP view
// =============================================================================================

void paintSftp(App& app, Ui& ui, const Palette& t, float x, float y, float w, float h) {
    if (w <= 0.0f || h <= 0.0f)
        return;
    Gfx& g = *ui.g;
    SftpState& s = app.sftp;
    g.fillRect(Rect(x, y, w, h), t.bg);

    float top = y;
    paintSftpHeader(app, ui, t, Rect(x, top, w, 54.0f));
    top += 54.0f;
    top += paintToolbar(app, ui, t, x, top, w, false);
    if (s.folderOpen || s.renameOpen)
        top += paintInlineBar(app, ui, t, x, top, w, false);

    // Pane layout for this frame is captured by paintFilePane (used for drop hit-testing).
    float bottom = y + h;
    float queueH = std::min(168.0f, std::max(0.0f, bottom - top));
    float panesTop = top;
    float panesH = std::max(0.0f, (bottom - queueH) - panesTop);
    if (panesH > 0.0f) {
        float leftW = std::floor((w - 1.0f) * 0.5f);
        paintFilePane(app, ui, t, Rect(x, panesTop, leftW, panesH), Side::Local, false);
        if (w > leftW + 1.0f)
            g.fillRect(Rect(x + leftW, panesTop, 1.0f, panesH), t.hairline);
        paintFilePane(app, ui, t, Rect(x + leftW + 1.0f, panesTop, std::max(0.0f, w - leftW - 1.0f), panesH),
                      Side::Remote, false);
    }
    paintTransferQueue(app, ui, t, Rect(x, bottom - queueH, w, queueH), false);
    paintSftpDropMarks(app, ui, t);
}

// =============================================================================================
// Docked Files panel (beside the terminal)
// =============================================================================================

void paintFilesDock(App& app, Ui& ui, const Palette& t, Rect rect) {
    if (rect.w <= 0.0f || rect.h <= 0.0f)
        return;
    Gfx& g = *ui.g;
    SftpState& s = app.sftp;
    g.fillRect(rect, t.bg);

    float top = rect.y;
    paintDockHeader(app, ui, t, Rect(rect.x, top, rect.w, 48.0f));
    top += 48.0f;
    top += paintToolbar(app, ui, t, rect.x, top, rect.w, true);
    if (s.folderOpen || s.renameOpen)
        top += paintInlineBar(app, ui, t, rect.x, top, rect.w, true);

    // Pane layout for this frame is captured by paintFilePane (used for drop hit-testing).
    float bottom = rect.b();
    float queueH = s.transfers.empty() ? 0.0f : std::min(136.0f, std::max(0.0f, bottom - top));
    float panesTop = top;
    float panesH = std::max(0.0f, (bottom - queueH) - panesTop);
    if (panesH > 0.0f) {
        float remoteH = std::floor((panesH - 1.0f) * 0.5f);
        if (remoteH < 0.0f)
            remoteH = 0.0f;
        paintFilePane(app, ui, t, Rect(rect.x, panesTop, rect.w, remoteH), Side::Remote, true);
        if (panesH > remoteH + 1.0f)
            g.fillRect(Rect(rect.x, panesTop + remoteH, rect.w, 1.0f), t.hairline);
        float localH = std::max(0.0f, panesH - remoteH - 1.0f);
        if (localH > 0.0f)
            paintFilePane(app, ui, t, Rect(rect.x, panesTop + remoteH + 1.0f, rect.w, localH), Side::Local, true);
    }
    if (queueH > 0.0f)
        paintTransferQueue(app, ui, t, Rect(rect.x, bottom - queueH, rect.w, queueH), true);
    paintSftpDropMarks(app, ui, t);
}

// =============================================================================================
// Drag ghost (painted by shell.cpp above the shell content, below overlays and toasts)
// =============================================================================================

void paintSftpDragGhost(App& app, Ui& ui, const Palette& t, float w, float h) {
    const SftpDrag& d = app.sftp.drag;
    if (!d.active() || app.mode != AppMode::Unlocked || app.overlay != Overlay::None || app.updater.restartConfirm)
        return;
    Gfx& g = *ui.g;
    const SftpState& s = app.sftp;
    const bool upload = d.source == Side::Local;
    std::string detail;
    Color detailCol = t.muted;
    if (d.targetValid) {
        std::string folderName;
        if (d.targetFolder >= 0) {
            const std::vector<FileEntry>* destList = upload ? s.remoteEntries() : s.localEntries();
            if (destList && d.targetFolder < (int)destList->size())
                folderName = (*destList)[(size_t)d.targetFolder].name;
        }
        if (d.kind == FileKind::Dir) {
            detail = "Folder transfer isn't supported yet";
        } else {
            std::string dest;
            if (upload) {
                dest = remoteKeyOf(s);
                if (!folderName.empty())
                    dest = dest == "/" ? "/" + folderName : dest + "/" + folderName;
            } else {
                dest = s.localPath.empty() ? std::string("C:") : s.localPath.back();
                if (!folderName.empty())
                    dest += "/" + folderName;
            }
            detail = std::string(upload ? "Upload to " : "Download to ") + dest;
            detailCol = t.accent_text;
        }
    } else {
        detail = upload ? "Drop on the Remote pane" : "Drop on the Local pane";
    }

    auto [icon, iconCol] = fileIcon(d.kind, t);
    const float padX = 10.0f, iconSz = 16.0f, gap = 8.0f;
    float nameW = std::min(g.textWidth(d.name, ts::SMALL_MEDIUM), 210.0f);
    float detailW = std::min(g.textWidth(detail, ts::SMALL), 260.0f);
    float gw = padX + iconSz + gap + std::max(nameW, detailW) + padX;
    float gh = 6.0f + ts::SMALL_MEDIUM.lh + 1.0f + ts::SMALL.lh + 6.0f;
    float gx = std::clamp(d.x + 16.0f, 8.0f, std::max(8.0f, w - gw - 8.0f));
    float gy = d.y + 18.0f;
    if (gy + gh > h - 8.0f)
        gy = d.y - gh - 12.0f;  // flip above the pointer near the bottom edge
    gy = std::clamp(gy, 8.0f, std::max(8.0f, h - gh - 8.0f));
    Rect r(gx, gy, gw, gh);
    g.shadow(r, metrics::R_MD, 4.0f, t.shadow);
    g.fillRound(r, metrics::R_MD, t.panel);
    g.strokeRound(r, metrics::R_MD, d.targetValid ? t.accent_line : t.hairline, 1.0f);
    drawIcon(g, icon, Rect(r.x + padX, r.y + 6.0f + 0.5f, iconSz, iconSz), iconCol);
    float tx = r.x + padX + iconSz + gap;
    float tw = std::max(0.0f, r.w - (padX + iconSz + gap) - padX);
    g.drawText(Rect(tx, r.y + 6.0f, tw, ts::SMALL_MEDIUM.lh), d.name, ts::SMALL_MEDIUM, t.text, HAlign::Left,
               VAlign::Middle, (unsigned)TextFlags::Ellipsis);
    float detailY = r.y + 6.0f + ts::SMALL_MEDIUM.lh + 1.0f;
    g.drawText(Rect(tx, detailY, tw, ts::SMALL.lh), detail, ts::SMALL, detailCol, HAlign::Left, VAlign::Middle,
               (unsigned)TextFlags::Ellipsis);
}

// =============================================================================================
// Commands
// =============================================================================================

bool cmdSftp(App& app, const std::string& id) {
    const bool submit = id.rfind("submit:sftp:", 0) == 0;
    if (!submit && id.rfind("sftp:", 0) != 0)
        return false;
    const std::string cid = submit ? id.substr(7) : id;  // strip "submit:" for input submit ids
    SftpState& s = app.sftp;

    if (cid == "sftp:back") {
        app.view = MainView::Terminal;
        app.filesDock = false;
        return true;
    }
    if (cid == "sftp:dock-close") {
        app.filesDock = false;
        return true;
    }
    if (cid == "sftp:aim-local") {
        s.activeSide = Side::Local;
        return true;
    }
    if (cid == "sftp:aim-remote") {
        s.activeSide = Side::Remote;
        return true;
    }

    int idx = -1;
    if (parseIndex(cid, "sftp:row-local:", idx) || parseIndex(cid, "sftp:row-remote:", idx)) {
        Side side = cid.rfind("sftp:row-local:", 0) == 0 ? Side::Local : Side::Remote;
        s.activeSide = side;
        const std::vector<FileEntry>* list = side == Side::Local ? s.localEntries() : s.remoteEntries();
        if (!list || idx < 0 || idx >= (int)list->size())
            return true;
        FileEntry entry = (*list)[(size_t)idx];
        std::optional<std::string>& sel = selRef(s, side);
        if (entry.kind == FileKind::Dir && sel && *sel == entry.name) {
            // Second click on an already selected folder opens it.
            pathRef(s, side).push_back(entry.name);
            sel.reset();
            closeInline(s);
        } else {
            sel = entry.name;
        }
        return true;
    }

    if (parseIndex(cid, "sftp:crumb-local:", idx) || parseIndex(cid, "sftp:crumb-remote:", idx)) {
        Side side = cid.rfind("sftp:crumb-local:", 0) == 0 ? Side::Local : Side::Remote;
        if (idx < 0)
            return true;
        std::vector<std::string>& path = pathRef(s, side);
        if ((size_t)idx < path.size())
            path.resize((size_t)idx);
        selRef(s, side).reset();
        s.activeSide = side;
        closeInline(s);
        return true;
    }

    if (cid == "sftp:refresh") {
        Side side = s.activeSide;
        std::string key = paneKey(s, side);
        auto& dirs = side == Side::Local ? s.localDirs : s.remoteDirs;
        auto it = dirs.find(key);
        if (it != dirs.end()) {
            auto& list = it->second;
            std::stable_sort(list.begin(), list.end(), [](const FileEntry& a, const FileEntry& b) {
                bool ad = a.kind == FileKind::Dir, bd = b.kind == FileKind::Dir;
                if (ad != bd)
                    return ad;
                return compareIgnoreCase(a.name, b.name) < 0;
            });
        }
        app.addToast(ToastKind::Info, std::string(side == Side::Local ? "Local" : "Remote") + " folder refreshed");
        return true;
    }

    if (cid == "sftp:upload") {
        enqueueTransfer(app, TransferDir::Upload);
        return true;
    }
    if (cid == "sftp:download") {
        enqueueTransfer(app, TransferDir::Download);
        return true;
    }
    // External OS file drops (Explorer/Finder): upload each dropped regular file into the Remote
    // pane's current folder, or into the folder row under the pointer.
    {
        int externalFolder = -1;
        if (parseSftpExternalDropCommand(cid, externalFolder)) {
            std::vector<std::string> paths;
            paths.swap(s.pendingExternalUploads);
            std::string destPath = remoteKeyOf(s);
            if (externalFolder >= 0) {
                const std::vector<FileEntry>* destList = s.remoteEntries();
                if (destList && externalFolder < (int)destList->size() &&
                    (*destList)[(size_t)externalFolder].kind == FileKind::Dir) {
                    const std::string& folderName = (*destList)[(size_t)externalFolder].name;
                    destPath = destPath == "/" ? "/" + folderName : destPath + "/" + folderName;
                }
            }
            std::vector<std::string> uploaded;
            for (const std::string& path : paths) {
                fs::path p = fs::u8path(path);
                std::error_code ec;
                if (!fs::is_regular_file(p, ec))
                    continue;
                uint64_t size = (uint64_t)fs::file_size(p, ec);
                if (ec)
                    size = 0;
                auto u = p.filename().u8string();
                std::string name((const char*)u.data(), u.size());
                int id = s.takeId();
                uint64_t total = std::max<uint64_t>(size, 1);
                double duration = 1.6 + (double)(id % 4) * 0.45;
                double speed = (double)total / duration;
                Transfer tr;
                tr.id = id;
                tr.name = name;
                tr.dir = TransferDir::Upload;
                tr.destSide = Side::Remote;
                tr.destPath = destPath;
                tr.destLabel = destPath;
                tr.entry = FileEntry{name, kindForName(name), size, "25 Dec 2026"};
                tr.total = total;
                tr.done = 0.0;
                tr.speed = speed;
                tr.status = TransferStatus::Active;
                s.transfers.push_back(tr);
                uploaded.push_back(name);
            }
            if (uploaded.size() == 1)
                app.addToast(ToastKind::Info,
                             std::string("Uploading ") + LQUOTE + uploaded[0] + RQUOTE + " " + ARROW + " " + destPath);
            else if (uploaded.size() > 1)
                app.addToast(ToastKind::Info,
                             "Uploading " + std::to_string(uploaded.size()) + " files " + ARROW + " " + destPath);
            return true;
        }
    }
    // In-app drag & drop: local row -> remote pane is an upload, remote row -> local pane a download.
    {
        Side dropFrom = Side::Local;
        int dropRow = -1, dropFolder = -1;
        if (parseSftpDropCommand(cid, dropFrom, dropRow, dropFolder)) {
            enqueueTransfer(app, dropFrom == Side::Local ? TransferDir::Upload : TransferDir::Download, dropRow,
                            dropFolder);
            return true;
        }
    }

    if (parseIndex(cid, "sftp:cancel:", idx)) {
        for (auto& tr : s.transfers) {
            if (tr.id == idx && tr.status == TransferStatus::Active) {
                tr.status = TransferStatus::Cancelled;
                app.addToast(ToastKind::Info, std::string("Transfer cancelled: ") + LQUOTE + tr.name + RQUOTE);
                break;
            }
        }
        return true;
    }

    if (cid == "sftp:clear-done") {
        s.transfers.erase(std::remove_if(s.transfers.begin(), s.transfers.end(),
                                         [](const Transfer& tr) { return tr.status != TransferStatus::Active; }),
                          s.transfers.end());
        return true;
    }

    if (cid == "sftp:new-folder") {
        s.folderOpen = true;
        s.folderEdit.clear();
        s.folderError.clear();
        s.renameOpen = false;
        s.renameError.clear();
        return true;
    }

    if (cid == "sftp:inline-cancel") {
        closeInline(s);
        return true;
    }

    // Clicking the input field itself yields "sftp:folder-input" / "sftp:rename-input" (no-op here);
    // only Enter's "submit:sftp:..." form applies the inline bar.
    if (submit && cid == "sftp:folder-input") {
        createFolder(app);
        return true;
    }
    if (submit && cid == "sftp:rename-input") {
        applyRename(app);
        return true;
    }
    if (cid == "sftp:inline-apply") {
        if (s.folderOpen)
            createFolder(app);
        else if (s.renameOpen)
            applyRename(app);
        return true;
    }

    if (cid == "sftp:rename") {
        Side side = s.activeSide;
        const FileEntry* e = selectedEntryOf(s, side);
        if (!e) {
            app.addToast(ToastKind::Info, "Select a file or folder to rename");
            return true;
        }
        s.renameOpen = true;
        s.folderOpen = false;
        s.renameSide = side;
        s.renameFrom = e->name;
        s.renameEdit = e->name;
        s.renameError.clear();
        s.folderError.clear();
        return true;
    }

    if (cid == "sftp:delete") {
        Side side = s.activeSide;
        const FileEntry* e = selectedEntryOf(s, side);
        if (!e) {
            app.addToast(ToastKind::Info, "Select a file or folder to delete");
            return true;
        }
        std::string name = e->name;
        std::string key = paneKey(s, side);
        auto& dirs = side == Side::Local ? s.localDirs : s.remoteDirs;
        auto it = dirs.find(key);
        if (it != dirs.end()) {
            auto& list = it->second;
            list.erase(std::remove_if(list.begin(), list.end(), [&](const FileEntry& fe) { return fe.name == name; }),
                       list.end());
        }
        selRef(s, side).reset();
        closeInline(s);
        app.addToast(ToastKind::Success, std::string("Deleted ") + LQUOTE + name + RQUOTE);
        return true;
    }

    // Every "sftp:*" / "submit:sftp:*" id belongs to this lane (unknown ones are harmless no-ops).
    return true;
}
