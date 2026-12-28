// Host-key verification dialogs: trust-on-first-use for unknown hosts, and a blocking,
// deliberate flow when a server presents a key that differs from the trusted one.
// Mirrors apps/desktop/src/ui/hostkey.rs + hostkey_* handlers in state.rs/actions.rs.
#include "app/app.h"
#include "platform/platform.h"
#include <algorithm>
#include <cctype>
#include <cstring>
#include <string>

namespace {

float wrapH(Gfx& g, const std::string& s, const TextStyle& st, float w) {
    return g.measureText(s, st, w, (unsigned)TextFlags::Wrap).height;
}

void clipboardWrite(const std::string& utf8) {
    platform::clipboardWrite(utf8);
}

bool equalsIgnoreCase(const std::string& a, const std::string& b) {
    if (a.size() != b.size())
        return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::tolower((unsigned char)a[i]) != std::tolower((unsigned char)b[i]))
            return false;
    }
    return true;
}

const TextStyle& fpStyle() {
    static const TextStyle st{FontFace::MonoMedium, 13.0f, 20.0f, 0.0f};
    return st;
}

struct FpCardLayout {
    float height = 0, headH = 0, fpTextH = 0, copyBtn = 0;
};

FpCardLayout measureFpCard(Gfx& g, float cardW, const std::string& fingerprint, bool withCopy) {
    FpCardLayout c;
    c.copyBtn = withCopy ? 26.0f : 0.0f;
    c.headH = std::max(ts::LABEL.lh, c.copyBtn);
    c.fpTextH = wrapH(g, fingerprint, fpStyle(), cardW - 24.0f);
    c.height = 12.0f + c.headH + 6.0f + 20.0f + 6.0f + c.fpTextH + 12.0f;
    return c;
}

void drawFpCard(Ui& ui, const Palette& t, float x, float y, float cardW, const FpCardLayout& c,
                const std::string& label, Color labelColor, const std::string& keyType, BadgeTone tone,
                const std::string& fingerprint, Color fpColor, bool danger, bool withCopy, const std::string& copyId) {
    Gfx& g = *ui.g;
    Rect card(x, y, cardW, c.height);
    g.fillRound(card, metrics::R_MD, danger ? t.danger_soft : t.input_bg);
    g.strokeRound(card, metrics::R_MD, danger ? t.danger.withA(0.45f) : t.hairline, 1.0f);
    float ix = x + 12.0f, iy = y + 12.0f, iw = cardW - 24.0f;
    if (withCopy) {
        widgets::iconBtn(ui, copyId, Rect(ix + iw - c.copyBtn, iy, c.copyBtn, c.copyBtn), Icon::Copy,
                         IconBtnKind::Ghost, t, 15.0f);
    }
    float labelW = iw - (withCopy ? c.copyBtn + 8.0f : 0.0f);
    g.drawText(Rect(ix, iy, labelW, c.headH), label, ts::LABEL, labelColor, HAlign::Left, VAlign::Middle);
    float by = iy + c.headH + 6.0f;
    widgets::drawBadge(g, ix, by, keyType, tone, t);
    float fy = by + 20.0f + 6.0f;
    g.drawText(Rect(ix, fy, iw, c.fpTextH + 2.0f), fingerprint, fpStyle(), fpColor, HAlign::Left, VAlign::Top,
               (unsigned)TextFlags::Wrap);
}

float headerRowHeight() {
    return std::max(40.0f, ts::H1.lh + 2.0f + ts::SMALL.lh);
}

