// Split menu popover (tab strip → "Split") for the C++ rewrite.
//
// Anchored under the Split button at the top-right of the tab strip: "Split terminal" (two panes
// side by side, enabled once another tab is open or to stop an active split) followed by the three
// explicit layouts — "Maximize terminal", "Split terminal & Files" (Files docked beside the
// terminal) and "Maximize SFTP" (full-window Files browser). The layouts are mutually exclusive, so
// the checked row shows the current one; picking any option closes the popover.
#include "app/app.h"
#include <algorithm>
#include <string>
#include <vector>

namespace {

constexpr float PANEL_W = 324.0f;
constexpr float PANEL_PAD = 6.0f;
constexpr float ITEM_GAP = 2.0f;
constexpr float ITEM_PX = 8.0f;
constexpr float ITEM_PY = 7.0f;
constexpr float ITEM_ICON = 28.0f;
constexpr float ITEM_CHECK_W = 16.0f;
constexpr float ITEM_CHECK_H = 18.0f;
constexpr float ITEM_GAP_X = 9.0f;  // between icon tile, text column and check slot
constexpr float FOOTER_PT = 4.0f;
constexpr float FOOTER_PB = 2.0f;
constexpr float KBD_H = 20.0f;
constexpr float FOOTER_H = FOOTER_PT + KBD_H + FOOTER_PB;
constexpr float DIVIDER_H = 1.0f;

struct MenuItem {
    std::string id, title, helper;
    Icon icon = Icon::Folder;
    bool checked = false;
    bool enabled = false;
    float helperH = 0.0f;
    float h = 0.0f;
};

std::vector<MenuItem> buildItems(const App& app, Gfx& g, float w) {
    const float itemW = PANEL_W - PANEL_PAD * 2.0f;
    const float colW = itemW - ITEM_PX * 2.0f - ITEM_ICON - ITEM_CHECK_W - ITEM_GAP_X * 2.0f;

    // Layout state: Files is visible either as the dock beside the terminal or full window.
    const bool filesOn = app.filesDock || app.view == MainView::Sftp;
    const bool filesEnabled = filesOn || !app.tabs.empty();
    const bool terminalOnly = app.view == MainView::Terminal && !app.filesDock;
    const bool splitLayout = app.view == MainView::Terminal && app.filesDock;
    const bool sftpMax = app.view == MainView::Sftp;

    // 1) Split terminal: two panes inside the terminal area (independent of the Files layout).
    const bool splitOn = app.splitTab.has_value();
    const bool splitEnabled = splitOn || app.tabs.size() > 1;
    std::string splitHelper;
    if (splitOn)
        splitHelper = "On — two terminal panes side by side. Choose to stop.";
    else if (!splitEnabled)
        splitHelper = "Open another host or tab first.";
    else
        splitHelper = "Side by side with another open tab.";

    // 2-4) Mutually exclusive layouts: terminal only, terminal beside the Files dock, or full SFTP.
    std::string termHelper;
    if (terminalOnly)
        termHelper = "On — terminal has the full window.";
    else if (!filesEnabled)
        termHelper = "Connect to a host first.";
    else
        termHelper = "Hide Files and give the terminal the full window.";

    std::string splitLayoutHelper;
    if (splitLayout && !filesDockSideBySide(app, w))
        splitLayoutHelper = "On — full-window Files while the window is narrow.";
    else if (splitLayout)
        splitLayoutHelper = "On — terminal and Files side by side.";
    else if (!filesEnabled)
        splitLayoutHelper = "Connect to a host first.";
    else
        splitLayoutHelper = "Terminal beside SFTP files in one window.";

    std::string sftpHelper;
    if (sftpMax)
        sftpHelper = "On — SFTP fills the window.";
    else if (!filesEnabled)
        sftpHelper = "Connect to a host first.";
    else
        sftpHelper = "Full-window SFTP file browser.";

    std::vector<MenuItem> items;
    items.push_back(MenuItem{"split:terminal", "Split terminal", splitHelper, Icon::PanelRight, splitOn, splitEnabled});
    items.push_back(
        MenuItem{"layout:terminal", "Maximize terminal", termHelper, Icon::Terminal, terminalOnly, filesEnabled});
    items.push_back(
        MenuItem{"layout:split", "Split terminal & Files", splitLayoutHelper, Icon::Folder, splitLayout, filesEnabled});
    items.push_back(MenuItem{"layout:sftp", "Maximize SFTP", sftpHelper, Icon::Server, sftpMax, filesEnabled});
    for (auto& it : items) {
        it.helperH = g.measureText(it.helper, ts::SMALL, colW, (unsigned)TextFlags::Wrap).height;
        it.h = ITEM_PY + ts::SMALL_MEDIUM.lh + 1.0f + it.helperH + ITEM_PY;
    }
    return items;
}

}  // namespace

