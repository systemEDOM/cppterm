#include "app/app.h"
#include "core/updater.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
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

// Only keep hits registered inside a scroll viewport (clamping the visible part) so hidden
// parts of partially scrolled controls cannot steal clicks from the header or footer.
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

float switchRowHeight(Gfx& g, const std::string& help, float w) {
    float contentW = w - 20.0f - 34.0f - 12.0f;
    float helpH = help.empty() ? 0.0f : wrapH(g, help, ts::SMALL, contentW);
    return 14.0f + ts::BODY_MEDIUM.lh + (help.empty() ? 0.0f : 2.0f + helpH);
}

// Height of a setting row: label + wrapping helper text on the left, control of controlH on the right.
float settingRowHeight(Gfx& g, const std::string& helper, float blockW, float controlH) {
    float blockH = ts::BODY_MEDIUM.lh;
    if (!helper.empty())
        blockH += 2.0f + wrapH(g, helper, ts::SMALL, blockW);
    return std::max(blockH, controlH);
}

void drawSettingText(Gfx& g, const Palette& t, float x, float y, float blockW, const std::string& label,
                     const std::string& helper) {
    g.drawText(Rect(x, y, blockW, ts::BODY_MEDIUM.lh), label, ts::BODY_MEDIUM, t.text, HAlign::Left, VAlign::Middle);
    if (!helper.empty()) {
        float hh = wrapH(g, helper, ts::SMALL, blockW);
        g.drawText(Rect(x, y + ts::BODY_MEDIUM.lh + 2.0f, blockW, hh + 1.0f), helper, ts::SMALL, t.muted, HAlign::Left,
                   VAlign::Top, (unsigned)TextFlags::Wrap);
    }
}

std::string formatTermPx(float px) {
    char buf[32];
    if (std::fabs(px - std::round(px)) > 0.01f)
        std::snprintf(buf, sizeof buf, "%.1f pt", px);
    else
        std::snprintf(buf, sizeof buf, "%.0f pt", px);
    return std::string(buf);
}

// ---------------------------------------------------------------------------------------------
// Settings content (pure measure when draw == false, so both passes always agree)
// ---------------------------------------------------------------------------------------------