void drawHeaderRow(Gfx& g, const Palette& t, float x, float y, float rowW, float rowH, bool danger,
                   const std::string& title, const std::string& subtitle, const std::string& badgeLabel,
                   BadgeTone badgeTone) {
    float badgeW = widgets::badgeWidth(g, badgeLabel);
    float colW = rowW - 40.0f - 11.0f - 11.0f - badgeW;
    float colH = ts::H1.lh + 2.0f + ts::SMALL.lh;
    Rect tile(x, y + (rowH - 40.0f) * 0.5f, 40.0f, 40.0f);
    g.fillRound(tile, metrics::R_MD, danger ? t.danger_soft : t.accent_soft);
    g.strokeRound(tile, metrics::R_MD, danger ? t.danger.withA(0.45f) : t.accent_line, 1.0f);
    drawIcon(g, danger ? Icon::Warning : Icon::Shield, Rect(tile.x + 10.0f, tile.y + 10.0f, 20.0f, 20.0f),
             danger ? t.danger_text : t.accent_text);
    float colX = x + 40.0f + 11.0f;
    float colY = y + (rowH - colH) * 0.5f;
    g.drawText(Rect(colX, colY, colW, ts::H1.lh), title, ts::H1, t.text, HAlign::Left, VAlign::Middle,
               (unsigned)TextFlags::Ellipsis);
    g.drawText(Rect(colX, colY + ts::H1.lh + 2.0f, colW, ts::SMALL.lh), subtitle, ts::SMALL, t.muted, HAlign::Left,
               VAlign::Middle, (unsigned)TextFlags::Ellipsis);
    widgets::drawBadge(g, x + rowW - badgeW, y + (rowH - 20.0f) * 0.5f, badgeLabel, badgeTone, t);
}

}  // namespace

