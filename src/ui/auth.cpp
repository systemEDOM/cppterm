#include "app/app.h"
#include "ui/screen_helpers.h"
#include <algorithm>

using namespace cppterm::ui;

namespace {
void drawAuthLeft(Gfx& g, const Palette& t, float x, float y, float w, float h, bool live, float termPx) {
palette_unused:;
    g.fillRect(Rect(x, y, w, h), t.term_bg);
    g.fillRect(Rect(x + w - 1.0f, y, 1.0f, h), t.term_line);
    float padX = 40.0f, padTop = 30.0f, padBottom = 26.0f;
    // Top row
    float topY = y + padTop;
    float brandW = g.drawTextAt(x + padX, topY, "CppTerm", ts::BRAND, t.term_white);
    g.drawTextAt(x + padX + brandW + 6.0f, topY, "by OmSoft", ts::LABEL, t.term_dim);
    {
        std::string ver = live ? "v0.2 · local vault" : "v0.2 · demo";
        float vw = g.textWidth(ver, ts::MONO_MICRO);
        g.drawText(Rect(x + w - padX - vw - 2.0f, topY, vw + 4.0f, ts::BRAND.lh), ver, ts::MONO_MICRO, t.term_dim,
                   HAlign::Right, VAlign::Middle);
    }
    // Footer row (measured first for centering the body column)
    float footY = y + h - padBottom - ts::SMALL.lh;
    // Body column measurements
    const float markSize = 54.0f, colGap = 22.0f;
    const char* mast1a = "A ";
    const char* mast1b = "quiet";
    const char* mast1c = " workspace";
    const float mascotW = 460.0f;
    float mastW = g.textWidth("A quiet workspace", ts::HERO);
    // (max width wrap not needed for fixed two lines)
    (void)mascotW;
    (void)mastW;
    float mastH = ts::HERO.lh * 2.0f + 8.0f + ts::H2.lh;
    float cardW = std::min(470.0f, w - padX * 2.0f);
    // transcript heights
    const float lineH = ts::MONO.lh;
    const float transcriptGap = 7.0f;
    // children: 6 mono lines, a 3px spacer, cursor line
    float transcriptH = 6.0f * lineH + 3.0f + lineH + 7.0f * transcriptGap;
    float cardH = transcriptH + 32.0f;
    float bodyH = markSize + colGap + mastH + colGap + cardH;
    float areaTop = topY + ts::BRAND.lh, areaBottom = footY;
    float cy = areaTop + (areaBottom - areaTop - bodyH) * 0.5f;
    if (cy < areaTop)
        cy = areaTop;

    // Brand mark
    drawBrandMark(g, Rect(x + padX - 3.0f, cy, markSize, markSize), Color::hex(0xFFFFFF), brandAzureBright());
    float mY = cy + markSize + colGap;
    // Masthead (rich line 1 with "quiet" in term_blue)
    {
        float cx = x + padX;
        g.drawTextAt(cx, mY, mast1a, ts::HERO, t.term_white);
        cx += g.textWidth(mast1a, ts::HERO);
        g.drawTextAt(cx, mY, mast1b, ts::HERO, t.term_blue);
        cx += g.textWidth(mast1b, ts::HERO);
        g.drawTextAt(cx, mY, mast1c, ts::HERO, t.term_white);
        g.drawText(Rect(x + padX, mY + ts::HERO.lh, w - padX * 2, ts::HERO.lh), "for the servers you run.", ts::HERO,
                   t.term_white, HAlign::Left, VAlign::Top);
        g.drawText(Rect(x + padX, mY + ts::HERO.lh * 2.0f + 8.0f, w - padX * 2, ts::H2.lh),
                   "Your infrastructure, in your hands.", ts::H2, t.term_dim, HAlign::Left, VAlign::Top);
    }
    // Transcript card
    float cY = mY + mastH + colGap;
    Rect card(x + padX, cY, cardW, cardH);
    g.fillRound(card, metrics::R_LG, t.term_bg_soft);
    g.strokeRound(card, metrics::R_LG, t.term_line, 1.0f);
    float tx = card.x + 16.0f, ty = card.y + 16.0f;
    auto promptRuns = [&](float px, float py, const std::string& cmd, bool withCmd) -> float {
        float cx = px;
        auto run = [&](const std::string& s, Color c, bool bold) {
            TextStyle st = ts::MONO;
            if (bold)
                st.face = FontFace::MonoBold;
            cx += g.drawTextAt(cx, py, s, st, c);
        };
        run("ops", t.term_green, true);
        run("@", t.term_dim, false);
        run("laptop", t.term_green, true);
        run(":", t.term_dim, false);
        run("~", t.term_cyan, false);
        run("$ ", t.term_fg, false);
        if (withCmd)
            run(cmd, t.term_white, false);
        return cx - px;
    };
    auto transcriptLine = [&](float ly) {
        return [&, ly]() {
            return ly;
        };
    };
    (void)transcriptLine;
    float ly = ty;
    promptRuns(tx, ly, "cppterm status", true);
    ly += lineH + transcriptGap;
    auto kv = [&](const std::string& key, const std::string& val, Color valColor) {
        std::string k = key;
        if (k.size() < 13)
            k.append(13 - k.size(), ' ');
        k += "  ";
        float cx = tx + g.drawTextAt(tx, ly, k, ts::MONO, t.term_dim);
        g.drawTextAt(cx, ly, val, ts::MONO, valColor);
        ly += lineH + transcriptGap;
    };
    kv("vault", "encrypted on this device", t.term_green);
    kv("sync", "none, by design", t.term_cyan);
    kv("telemetry", "off", t.term_cyan);
    kv("host keys", "checked before every session", t.term_green);
    kv("secrets", "never printed, never logged", t.term_fg);
    ly += 3.0f;  // spacer child (already after gap)
    float pw = promptRuns(tx, ly, "", false);
    Rect cursor(tx + pw, ly + (lineH - 15.0f) * 0.5f, 8.0f, 15.0f);
    g.fillRound(cursor, 1.5f, t.term_blue);

    // Footer
    g.drawText(Rect(x + padX, footY, w - padX * 2, ts::SMALL.lh), "Local-first · Open source · No telemetry", ts::SMALL,
               t.term_dim, HAlign::Left, VAlign::Middle);
    std::string ver = CURRENT_VERSION;
    float vw = g.textWidth(ver, ts::MONO_MICRO);
    g.drawText(Rect(x + w - padX - vw - 2.0f, footY, vw + 4.0f, ts::SMALL.lh), ver, ts::MONO_MICRO, t.term_dim,
               HAlign::Right, VAlign::Middle);
}

struct FieldLayout {
    float h = 0;
    float labelH = 0, gap = 5, inputH = metrics::INPUT_H, errH = 0;
};

FieldLayout measureLabeledField(Gfx& g, const std::string& label, const std::string& error, float w) {
    FieldLayout f;
    (void)label;
    f.labelH = ts::LABEL.lh;
    if (!error.empty())
        f.errH = 3.0f + wrapH(g, error, ts::SMALL, w);
    f.h = f.labelH + f.gap + f.inputH + f.errH;
    return f;
}

void toggleLink(Ui& ui, const std::string& id, float x, float y, const std::string& label, const Palette& t,
                float* outW = nullptr) {
    float tw = ui.g->textWidth(label, ts::SMALL_MEDIUM);
    Rect r(x, y, tw + 8.0f, 24.0f);
    if (ui.isHot(id) || ui.isActive(id))
        ui.g->fillRound(r, metrics::R_XS, ui.isActive(id) ? t.press : t.accent_soft);
    ui.g->drawText(r, label, ts::SMALL_MEDIUM, t.accent_text, HAlign::Center, VAlign::Middle);
    ui.hit(id, r);
    if (outW)
        *outW = r.w;
}

struct AuthField {
    std::string label, error, placeholder;
    Rect labelRect, inputRect, eyeRect, errorRect;
    float h = 0;
};

}  // namespace