float settingsBody(App& app, Ui& ui, const Palette& t, float x, float y, float cw, float screenW, bool draw) {
    Gfx& g = *ui.g;
    const SettingsState& st = app.settings;
    const float secGap = 18.0f, titleGap = 8.0f, cardPad = 12.0f, rowGap = 6.0f;
    const float innerW = cw - 2.0f * cardPad;
    const float cardX = x + cardPad;
    float cy = y;
    bool firstSec = true;

    auto beginSection = [&](const std::string& title, float cardH) -> float {
        if (!firstSec)
            cy += secGap;
        firstSec = false;
        float secTop = cy;
        cy += 20.0f + titleGap;
        float cardTop = cy;
        cy += cardH;
        if (draw) {
            widgets::formSection(g, x, secTop, title, t);
            g.fillRound(Rect(x, cardTop, cw, cardH), metrics::R_MD, t.raised);
            g.strokeRound(Rect(x, cardTop, cw, cardH), metrics::R_MD, t.hairline_soft, 1.0f);
        }
        return cardTop;
    };

    // ---- Appearance ----
    {
        const std::string themeHelp =
            "System follows your OS appearance. The sidebar stays brand navy; the terminal keeps its deep navy canvas.";
        const std::string motionHelp = "Snap transitions and reveals instead of sliding them.";
        const float segW = 228.0f;
        float themeBlockW = innerW - 16.0f - segW;
        float themeRowH = settingRowHeight(g, themeHelp, themeBlockW, 30.0f);
        float motionH = switchRowHeight(g, motionHelp, innerW);
        float cardH = cardPad + themeRowH + rowGap + motionH + cardPad;
        float cardTop = beginSection("Appearance", cardH);
        if (draw) {
            float ry = cardTop + cardPad;
            drawSettingText(g, t, cardX, ry, themeBlockW, "Theme", themeHelp);
            int themeIdx = st.theme == ThemePref::Dark ? 0 : st.theme == ThemePref::Light ? 1 : 2;
            widgets::segmented(ui, "settings-theme", cardX + innerW - segW, ry + (themeRowH - 30.0f) * 0.5f, segW,
                               {"Dark", "Light", "System"}, themeIdx, t);
            ry += themeRowH + rowGap;
            widgets::switchRow(ui, "settings-reduce-motion", cardX, ry, innerW, "Reduce motion", motionHelp,
                               st.reduceMotion, true, t);
        }
    }

    // ---- Terminal ----
    {
        const std::string fontHelp = "JetBrains Mono, measured in points. Applies to every open session immediately.";
        const float fontCtrlW = 28.0f + 6.0f + 52.0f + 6.0f + 28.0f;
        float fontBlockW = innerW - 16.0f - fontCtrlW;
        float fontRowH = settingRowHeight(g, fontHelp, fontBlockW, 28.0f);
        const std::string sbHelp = app.live ? "Lines kept per terminal session. Older lines are dropped first."
                                            : "Lines kept per session. The demo shell keeps a short buffer; this value "
                                              "is stored for the real terminal.";
        const float segW = 258.0f;
        float sbBlockW = innerW - 16.0f - segW;
        float sbRowH = settingRowHeight(g, sbHelp, sbBlockW, 30.0f);
        float cardH = cardPad + fontRowH + rowGap + sbRowH + cardPad;
        float cardTop = beginSection("Terminal", cardH);
        if (draw) {
            float ry = cardTop + cardPad;
            drawSettingText(g, t, cardX, ry, fontBlockW, "Font size", fontHelp);
            float cx = cardX + innerW - fontCtrlW;
            float ccy = ry + (fontRowH - 28.0f) * 0.5f;
            widgets::iconBtn(ui, "settings-font-dec", Rect(cx, ccy, 28.0f, 28.0f), Icon::Minus, IconBtnKind::Subtle, t,
                             14.0f);
            g.drawText(Rect(cx + 34.0f, ccy, 52.0f, 28.0f), formatTermPx(st.termPx), ts::MONO_MEDIUM, t.text,
                       HAlign::Center, VAlign::Middle);
            widgets::iconBtn(ui, "settings-font-inc", Rect(cx + 34.0f + 52.0f + 6.0f, ccy, 28.0f, 28.0f), Icon::Plus,
                             IconBtnKind::Subtle, t, 14.0f);
            ry += fontRowH + rowGap;
            drawSettingText(g, t, cardX, ry, sbBlockW, "Scrollback limit", sbHelp);
            int sbIdx = 1;
            if (st.scrollback == 2000)
                sbIdx = 0;
            else if (st.scrollback == 50000)
                sbIdx = 2;
            else if (st.scrollback == 10000)
                sbIdx = 1;
            widgets::segmented(ui, "settings-scrollback", cardX + innerW - segW, ry + (sbRowH - 30.0f) * 0.5f, segW,
                               {"2,000", "10,000", "50,000"}, sbIdx, t);
        }
    }

    // ---- Security ----
    {
        const std::string lockHelp =
            app.live ? "Lock the vault after this much idle time."
                     : "Lock the vault after this much idle time. The demo stores the preference only.";
        const float segW = 258.0f;
        float lockBlockW = innerW - 16.0f - segW;
        float lockRowH = settingRowHeight(g, lockHelp, lockBlockW, 30.0f);
        const std::string discHelp = "When the vault locks, open SSH sessions close and scrollback is cleared.";
        float discH = switchRowHeight(g, discHelp, innerW);
        const std::string noteTitle = "Secrets stay sealed";
        const std::string noteBody =
            "Host passwords, private keys and key passphrases are encrypted by the vault. They are never shown in the "
            "sidebar, terminal, exports or logs unless you unlock them.";
        float noteH = widgets::noteHeight(g, innerW, noteTitle, noteBody, t);
        float cardH = cardPad + lockRowH + rowGap + discH + rowGap + noteH + cardPad;
        float cardTop = beginSection("Security", cardH);
        if (draw) {
            float ry = cardTop + cardPad;
            drawSettingText(g, t, cardX, ry, lockBlockW, "Auto-lock", lockHelp);
            static const int lockOpts[4] = {5, 15, 30, 60};
            int lockIdx = 0, best = 1 << 30;
            for (int i = 0; i < 4; ++i) {
                int d = std::abs(st.autoLockMin - lockOpts[i]);
                if (d < best) {
                    best = d;
                    lockIdx = i;
                }
            }
            widgets::segmented(ui, "settings-autolock", cardX + innerW - segW, ry + (lockRowH - 30.0f) * 0.5f, segW,
                               {"5 min", "15 min", "30 min", "60 min"}, lockIdx, t);
            ry += lockRowH + rowGap;
            widgets::switchRow(ui, "settings-lock-disconnect", cardX, ry, innerW, "Lock disconnects sessions", discHelp,
                               st.lockDisconnects, true, t);
            ry += discH + rowGap;
            widgets::note(ui, cardX, ry, innerW, NoteTone::Info, Icon::ShieldCheck, noteTitle, noteBody, t);
        }
    }

    // ---- Updates (live only) ----
    if (app.live) {
        const LiveUpdaterUi& up = app.updater;
        std::string title, detail, primaryLabel, primaryId, secondaryLabel, secondaryId;
        bool primaryEnabled = true;
        bool primaryIsDownload = false;
        if (up.phase == "Checking") {
            title = "Checking for updates\xE2\x80\xA6";
            detail = "Looking up the latest release on GitHub.";
            primaryLabel = "Checking\xE2\x80\xA6";
            primaryId = "settings-update-now";
            primaryEnabled = false;
        } else if (up.phase == "UpToDate") {
            title = "You're up to date";
            detail = std::string("CppTerm ") + CURRENT_VERSION + " is the latest release.";
            primaryLabel = "Check again";
            primaryId = "settings-update-now";
        } else if (up.phase == "Available") {
            title = "Update v" + up.version + " available";
            detail = "Download and verify it in the background. Nothing restarts until you choose Restart now.";
            primaryLabel = "Download";
            primaryId = "settings-update-download";
            primaryIsDownload = true;
            if (!up.htmlUrl.empty()) {
                secondaryLabel = "Release notes";
                secondaryId = "settings-update-notes";
            }
        } else if (up.phase == "Downloading") {
            title = "Downloading v" + up.version + "\xE2\x80\xA6";
            detail = "Verifying the release signature and checksum, then staging it next to CppTerm.";
            primaryLabel = "Downloading\xE2\x80\xA6";
            primaryId = "settings-update-download";
            primaryEnabled = false;
            primaryIsDownload = true;
        } else if (up.phase == "Ready") {
            title = "Update ready";
            detail = "v" + up.version + " is verified and staged. It installs when you restart, or at the next launch.";
            primaryLabel = "Restart now";
            primaryId = "settings-update-restart";
            if (!up.htmlUrl.empty()) {
                secondaryLabel = "Release notes";
                secondaryId = "settings-update-notes";
            }
            const std::string blocked = updaterRestartBlockedReason(app);
            if (!blocked.empty()) {
                detail += " " + blocked;
                primaryEnabled = false;
            }
        } else if (up.phase == "ManualDownload") {
            title = up.version.empty() ? "Manual update"
                                       : "Update v" + up.version + " available \xE2\x80\x94 download from GitHub";
            detail = up.message.empty() ? up.detail : up.message;
            primaryLabel = "Download from GitHub";
            primaryId = "settings-update-github";
            primaryIsDownload = true;
        } else if (up.phase == "Error") {
            title = "Update check failed";
            detail = up.message.empty() ? "Couldn't check for updates right now." : up.message;
            primaryLabel = "Check for updates";
            primaryId = "settings-update-now";
        } else {
            title = "Not checked yet";
            detail = "Check GitHub Releases for a newer signed build.";
            primaryLabel = "Check for updates";
            primaryId = "settings-update-now";
        }
        const std::string preview = ((up.phase == "Available" || up.phase == "Ready") && !up.notes.empty())
                                        ? cppterm::updater::notesPreview(up.notes)
                                        : std::string();
        const std::string footnote =
            "CppTerm checks github.com/systemEDOM/cppterm for releases. No telemetry or identifiers are sent; this is "
            "the only network request CppTerm makes besides your SSH/SFTP connections.";
        const std::string checkHelp =
            "Ask GitHub for a newer release after you unlock the vault, at most once every 24 hours.";
        const std::string autoHelp = "Download, verify and stage new releases in the background. CppTerm still "
                                     "restarts only when you choose Restart now.";
        const float detailW = innerW - 22.0f;
        const float versionRowH = ts::BODY_MEDIUM.lh + 6.0f;
        const float titleRowH = ts::BODY_MEDIUM.lh + 2.0f;
        const float detailH = detail.empty() ? 0.0f : wrapH(g, detail, ts::SMALL, detailW);
        const float previewH = preview.empty() ? 0.0f : wrapH(g, preview, ts::SMALL, innerW);
        const float actionH = primaryLabel.empty() ? 0.0f : 28.0f;
        const float checkToggleH = switchRowHeight(g, checkHelp, innerW);
        const float autoToggleH = switchRowHeight(g, autoHelp, innerW);
        const float footH = wrapH(g, footnote, ts::SMALL, innerW);
        float cardH = cardPad + versionRowH + titleRowH + (detailH > 0.0f ? 2.0f + detailH : 0.0f) +
                      (previewH > 0.0f ? 6.0f + previewH : 0.0f) + (actionH > 0.0f ? 8.0f + actionH : 0.0f) + 10.0f +
                      checkToggleH + rowGap + autoToggleH + 8.0f + footH + cardPad;
        float cardTop = beginSection("Updates", cardH);
        if (draw) {
            float ry = cardTop + cardPad;
            g.drawText(Rect(cardX, ry, innerW - 80.0f, ts::BODY_MEDIUM.lh), "Current version", ts::BODY_MEDIUM, t.text,
                       HAlign::Left, VAlign::Middle);
            g.drawText(Rect(cardX + innerW - 80.0f, ry, 80.0f, ts::BODY_MEDIUM.lh), std::string("v") + CURRENT_VERSION,
                       ts::MONO_MEDIUM, t.muted, HAlign::Right, VAlign::Middle);
            ry += versionRowH;
            Icon icon = Icon::Refresh;
            Color iconCol = t.muted;
            if (up.phase == "UpToDate" || up.phase == "Ready") {
                icon = Icon::Check;
                iconCol = t.success_text;
            } else if (up.phase == "Available" || up.phase == "Downloading" || up.phase == "ManualDownload") {
                icon = Icon::Download;
                iconCol = t.accent_text;
            } else if (up.phase == "Error") {
                icon = Icon::Warning;
                iconCol = t.danger_text;
            }
            drawIcon(g, icon, Rect(cardX, ry + 2.0f, 15.0f, 15.0f), iconCol);
            g.drawText(Rect(cardX + 22.0f, ry, innerW - 22.0f, ts::BODY_MEDIUM.lh), title, ts::BODY_MEDIUM, t.text,
                       HAlign::Left, VAlign::Middle, (unsigned)TextFlags::Ellipsis);
            ry += titleRowH;
            if (detailH > 0.0f) {
                g.drawText(Rect(cardX + 22.0f, ry + 2.0f, detailW, detailH + 1.0f), detail, ts::SMALL,
                           up.phase == "Error" ? t.danger_text : t.muted, HAlign::Left, VAlign::Top,
                           (unsigned)TextFlags::Wrap);
                ry += 2.0f + detailH;
            }
            if (previewH > 0.0f) {
                g.drawText(Rect(cardX, ry + 6.0f, innerW, previewH + 1.0f), preview, ts::SMALL, t.muted, HAlign::Left,
                           VAlign::Top, (unsigned)TextFlags::Wrap);
                ry += 6.0f + previewH;
            }
            if (actionH > 0.0f) {
                const std::optional<Icon> btnIcon =
                    primaryIsDownload ? std::optional<Icon>(Icon::Download) : std::optional<Icon>(Icon::Refresh);
                const float bw = widgets::btnWidth(ui, primaryLabel, true, true);
                widgets::btn(ui, primaryId, Rect(cardX, ry + 8.0f, bw, 28.0f), primaryLabel, BtnKind::Primary, t, true,
                             primaryEnabled, btnIcon, 14.0f);
                if (!secondaryLabel.empty()) {
                    const float sw = widgets::btnWidth(ui, secondaryLabel, true, false);
                    widgets::btn(ui, secondaryId, Rect(cardX + bw + 8.0f, ry + 8.0f, sw, 28.0f), secondaryLabel,
                                 BtnKind::Ghost, t, true, true);
                }
                ry += 8.0f + actionH;
            }
            ry += 10.0f;
            widgets::switchRow(ui, "settings-check-updates", cardX, ry, innerW, "Check for updates on startup",
                               checkHelp, app.settings.checkUpdatesOnStartup, true, t);
            ry += checkToggleH + rowGap;
            widgets::switchRow(ui, "settings-auto-download", cardX, ry, innerW, "Download updates automatically",
                               autoHelp, app.settings.autoDownloadUpdates, true, t);
            ry += autoToggleH + 8.0f;
            g.drawText(Rect(cardX, ry, innerW, footH + 1.0f), footnote, ts::SMALL, t.muted, HAlign::Left, VAlign::Top,
                       (unsigned)TextFlags::Wrap);
        }
    }

    // ---- About ----
    {
        std::string title = std::string("CppTerm ") + CURRENT_VERSION + (app.live ? " · C++ rewrite" : " · demo build");
        const std::string sub =
            "Montserrat & JetBrains Mono under SIL OFL 1.1 · No telemetry, no accounts, no cloud sync.";
        const std::string resetLabel = "Reset demo data";
        float btnW = app.live ? 0.0f : widgets::btnWidth(ui, resetLabel, true, true);
        float btnSpace = app.live ? 0.0f : btnW + 10.0f;
        float textW = std::max(0.0f, innerW - btnSpace);
        float subH = wrapH(g, sub, ts::SMALL, textW);
        float textH = ts::BODY_MEDIUM.lh + 3.0f + subH;
        float rowH = std::max(textH, app.live ? 0.0f : 28.0f);
        float cardH = cardPad + rowH + cardPad;
        float cardTop = beginSection("About", cardH);
        if (draw) {
            float ry = cardTop + cardPad;
            g.drawText(Rect(cardX, ry, textW, ts::BODY_MEDIUM.lh), title, ts::BODY_MEDIUM, t.text, HAlign::Left,
                       VAlign::Middle, (unsigned)TextFlags::Ellipsis);
            g.drawText(Rect(cardX, ry + ts::BODY_MEDIUM.lh + 3.0f, textW, subH + 1.0f), sub, ts::SMALL, t.muted,
                       HAlign::Left, VAlign::Top, (unsigned)TextFlags::Wrap);
            if (!app.live) {
                Rect br(cardX + innerW - btnW, ry + (rowH - 28.0f) * 0.5f, btnW, 28.0f);
                widgets::btn(ui, "settings:reset", br, resetLabel, BtnKind::Subtle, t, true, true, Icon::Refresh,
                             14.0f);
            }
        }
    }

    return cy - y;
}

}  // namespace