void paintHostKey(App& app, Ui& ui, const Palette& t, float w, float h) {
    Gfx& g = *ui.g;
    widgets::scrim(g, Rect(0, 0, w, h), t);
    ui.hit("overlay:scrim", Rect(0, 0, w, h));

    const HostKeyState& hk = app.hostKey;
    const float pad = 24.0f, gap = 14.0f;
    const std::string sub = hk.hostLabel + " \xC2\xB7 " + hk.target;
    const float headH = headerRowHeight();

    if (!hk.mismatch) {
        // ------------------------- Unknown host key (TOFU) -------------------------
        const float dlgW = 560.0f, innerW = dlgW - pad * 2.0f;
        const std::string title = "Unknown host key";
        const std::string body = "CppTerm has not connected to this server before, so it can't confirm the key yet. "
                                 "Check the fingerprint before sending a password or opening a shell.";
        const std::string cardLabel = "Fingerprint presented by the server";
        const std::string noteTitle = "Trust only what you can verify";
        const std::string noteBody = "Compare this fingerprint with the server administrator or a known-good record. "
                                     "If it doesn't match, cancel and investigate.";
        float bodyH = wrapH(g, body, ts::BODY, innerW);
        FpCardLayout cardL = measureFpCard(g, innerW, hk.fingerprint, true);
        float noteH = widgets::noteHeight(g, innerW, noteTitle, noteBody, t);
        const float btnH = 32.0f;
        float dlgH = pad + headH + gap + bodyH + gap + cardL.height + gap + noteH + gap + btnH + pad;
        Rect dlg((w - dlgW) * 0.5f, std::max(20.0f, (h - dlgH) * 0.5f), dlgW, dlgH);
        widgets::dialogBox(g, dlg, t, false);
        ui.hit("hostkey:dialog", dlg);

        float x = dlg.x + pad, y = dlg.y + pad;
        drawHeaderRow(g, t, x, y, innerW, headH, false, title, sub, "First connection", BadgeTone::Accent);
        y += headH + gap;
        g.drawText(Rect(x, y, innerW, bodyH + 2.0f), body, ts::BODY, t.text_soft, HAlign::Left, VAlign::Top,
                   (unsigned)TextFlags::Wrap);
        y += bodyH + gap;
        drawFpCard(ui, t, x, y, innerW, cardL, cardLabel, t.muted, hk.keyType, BadgeTone::Neutral, hk.fingerprint,
                   t.text, false, true, "hostkey:copy-fp");
        y += cardL.height + gap;
        widgets::note(ui, x, y, innerW, NoteTone::Warning, Icon::Warning, noteTitle, noteBody, t);
        y += noteH + gap;

        float cancelW = widgets::btnWidth(ui, "Cancel", false, false);
        float trustW = widgets::btnWidth(ui, "Trust and connect", false, false);
        float trustX = x + innerW - trustW;
        float cancelX = trustX - 8.0f - cancelW;
        widgets::btn(ui, "hostkey:cancel", Rect(cancelX, y, cancelW, btnH), "Cancel", BtnKind::Secondary, t);
        widgets::btn(ui, "hostkey:trust", Rect(trustX, y, trustW, btnH), "Trust and connect", BtnKind::Primary, t);
        return;
    }

    // ------------------------- Host key changed (blocked) -------------------------
    const float dlgW = 640.0f, innerW = dlgW - pad * 2.0f;
    const std::string body =
        "The key presented by this server does not match the key CppTerm trusted before. "
        "This can mean the server was rebuilt \xE2\x80\x94 or that the connection is being intercepted. "
        "The session stays blocked until you decide.";
    float bodyH = wrapH(g, body, ts::BODY, innerW);
    std::string trustedType = hk.trustedType.value_or("ssh-ed25519");
    std::string trustedFp = hk.trustedFp.value_or("\xE2\x80\x94");
    FpCardLayout c1 = measureFpCard(g, innerW, trustedFp, false);
    FpCardLayout c2 = measureFpCard(g, innerW, hk.fingerprint, true);
    const std::string ackLabel = "I verified the new fingerprint with the server administrator";
    const std::string ackHelp = "Only replace the trusted key if you confirmed the change through a separate channel.";
    float ackHelpW = innerW - 20.0f - 34.0f - 12.0f;
    float switchH = 14.0f + ts::BODY_MEDIUM.lh + 2.0f + wrapH(g, ackHelp, ts::SMALL, ackHelpW);
    float cancelW = widgets::btnWidth(ui, "Cancel", false, false);
    float replaceW = widgets::btnWidth(ui, "Replace trusted key", false, false);
    float actionsW = cancelW + 8.0f + replaceW;
    std::string status = hk.ack ? "Replacing will trust the new key for every future connection."
                                : "Confirm the check above to enable replacing the trusted key.";
    float statusW = innerW - 10.0f - actionsW;
    float statusH = wrapH(g, status, ts::SMALL, statusW);
    float bottomH = std::max(statusH, 32.0f);
    float dlgH = pad + headH + gap + bodyH + gap + c1.height + gap + c2.height + gap + switchH + gap + bottomH + pad;
    Rect dlg((w - dlgW) * 0.5f, std::max(20.0f, (h - dlgH) * 0.5f), dlgW, dlgH);
    widgets::dialogBox(g, dlg, t, true);
    ui.hit("hostkey:dialog", dlg);

    float x = dlg.x + pad, y = dlg.y + pad;
    drawHeaderRow(g, t, x, y, innerW, headH, true, "Host key has changed", sub, "Connection blocked",
                  BadgeTone::Danger);
    y += headH + gap;
    g.drawText(Rect(x, y, innerW, bodyH + 2.0f), body, ts::BODY, t.text_soft, HAlign::Left, VAlign::Top,
               (unsigned)TextFlags::Wrap);
    y += bodyH + gap;
    drawFpCard(ui, t, x, y, innerW, c1, "Trusted previously", t.muted, trustedType, BadgeTone::Neutral, trustedFp,
               t.muted, false, false, "");
    y += c1.height + gap;
    drawFpCard(ui, t, x, y, innerW, c2, "Presented now", t.danger_text, hk.keyType, BadgeTone::Danger, hk.fingerprint,
               t.danger_text, true, true, "hostkey:copy-fp");
    y += c2.height + gap;
    widgets::switchRow(ui, "hostkey:ack", x, y, innerW, ackLabel, ackHelp, hk.ack, true, t);
    y += switchH + gap;

    g.drawText(Rect(x, y + (bottomH - statusH) * 0.5f, statusW, statusH + 2.0f), status, ts::SMALL, t.muted,
               HAlign::Left, VAlign::Top, (unsigned)TextFlags::Wrap);
    float by = y + (bottomH - 32.0f) * 0.5f;
    float replaceX = x + innerW - replaceW;
    float cancelX = replaceX - 8.0f - cancelW;
    widgets::btn(ui, "hostkey:cancel", Rect(cancelX, by, cancelW, 32.0f), "Cancel", BtnKind::Secondary, t);
    widgets::btn(ui, "hostkey:replace", Rect(replaceX, by, replaceW, 32.0f), "Replace trusted key", BtnKind::Danger, t,
                 false, hk.ack);
}