void paintSplitMenu(App& app, Ui& ui, const Palette& t, float w, float h, float anchorX, float anchorY) {
    // overlays.cpp passes 0,0: the anchor is derived from the window edge instead.
    (void)anchorX;
    (void)anchorY;
    Gfx& g = *ui.g;

    std::vector<MenuItem> items = buildItems(app, g, w);

    // The Split button sits at the top-right of the tab strip (right edge w-10, y=8..36 inside the
    // 44 px strip); the popover hangs 6 px below the strip, right-aligned to the button.
    const float pw = std::min(PANEL_W, w);
    const float px = w - 10.0f - pw;
    const float py = metrics::TAB_STRIP_H + 6.0f;

    const float itemW = pw - PANEL_PAD * 2.0f;
    const float colW = itemW - ITEM_PX * 2.0f - ITEM_ICON - ITEM_CHECK_W - ITEM_GAP_X * 2.0f;

    float listH = 0.0f;
    for (const auto& it : items)
        listH += it.h + ITEM_GAP;
    const float panelH = PANEL_PAD + listH + DIVIDER_H + ITEM_GAP + FOOTER_H + PANEL_PAD;

    // Semi-transparent scrim first: a press outside the popover closes it via "overlay:scrim".
    // The panel hit registered right after swallows presses on the popover chrome.
    widgets::scrim(g, Rect(0, 0, w, h), t);
    ui.hit("overlay:scrim", Rect(0, 0, w, h), false);

    Rect panel(px, py, pw, panelH);
    g.shadow(panel, metrics::R_LG, 12.0f, t.shadow);
    g.fillRound(panel, metrics::R_LG, t.panel);
    g.strokeRound(panel, metrics::R_LG, t.overlay_border, 1.0f);
    ui.hit("split:panel", panel, false);

    float y = py + PANEL_PAD;
    for (const auto& it : items) {
        Rect r(px + PANEL_PAD, y, itemW, it.h);
        const bool hover = it.enabled && ui.isHot(it.id);
        const bool press = it.enabled && ui.isActive(it.id);

        Color fill = it.checked ? t.accent_soft : Color::transparent();
        if (press)
            fill = t.press;
        else if (hover)
            fill = it.checked ? t.accent.withA(0.22f) : t.hover;
        if (fill.a > 0)
            g.fillRound(r, metrics::R_SM, fill);
        if (it.checked)
            g.strokeRound(r, metrics::R_SM, t.accent_line, 1.0f);

        // Icon tile (top-aligned with the title, like the Rust row).
        Rect tile(r.x + ITEM_PX, r.y + ITEM_PY, ITEM_ICON, ITEM_ICON);
        g.fillRound(tile, metrics::R_SM, it.checked ? t.accent.withA(0.20f) : t.raised);
        g.strokeRound(tile, metrics::R_SM, it.checked ? t.accent_line : t.hairline_soft, 1.0f);
        drawIcon(g, it.icon, Rect(tile.cx() - 7.5f, tile.cy() - 7.5f, 15.0f, 15.0f),
                 (it.enabled || it.checked) ? t.accent_text : t.muted);

        // Title + wrapped helper.
        const float colX = tile.r() + ITEM_GAP_X;
        g.drawText(Rect(colX, r.y + ITEM_PY, colW, ts::SMALL_MEDIUM.lh), it.title, ts::SMALL_MEDIUM,
                   it.enabled ? t.text : t.muted, HAlign::Left, VAlign::Middle, (unsigned)TextFlags::Ellipsis);
        g.drawText(Rect(colX, r.y + ITEM_PY + ts::SMALL_MEDIUM.lh + 1.0f, colW, it.helperH), it.helper, ts::SMALL,
                   it.enabled ? t.muted : t.faint, HAlign::Left, VAlign::Top, (unsigned)TextFlags::Wrap);

        // Check slot (top-aligned; the check is drawn only when the option is on).
        if (it.checked) {
            Rect slot(r.r() - ITEM_PX - ITEM_CHECK_W, r.y + ITEM_PY, ITEM_CHECK_W, ITEM_CHECK_H);
            drawIcon(g, Icon::Check, Rect(slot.cx() - 7.0f, slot.cy() - 7.0f, 14.0f, 14.0f), t.accent_text);
        }

        if (it.enabled)
            ui.hit(it.id, r);
        y += it.h + ITEM_GAP;
    }

    // Hairline divider between the options and the shortcut hint.
    g.fillRect(Rect(px + PANEL_PAD, y, pw - PANEL_PAD * 2.0f, DIVIDER_H), t.hairline_soft);
    y += DIVIDER_H + ITEM_GAP;

    // Footer: kbd "Ctrl Shift S" + "toggles the Files dock".
    const char* keyLabel = "Ctrl Shift S";
    const char* hintLabel = "toggles the Files dock";
    const float kx = px + PANEL_PAD + ITEM_PX;
    const float ky = y + FOOTER_PT;
    const float kw = widgets::drawKbd(g, kx, ky, keyLabel, t);
    g.drawText(Rect(kx + kw + 7.0f, ky, std::max(20.0f, px + pw - PANEL_PAD - ITEM_PX - (kx + kw + 7.0f)), KBD_H),
               hintLabel, ts::SMALL, t.muted, HAlign::Left, VAlign::Middle, (unsigned)TextFlags::Ellipsis);
}