// =============================================================================================
// Overlay paint
// =============================================================================================

void paintSettings(App& app, Ui& ui, const Palette& t, float w, float h) {
    Gfx& g = *ui.g;

    // Scrim first so clicks outside the dialog close it.
    widgets::scrim(g, Rect(0, 0, w, h), t);
    ui.hit("overlay:scrim", Rect(0, 0, w, h));

    float dw = std::min(760.0f, w - 32.0f);
    float dh = std::min(640.0f, h - 32.0f);
    Rect dlg((w - dw) * 0.5f, (h - dh) * 0.5f, dw, dh);
    widgets::dialogBox(g, dlg, t);
    // Swallow clicks inside the dialog surface so only the scrim outside it closes the overlay.
    ui.hit("settings:dialog", dlg);

    // Header band (px24 pt20 pb14, close 30x30 ghost X, bottom hairline_soft).
    const float hx = dlg.x + 24.0f, hy = dlg.y + 20.0f;
    const float closeSize = 30.0f;
    const float textW = std::max(0.0f, dw - 48.0f - closeSize - 8.0f);
    const std::string subtitle =
        app.live ? "Appearance, terminal defaults, security and updates. Changes apply immediately."
                 : "Appearance, terminal defaults and vault behaviour. Changes apply immediately in the demo.";
    float subH = wrapH(g, subtitle, ts::SMALL, textW);
    g.drawText(Rect(hx, hy, textW, ts::H1.lh), "Settings", ts::H1, t.text, HAlign::Left, VAlign::Middle);
    g.drawText(Rect(hx, hy + ts::H1.lh + 3.0f, textW, subH + 1.0f), subtitle, ts::SMALL, t.muted, HAlign::Left,
               VAlign::Top, (unsigned)TextFlags::Wrap);
    float headerBottom = hy + ts::H1.lh + 3.0f + subH + 14.0f;
    widgets::iconBtn(ui, "overlay:close", Rect(dlg.r() - 16.0f - closeSize, dlg.y + 14.0f, closeSize, closeSize),
                     Icon::X, IconBtnKind::Ghost, t, 17.0f);
    g.fillRect(Rect(dlg.x, headerBottom, dw, 1.0f), t.hairline_soft);

    // Scrollable body (px24 py18, column gap 18).
    Rect viewport(dlg.x, headerBottom + 1.0f, dw, std::max(0.0f, dlg.b() - (headerBottom + 1.0f)));
    const float contentX = dlg.x + 24.0f;
    const float cw = dw - 48.0f;
    const float padTop = 18.0f, padBottom = 18.0f;

    float bodyH = settingsBody(app, ui, t, contentX, 0.0f, cw, w, false);
    size_t mark = ui.hits.size();
    float off = ui.scrollBegin("settings-scroll", viewport, padTop + bodyH + padBottom);
    settingsBody(app, ui, t, contentX, viewport.y - off + padTop, cw, w, true);
    ui.scrollEnd();
    clipScrollHits(ui, mark, viewport);
}