bool cmdHostKey(App& app, const std::string& id) {
    if (id == "hostkey:dialog")
        return true;

    if (id == "hostkey:copy-fp") {
        if (!app.hostKey.fingerprint.empty()) {
            clipboardWrite(app.hostKey.fingerprint);
            app.addToast(ToastKind::Success, "Fingerprint copied");
        }
        return true;
    }

    if (id == "hostkey:ack") {
        if (app.hostKey.mismatch)
            app.hostKey.ack = !app.hostKey.ack;
        return true;
    }

    if (id == "hostkey:cancel") {
        bool mismatch = app.hostKey.mismatch;
        app.hostKey.active = false;
        app.closeOverlay();
        app.addToast(ToastKind::Info,
                     mismatch ? "Connection blocked \xE2\x80\x94 trusted key kept" : "Host key was not trusted");
        return true;
    }

    if (id == "hostkey:trust") {
        HostKeyState& hk = app.hostKey;
        if (hk.mismatch)
            return true;
        if (!hk.hostId)
            return true;
        Host* host = app.hostById(*hk.hostId);
        if (!host)
            return true;
        std::string hostname = host->hostname;
        int port = host->port;
        std::string hostId = host->id;
        bool exists = false;
        for (const auto& k : app.data.known_hosts) {
            if (k.port == port && equalsIgnoreCase(k.hostname, hostname)) {
                exists = true;
                break;
            }
        }
        if (!exists) {
            KnownHost kh;
            kh.id = newUuid();
            kh.hostname = hostname;
            kh.port = port;
            kh.key_type = hk.keyType;
            kh.public_key = synthPublicKey(hk.keyType, hk.fingerprint, hostname + ":" + std::to_string(port));
            kh.fingerprint_sha256 = hk.fingerprint;
            kh.added_at = nowMillis();
            app.data.known_hosts.push_back(kh);
        }
        hk.active = false;
        app.closeOverlay();
        app.addToast(ToastKind::Success, "Trusted host key \xE2\x80\x94 connecting");
        app.openHost(hostId);
        return true;
    }

    if (id == "hostkey:replace") {
        HostKeyState& hk = app.hostKey;
        if (!hk.mismatch || !hk.ack)
            return true;
        if (!hk.hostId)
            return true;
        Host* host = app.hostById(*hk.hostId);
        if (!host)
            return true;
        std::string hostname = host->hostname;
        int port = host->port;
        std::string hostId = host->id;
        for (auto& k : app.data.known_hosts) {
            if (k.port == port && equalsIgnoreCase(k.hostname, hostname)) {
                k.key_type = hk.keyType;
                k.fingerprint_sha256 = hk.fingerprint;
                k.public_key = synthPublicKey(hk.keyType, hk.fingerprint, hostname + ":" + std::to_string(port));
                break;
            }
        }
        hk.active = false;
        app.closeOverlay();
        app.addToast(ToastKind::Success, "Trusted key replaced \xE2\x80\x94 connecting");
        app.openHost(hostId);
        return true;
    }

    return false;
}