void paintAuth(App& app, Ui& ui, const Palette& t, float w, float h) {
    Gfx& g = *ui.g;
    g.fillRect(Rect(0, 0, w, h), t.bg);
    float leftW = std::max(396.0f, w * 0.45f);
    float rightX = leftW, rightW = w - leftW;
    drawAuthLeft(g, t, 0, 0, leftW, h, app.live, app.settings.termPx);
    g.fillRect(Rect(rightX, 0, rightW, h), t.bg);

    float contentW = std::min(392.0f, rightW - 80.0f);
    float cx = rightX + (rightW - contentW) * 0.5f;

    if (app.mode == AppMode::Onboarding) {
        auto& o = app.onboarding;
        auto [score, strengthLabel] = app.passwordStrength();
        std::string meterLabel = o.password.empty() ? "Use at least 10 characters" : "Strength: " + strengthLabel;
        std::string body = "CppTerm keeps your hosts, keys and snippets in one encrypted vault on this PC. Choose a "
                           "master password to seal it.";
        std::string noteTitle = "There is no password recovery";
        std::string noteBody =
            "If you forget this password the vault cannot be opened. Keep an encrypted export somewhere safe.";
        std::string switchLabel = "Remember this device";
#ifdef _WIN32
        std::string switchHelp =
            app.live ? "Unlock automatically on this PC without typing your master password. Uses Windows Credential "
                       "Manager; turn it off later in Settings."
                     : "Optional - stores a key in Windows Credential Manager on this PC when enabled.";
#else
        std::string switchHelp =
            app.live ? "Unlock automatically on this device without typing your master password. Uses a protected "
                       "per-user file; turn it off later in Settings."
                     : "Optional - stores a key in a protected per-user file on this computer when enabled.";
#endif
        const float gap = 15.0f;
        float titleH = ts::TITLE_LG.lh;
        float bodyH = wrapH(g, body, ts::BODY, contentW);
        float pwFieldH = measureLabeledField(g, "Master password", o.pwError, contentW).h;
        float meterH = ts::SMALL.lh;
        float confirmFieldH = measureLabeledField(g, "Confirm password", o.confirmError, contentW).h;
        float noteH2 = widgets::noteHeight(g, contentW, noteTitle, noteBody, t);
        float switchH =
            14.0f + ts::BODY_MEDIUM.lh + 2.0f + wrapH(g, switchHelp, ts::SMALL, contentW - 20.0f - 34.0f - 12.0f);
        float btnH = 38.0f;
        float footerH = 24.0f;
        float busyH = 0.0f;
        (void)busyH;
        float total =
            titleH + bodyH + pwFieldH + meterH + confirmFieldH + noteH2 + switchH + btnH + footerH + 8.0f * gap;
        float y = (h - total) * 0.5f;

        g.drawText(Rect(cx, y, contentW, titleH), "Create your local vault", ts::TITLE_LG, t.text, HAlign::Left,
                   VAlign::Top);
        y += titleH + gap;
        g.drawText(Rect(cx, y, contentW, bodyH + 2.0f), body, ts::BODY, t.text_soft, HAlign::Left, VAlign::Top,
                   (unsigned)TextFlags::Wrap);
        y += bodyH + gap;

        // Password field
        {
            bool hasErr = !o.pwError.empty();
            g.drawText(Rect(cx, y, contentW, ts::LABEL.lh), "Master password", ts::LABEL,
                       hasErr ? t.danger_text : t.text_soft, HAlign::Left, VAlign::Middle);
            float inputY = y + ts::LABEL.lh + 5.0f;
            Rect input(cx, inputY, contentW - 36.0f, metrics::INPUT_H);
            widgets::textField(ui, "onboarding-password", input, o.password, "At least 10 characters", t, false, hasErr,
                               true, o.show, !app.live || app.busyLabel().empty());
            Rect eye(input.r() + 6.0f, inputY, 30.0f, 30.0f);
            widgets::iconBtn(ui, "onboarding-show", eye, o.show ? Icon::EyeOff : Icon::Eye, IconBtnKind::Subtle, t,
                             17.0f);
            if (hasErr) {
                float eh = wrapH(g, o.pwError, ts::SMALL, contentW);
                g.drawText(Rect(cx, inputY + metrics::INPUT_H + 3.0f, contentW, eh + 2.0f), o.pwError, ts::SMALL,
                           t.danger_text, HAlign::Left, VAlign::Top, (unsigned)TextFlags::Wrap);
            }
            y += pwFieldH + gap;
        }
        // Strength meter
        {
            Color col = score <= 1 ? t.danger : score == 2 ? t.accent : t.success;
            float labelW = g.textWidth(meterLabel, ts::SMALL);
            float barsW = contentW - 10.0f - labelW;
            float barGap = 5.0f;
            float bw = (barsW - 2.0f * barGap) / 3.0f;
            for (int i = 0; i < 3; ++i) {
                Color bc = score >= i + 1 ? col : t.hairline_soft;
                g.fillRound(Rect(cx + i * (bw + barGap), y + (meterH - 3.0f) * 0.5f, bw, 3.0f), 1.5f, bc);
            }
            g.drawText(Rect(cx + barsW + 10.0f, y, labelW + 2.0f, meterH), meterLabel, ts::SMALL,
                       score == 0 ? t.muted : col, HAlign::Left, VAlign::Middle);
            y += meterH + gap;
        }
        // Confirm field
        {
            bool hasErr = !o.confirmError.empty();
            g.drawText(Rect(cx, y, contentW, ts::LABEL.lh), "Confirm password", ts::LABEL,
                       hasErr ? t.danger_text : t.text_soft, HAlign::Left, VAlign::Middle);
            float inputY = y + ts::LABEL.lh + 5.0f;
            Rect input(cx, inputY, contentW - 36.0f, metrics::INPUT_H);
            widgets::textField(ui, "onboarding-confirm", input, o.confirm, "Type it again", t, false, hasErr, true,
                               o.show, !app.live || app.busyLabel().empty());
            Rect eye(input.r() + 6.0f, inputY, 30.0f, 30.0f);
            widgets::iconBtn(ui, "onboarding-show-2", eye, o.show ? Icon::EyeOff : Icon::Eye, IconBtnKind::Subtle, t,
                             17.0f);
            if (hasErr) {
                float eh = wrapH(g, o.confirmError, ts::SMALL, contentW);
                g.drawText(Rect(cx, inputY + metrics::INPUT_H + 3.0f, contentW, eh + 2.0f), o.confirmError, ts::SMALL,
                           t.danger_text, HAlign::Left, VAlign::Top, (unsigned)TextFlags::Wrap);
            }
            y += confirmFieldH + gap;
        }
        // Recovery note
        widgets::note(ui, cx, y, contentW, NoteTone::Warning, Icon::Warning, noteTitle, noteBody, t);
        y += noteH2 + gap;
        // Remember device switch (live: interactive; demo: disabled, on)
        if (app.live) {
            float sh = widgets::switchRow(ui, "onboarding-remember", cx, y, contentW, switchLabel, switchHelp,
                                          o.remember, true, t);
            y += sh + gap;
        } else {
            widgets::switchRow(ui, "onboarding-remember", cx, y, contentW, switchLabel, switchHelp, true, false, t);
            y += switchH + gap;
        }
        // Submit button
        {
            std::string label = app.live && !app.busyLabel().empty() ? app.busyLabel() : "Create vault and continue";
            widgets::btn(ui, "onboarding-submit", Rect(cx, y, contentW, btnH), label, BtnKind::Primary, t, false,
                         !(app.live && !app.busyLabel().empty()));
            y += btnH + gap;
        }
        // Demo-only footer link
        if (!app.live) {
            float w1 = g.textWidth("Already have a vault?", ts::SMALL);
            float w2 = g.textWidth("Unlock instead", ts::SMALL_MEDIUM) + 8.0f;
            float totalW = w1 + 4.0f + w2;
            float sx = cx + (contentW - totalW) * 0.5f;
            g.drawText(Rect(sx, y, w1 + 2.0f, footerH), "Already have a vault?", ts::SMALL, t.muted, HAlign::Left,
                       VAlign::Middle);
            toggleLink(ui, "auth:to-locked", sx + w1 + 4.0f, y, "Unlock instead", t);
        }
        return;
    }

    // ---------------- Locked ----------------
    auto& l = app.locked;
    bool hasError = !l.error.empty();
    const float gap = 16.0f;
    float tileH = 46.0f;
    std::string desc =
        app.live && app.canUnlockWithDevice()
            ? "This device is remembered. Unlock with your saved device key, or enter your master password."
            : "Enter your master password to open your workspace. Your hosts, keys and sessions stay on this device.";
    float descH = wrapH(g, desc, ts::BODY, contentW);
    float titleBlockH = ts::TITLE_LG.lh + 6.0f + descH;
    float errH = hasError ? widgets::noteHeight(g, contentW, "", l.error, t) : 0.0f;
    float fieldH = ts::LABEL.lh + 5.0f + metrics::INPUT_H;
    float btnH = 38.0f;
    float deviceH = (app.live && app.canUnlockWithDevice()) ? 36.0f : 0.0f;
    float demoRowH = !app.live ? 24.0f : 0.0f;
    float dividerH = !app.live ? 1.0f : 0.0f;
    float linkRowH = !app.live ? 24.0f : 0.0f;
    float footerH = ts::SMALL.lh;
    int count = 5;  // tile, title, field, button, footer
    if (hasError)
        ++count;
    if (deviceH > 0)
        ++count;
    if (!app.live)
        count += 3;
    float total = tileH + titleBlockH + errH + fieldH + btnH + deviceH + demoRowH + dividerH + linkRowH + footerH +
                  (count - 1) * gap;
    float y = std::max(16.0f, (h - total) * 0.5f);

    // lock tile
    {
        Rect tile(cx, y, 46.0f, 46.0f);
        g.fillRound(tile, metrics::R_LG, t.raised);
        g.strokeRound(tile, metrics::R_LG, t.hairline, 1.0f);
        drawIcon(g, Icon::Lock, Rect(cx + (46 - 22) * 0.5f, y + (46 - 22) * 0.5f, 22, 22), t.accent);
        y += tileH + gap;
    }
    // title block
    g.drawText(Rect(cx, y, contentW, ts::TITLE_LG.lh), "Vault is locked", ts::TITLE_LG, t.text, HAlign::Left,
               VAlign::Top);
    g.drawText(Rect(cx, y + ts::TITLE_LG.lh + 6.0f, contentW, descH + 2.0f), desc, ts::BODY, t.text_soft, HAlign::Left,
               VAlign::Top, (unsigned)TextFlags::Wrap);
    y += titleBlockH + gap;
    // error note
    if (hasError) {
        widgets::note(ui, cx, y, contentW, NoteTone::Danger, Icon::Warning, "", l.error, t);
        y += errH + gap;
    }
    // password field
    {
        g.drawText(Rect(cx, y, contentW, ts::LABEL.lh), "Master password", ts::LABEL,
                   hasError ? t.danger_text : t.text_soft, HAlign::Left, VAlign::Middle);
        float inputY = y + ts::LABEL.lh + 5.0f;
        Rect input(cx, inputY, contentW - 36.0f, metrics::INPUT_H);
        widgets::textField(ui, "locked-password", input, l.password, "Enter your master password", t, false, hasError,
                           true, l.show, true);
        Rect eye(input.r() + 6.0f, inputY, 30.0f, 30.0f);
        widgets::iconBtn(ui, "locked-show", eye, l.show ? Icon::EyeOff : Icon::Eye, IconBtnKind::Subtle, t, 17.0f);
        y += fieldH + gap;
    }
    // unlock button
    {
        std::string label = app.live && !app.busyLabel().empty() ? app.busyLabel() : "Unlock";
        widgets::btn(ui, "locked-unlock", Rect(cx, y, contentW, btnH), label, BtnKind::Primary, t, false,
                     !(app.live && !app.busyLabel().empty()));
        y += btnH + gap;
    }
    if (deviceH > 0) {
        widgets::btn(ui, "locked-unlock-device", Rect(cx, y, contentW, 36.0f), "Unlock with this device",
                     BtnKind::Secondary, t, false, true);
        y += 36.0f + gap;
    }
    if (!app.live) {
        // Demo hint row
        {
            std::string a = "Demo build — password:";
            float aw = g.textWidth(a, ts::SMALL);
            float bw = widgets::kbdWidth(g, DEMO_PASSWORD);
            float totalW = aw + 7.0f + bw;
            float sx = cx + (contentW - totalW) * 0.5f;
            g.drawText(Rect(sx, y, aw + 2.0f, 24.0f), a, ts::SMALL, t.muted, HAlign::Left, VAlign::Middle);
            widgets::drawKbd(g, sx + aw + 7.0f, y + 2.0f, DEMO_PASSWORD, t);
            y += demoRowH + gap;
        }
        g.fillRect(Rect(cx, y, contentW, 1.0f), t.hairline_soft);
        y += dividerH + gap;
        {
            float w1 = g.textWidth("First time here?", ts::SMALL);
            float w2 = g.textWidth("Create a local vault", ts::SMALL_MEDIUM) + 8.0f;
            float totalW = w1 + 4.0f + w2;
            float sx = cx + (contentW - totalW) * 0.5f;
            g.drawText(Rect(sx, y, w1 + 2.0f, 24.0f), "First time here?", ts::SMALL, t.muted, HAlign::Left,
                       VAlign::Middle);
            toggleLink(ui, "auth:to-onboarding", sx + w1 + 4.0f, y, "Create a local vault", t);
            y += linkRowH + gap;
        }
    }
    // footer
    {
        std::string foot = "Encrypted at rest · Nothing leaves this device";
        float fw = g.textWidth(foot, ts::SMALL);
        float totalW = 14.0f + 7.0f + fw;
        float sx = cx + (contentW - totalW) * 0.5f;
        drawIcon(g, Icon::ShieldCheck, Rect(sx, y + (ts::SMALL.lh - 14.0f) * 0.5f, 14, 14), t.muted);
        g.drawText(Rect(sx + 21.0f, y, fw + 2.0f, ts::SMALL.lh), foot, ts::SMALL, t.muted, HAlign::Left,
                   VAlign::Middle);
    }
}

bool cmdAuth(App& app, const std::string& id) {
    if (id == "auth:to-locked") {
        app.mode = AppMode::Locked;
        app.locked = LockedState{};
        app.onboarding = OnboardingState{};
        return true;
    }
    if (id == "auth:to-onboarding") {
        app.mode = AppMode::Onboarding;
        app.onboarding = OnboardingState{};
        app.locked = LockedState{};
        return true;
    }
    if (id == "onboarding-show" || id == "onboarding-show-2") {
        app.onboarding.show = !app.onboarding.show;
        return true;
    }
    if (id == "onboarding-remember") {
        if (app.live)
            app.onboarding.remember = !app.onboarding.remember;
        return true;
    }
    if (id == "onboarding-submit" || id == "submit:onboarding-password" || id == "submit:onboarding-confirm") {
        app.submitOnboarding();
        return true;
    }
    if (id == "locked-show") {
        app.locked.show = !app.locked.show;
        return true;
    }
    if (id == "locked-unlock" || id == "submit:locked-password") {
        app.submitUnlock();
        return true;
    }
    if (id == "locked-unlock-device") {
        app.liveUnlockWithDevice();
        return true;
    }
    return false;
}