// =============================================================================================
// Commands
// =============================================================================================

bool cmdSettings(App& app, const std::string& id) {
    if (app.overlay != Overlay::Settings)
        return false;
    auto& st = app.settings;

    // Theme
    if (id == "settings-theme:0") {
        st.theme = ThemePref::Dark;
        return true;
    }
    if (id == "settings-theme:1") {
        st.theme = ThemePref::Light;
        return true;
    }
    if (id == "settings-theme:2") {
        st.theme = ThemePref::System;
        return true;
    }
    if (id == "settings-reduce-motion") {
        st.reduceMotion = !st.reduceMotion;
        return true;
    }

    // Terminal font size: demo clamps 11..17 in whole steps, live 10..28 in half steps.
    if (id == "settings-font-dec" || id == "settings-font-inc") {
        float step = app.live ? 0.5f : 1.0f;
        float lo = app.live ? 10.0f : 11.0f;
        float hi = app.live ? 28.0f : 17.0f;
        st.termPx = std::clamp(st.termPx + (id == "settings-font-inc" ? step : -step), lo, hi);
        return true;
    }

    // Scrollback limit
    if (id == "settings-scrollback:0") {
        st.scrollback = 2000;
        return true;
    }
    if (id == "settings-scrollback:1") {
        st.scrollback = 10000;
        return true;
    }
    if (id == "settings-scrollback:2") {
        st.scrollback = 50000;
        return true;
    }

    // Auto-lock
    if (id == "settings-autolock:0") {
        st.autoLockMin = 5;
        return true;
    }
    if (id == "settings-autolock:1") {
        st.autoLockMin = 15;
        return true;
    }
    if (id == "settings-autolock:2") {
        st.autoLockMin = 30;
        return true;
    }
    if (id == "settings-autolock:3") {
        st.autoLockMin = 60;
        return true;
    }
    if (id == "settings-lock-disconnect") {
        st.lockDisconnects = !st.lockDisconnects;
        return true;
    }

    // Reset demo data: back to a fresh workspace with a toast.
    if (id == "settings:reset") {
        if (app.live)
            return true;
        app.initDemo();
        app.addToast(ToastKind::Success, "Demo data reset");
        return true;
    }

    return false;
}