bool cmdSplitMenu(App& app, const std::string& id) {
    if (id == "split:terminal") {
        if (!app.splitTab) {
            if (app.tabs.size() < 2) {
                app.addToast(ToastKind::Info, "Open another host or tab first");
                app.overlay = Overlay::None;
                return true;
            }
            Tab* active = app.activeTabPtr();
            if (!active) {
                active = &app.tabs.front();
                app.activeTab = active->id;
            }
            Tab* secondary = nullptr;
            for (auto& tb : app.tabs) {
                if (tb.id != active->id) {
                    secondary = &tb;
                    break;
                }
            }
            if (secondary) {
                app.splitTab = secondary->id;
                app.focusPane = 0;
                app.focusedTerminal = active->id;
                app.view = MainView::Terminal;
            }
        } else {
            app.splitTab.reset();
            app.focusPane = 0;
            Tab* active = app.activeTabPtr();
            if (!active && !app.tabs.empty()) {
                app.activeTab = app.tabs.front().id;
                active = app.activeTabPtr();
            }
            app.focusedTerminal = active ? std::optional<int>(active->id) : std::nullopt;
        }
        app.overlay = Overlay::None;
        return true;
    }
    if (id == "split:dock-files") {
        if (app.tabs.empty()) {
            app.addToast(ToastKind::Info, "Connect to a host first");
            app.overlay = Overlay::None;
            return true;
        }
        if (app.filesDock) {
            // Docked Files open: hide it, the terminal stays the view.
            app.filesDock = false;
        } else if (app.view == MainView::Sftp) {
            // Full-window Files view: close it and return to the terminal.
            app.filesDock = false;
            app.view = MainView::Terminal;
        } else {
            // Open the dock beside the terminal (narrow windows fall back to full-window SFTP).
            app.filesDock = true;
            app.view = MainView::Terminal;
        }
        app.overlay = Overlay::None;
        return true;
    }
    return false;
}
