// Keychain and Known hosts overlays (immediate-mode Qt implementation).
#include "app/app.h"
#include "core/key_import.h"
#include "ui/screen_helpers.h"
#include "platform/platform.h"
#include <algorithm>
#include <cctype>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace cppterm::ui;

namespace {

const TextStyle PUB_KEY_STYLE{FontFace::MonoRegular, 11.5f, 17.5f, 0.0f};
constexpr int kMaxImportCandidatesShown = 8;
constexpr float kCandidateRowH = 44.0f;

// Shorten the middle of a string (fingerprints) so the tail stays visible.
std::string ellipsizeMiddle(Gfx& g, const std::string& s, const TextStyle& st, float maxW) {
    if (g.textWidth(s, st) <= maxW)
        return s;
    const std::string ell = "\xE2\x80\xA6";
    if (s.size() < 4 || g.textWidth(ell, st) > maxW)
        return ell;
    size_t n = s.size();
    for (size_t keep = n - 1; keep >= 2; --keep) {
        size_t left = (keep + 1) / 2, right = keep / 2;
        std::string cand = s.substr(0, left) + ell + s.substr(n - right);
        if (g.textWidth(cand, st) <= maxW)
            return cand;
    }
    return ell;
}

// Truncate multi-line text (public key previews) to maxLines with a trailing ellipsis.
std::string truncateToLines(Gfx& g, std::string s, const TextStyle& st, float w, int maxLines) {
    if (s.empty() || w <= 1.0f)
        return s;
    const float maxH = (float)maxLines * st.lh;
    if (wrapH(g, s, st, w) <= maxH + 0.5f)
        return s;
    const std::string ell = "\xE2\x80\xA6";
    while (!s.empty()) {
        s.pop_back();
        while (!s.empty() && ((unsigned char)s.back() & 0xC0) == 0x80)
            s.pop_back();
        std::string cand = s + ell;
        if (wrapH(g, cand, st, w) <= maxH + 0.5f)
            return cand;
    }
    return ell;
}

// File name without directory or extension ("C:\Users\me\.ssh\id_ed25519" -> "id_ed25519").
std::string fileStem(const std::string& path) {
    size_t cut = path.find_last_of("/\\");
    std::string base = cut == std::string::npos ? path : path.substr(cut + 1);
    size_t dot = base.find_last_of('.');
    if (dot != std::string::npos && dot > 0)
        base = base.substr(0, dot);
    return base;
}

// Clipboard (native implementation lives in platform_*.cpp).
void clipWrite(const std::string& utf8) {
    platform::clipboardWrite(utf8);
}

// One label per host user that authenticates with this key.
std::vector<std::string> hostsUsingKey(const App& app, const std::string& keyId) {
    std::vector<std::string> labels;
    for (const auto& h : app.data.hosts) {
        for (const auto& ident : h.identities) {
            if (ident.key_id && *ident.key_id == keyId)
                labels.push_back(h.label + " / " + ident.username);
        }
    }
    return labels;
}

std::string usedByMessage(const std::string& keyName, const std::vector<std::string>& labels) {
    std::string msg = "Can't remove " + keyName + ". It is used by " + std::to_string(labels.size()) +
                      (labels.size() == 1 ? " host user: " : " host users: ");
    for (size_t i = 0; i < labels.size(); ++i) {
        if (i)
            msg += ", ";
        msg += labels[i];
    }
    msg += ". Change their authentication first.";
    return msg;
}

// ============================ Keychain ============================

struct KeyFormLayout {
    float w = 0, innerW = 0;
    bool generating = true;
    // shared field metrics
    float captionH = 0, nameErrH = 0, nameBlockH = 0, passHintH = 0, passBlockH = 0;
    float actionsH = 28.0f;
    float h = 0;
    // generate
    std::string hint, help;
    float helpH = 0;
    // import
    std::string importHelp, passHint;
    float importHelpH = 0;
    float importButtonsH = 0;
    bool wrapButtons = false;
    float sourceH = 20.0f;
    bool hasPreview = false;
    float previewH = 0, fpTextH = 0, pubTextH = 0;
    int shownCandidates = 0;
    float candidatesH = 0, moreH = 0;
    float importDetailsH = 0;
};

KeyFormLayout layoutKeyForm(Gfx& g, Ui& ui, const App& app, float w) {
    KeyFormLayout m;
    const KeychainState& kc = app.keychain;
    m.w = w;
    m.innerW = w - 28.0f;
    m.generating = kc.form == KeyForm::Generate;
    m.captionH = ts::SMALL_MEDIUM.lh;
    m.nameErrH = kc.nameError.empty() ? 0.0f : wrapH(g, kc.nameError, ts::SMALL, m.innerW);
    m.nameBlockH = ts::LABEL.lh + 5.0f + metrics::INPUT_H + (m.nameErrH > 0.0f ? 5.0f + m.nameErrH : 0.0f);
    if (m.generating) {
        m.hint = "Optional. Leave blank for a key without a passphrase.";
        m.passHint = m.hint;
        m.help =
            "The private half is sealed in the vault immediately. Only the public key and fingerprint are shown here.";
        m.passHintH = wrapH(g, m.hint, ts::SMALL, m.innerW);
        m.passBlockH = ts::LABEL.lh + 5.0f + metrics::INPUT_H + 5.0f + m.passHintH;
        m.helpH = wrapH(g, m.help, ts::SMALL, m.innerW);
        float total = 14.0f + m.captionH;
        total += 11.0f + m.nameBlockH + 11.0f + m.passBlockH + 11.0f + m.helpH + 11.0f + m.actionsH + 14.0f;
        m.h = total;
        return m;
    }
    // Import: choose a file or scan ~/.ssh, preview the parsed key, then name it.
    m.importHelp =
        "Choose a private key file, or scan ~/.ssh. The public key and fingerprint are read from the private "
        "key; a .pub sibling is optional and detected automatically.";
    m.importHelpH = wrapH(g, m.importHelp, ts::SMALL, m.innerW);
    m.passHint = "Required only for encrypted keys. Stored sealed in the vault and used when connecting.";
    float b1 = widgets::btnWidth(ui, "Choose private key\xE2\x80\xA6", true, true);
    float b2 = widgets::btnWidth(ui, "Scan ~/.ssh", true, true);
    m.wrapButtons = b1 + 6.0f + b2 > m.innerW;
    m.importButtonsH = m.wrapButtons ? 28.0f + 6.0f + 28.0f : 28.0f;
    m.passHintH = wrapH(g, m.passHint, ts::SMALL, m.innerW);
    m.passBlockH = ts::LABEL.lh + 5.0f + metrics::INPUT_H + 5.0f + m.passHintH;

    float details = m.sourceH;
    m.hasPreview = !kc.importFingerprint.empty();
    if (m.hasPreview) {
        m.fpTextH = wrapH(g, kc.importFingerprint, PUB_KEY_STYLE, m.innerW - 24.0f);
        float pubH = 0.0f;
        if (!kc.importPublicKey.empty()) {
            std::string pub = truncateToLines(g, kc.importPublicKey, PUB_KEY_STYLE, m.innerW - 24.0f, 2);
            m.pubTextH = wrapH(g, pub, PUB_KEY_STYLE, m.innerW - 24.0f);
            pubH = 8.0f + ts::LABEL.lh + 4.0f + m.pubTextH;
        }
        m.previewH = 12.0f + 20.0f + 8.0f + ts::LABEL.lh + 4.0f + m.fpTextH + pubH + 12.0f;
        details += 8.0f + m.previewH;
    }
    int totalCand = (int)kc.importCandidates.size();
    m.shownCandidates = std::min(totalCand, kMaxImportCandidatesShown);
    if (m.shownCandidates > 0) {
        float labelBlock = 8.0f + ts::LABEL.lh + 6.0f;
        m.candidatesH = (float)m.shownCandidates * kCandidateRowH + (float)(m.shownCandidates - 1) * 2.0f;
        m.moreH = totalCand > m.shownCandidates ? 6.0f + ts::SMALL.lh : 0.0f;
        details += labelBlock + m.candidatesH + m.moreH;
    }
    m.importDetailsH = details;
    float total = 14.0f + m.captionH + 8.0f + m.importHelpH + 10.0f + m.importButtonsH + 10.0f + details + 12.0f;
    total += m.nameBlockH + 11.0f + m.passBlockH + 11.0f + m.actionsH + 14.0f;
    m.h = total;
    return m;
}

void drawKeyForm(Ui& ui, App& app, const Palette& t, float x, float y, float w, const KeyFormLayout& m) {
    Gfx& g = *ui.g;
    KeychainState& kc = app.keychain;
    Rect card(x, y, w, m.h);
    g.fillRound(card, metrics::R_MD, t.raised);
    g.strokeRound(card, metrics::R_MD, t.hairline, 1.0f);
    float ix = x + 14.0f, iw = m.innerW, cy = y + 14.0f;

    auto drawNameField = [&]() {
        bool err = !kc.nameError.empty();
        g.drawText(Rect(ix, cy, iw, ts::LABEL.lh), "Key name", ts::LABEL, err ? t.danger_text : t.text_soft,
                   HAlign::Left, VAlign::Middle);
        cy += ts::LABEL.lh + 5.0f;
        widgets::textField(ui, "keychain:name", Rect(ix, cy, iw, metrics::INPUT_H), kc.name,
                           m.generating ? "e.g. release-signing" : "id_ed25519", t, false, err);
        cy += metrics::INPUT_H;
        if (err) {
            cy += 5.0f;
            g.drawText(Rect(ix, cy, iw, m.nameErrH + 1.0f), kc.nameError, ts::SMALL, t.danger_text, HAlign::Left,
                       VAlign::Top, (unsigned)TextFlags::Wrap);
            cy += m.nameErrH;
        }
        cy += 11.0f;
    };
    auto drawPassField = [&]() {
        g.drawText(Rect(ix, cy, iw, ts::LABEL.lh), "Passphrase", ts::LABEL, t.text_soft, HAlign::Left, VAlign::Middle);
        cy += ts::LABEL.lh + 5.0f;
        std::string placeholder =
            m.generating ? "Optional"
                         : (kc.importEncrypted ? "Required for this encrypted key" : "Only if the key is encrypted");
        widgets::textField(ui, "keychain:passphrase", Rect(ix, cy, iw, metrics::INPUT_H), kc.passphrase, placeholder, t,
                           false, false, true, false);
        cy += metrics::INPUT_H + 5.0f;
        g.drawText(Rect(ix, cy, iw, m.passHintH + 1.0f), m.passHint, ts::SMALL, t.muted, HAlign::Left, VAlign::Top,
                   (unsigned)TextFlags::Wrap);
        cy += m.passHintH + 11.0f;
    };

    g.drawText(Rect(ix, cy, iw, m.captionH), m.generating ? "Generate a new Ed25519 key" : "Import an existing key",
               ts::SMALL_MEDIUM, t.text_soft, HAlign::Left, VAlign::Middle);

    if (m.generating) {
        cy += m.captionH + 11.0f;
        drawNameField();
        drawPassField();
        g.drawText(Rect(ix, cy, iw, m.helpH + 1.0f), m.help, ts::SMALL, t.muted, HAlign::Left, VAlign::Top,
                   (unsigned)TextFlags::Wrap);
        cy += m.helpH + 11.0f;
    } else {
        cy += m.captionH + 8.0f;
        g.drawText(Rect(ix, cy, iw, m.importHelpH + 1.0f), m.importHelp, ts::SMALL, t.muted, HAlign::Left, VAlign::Top,
                   (unsigned)TextFlags::Wrap);
        cy += m.importHelpH + 10.0f;

        // Source pickers
        {
            float b1W = widgets::btnWidth(ui, "Choose private key\xE2\x80\xA6", true, true);
            float b2W = widgets::btnWidth(ui, "Scan ~/.ssh", true, true);
            const char* pickLabel = "Choose private key\xE2\x80\xA6";
            const char* scanLabel = kc.scanning ? "Scanning\xE2\x80\xA6" : "Scan ~/.ssh";
            if (!m.wrapButtons) {
                widgets::btn(ui, "key-form:pick-file", Rect(ix, cy, b1W, 28.0f), pickLabel, BtnKind::Secondary, t, true,
                             true, Icon::FileText, 14.0f);
                widgets::btn(ui, "key-form:scan-ssh", Rect(ix + b1W + 6.0f, cy, b2W, 28.0f), scanLabel,
                             BtnKind::Secondary, t, true, !kc.scanning, Icon::Search, 14.0f);
            } else {
                widgets::btn(ui, "key-form:pick-file", Rect(ix, cy, b1W, 28.0f), pickLabel, BtnKind::Secondary, t, true,
                             true, Icon::FileText, 14.0f);
                widgets::btn(ui, "key-form:scan-ssh", Rect(ix, cy + 34.0f, b2W, 28.0f), scanLabel,
                             BtnKind::Secondary, t, true, !kc.scanning, Icon::Search, 14.0f);
            }
            cy += m.importButtonsH + 10.0f;
        }

        // Selected source
        {
            bool hasPath = !kc.importPath.empty();
            std::string src = hasPath ? kc.importPath
                                      : (kc.scanning ? "Scanning ~/.ssh\xE2\x80\xA6" : "No private key selected yet.");
            drawIcon(g, Icon::FileText, Rect(ix, cy + 3.0f, 14.0f, 14.0f), hasPath ? t.muted : t.faint);
            g.drawText(Rect(ix + 14.0f + 7.0f, cy, iw - 21.0f, m.sourceH), src, ts::SMALL,
                       hasPath ? t.text_soft : t.faint, HAlign::Left, VAlign::Middle, (unsigned)TextFlags::Ellipsis);
            cy += m.sourceH;
        }

        // Preview card for the parsed key
        if (m.hasPreview) {
            cy += 8.0f;
            Rect pc(ix, cy, iw, m.previewH);
            g.fillRound(pc, metrics::R_MD, t.input_bg);
            g.strokeRound(pc, metrics::R_MD, t.hairline, 1.0f);
            float px = ix + 12.0f, py = cy + 12.0f, pw = iw - 24.0f;
            float bx = px;
            if (!kc.importKeyType.empty())
                bx += widgets::drawBadge(g, bx, py, kc.importKeyType, BadgeTone::Accent, t) + 6.0f;
            widgets::drawBadge(g, bx, py, kc.importEncrypted ? "Passphrase required" : "No passphrase",
                               kc.importEncrypted ? BadgeTone::Info : BadgeTone::Neutral, t);
            py += 20.0f + 8.0f;
            g.drawText(Rect(px, py, pw, ts::LABEL.lh), "Fingerprint", ts::LABEL, t.text_soft, HAlign::Left,
                       VAlign::Middle);
            py += ts::LABEL.lh + 4.0f;
            g.drawText(Rect(px, py, pw, m.fpTextH + 1.0f), kc.importFingerprint, PUB_KEY_STYLE, t.text, HAlign::Left,
                       VAlign::Top, (unsigned)TextFlags::Wrap);
            py += m.fpTextH;
            if (!kc.importPublicKey.empty()) {
                py += 8.0f;
                g.drawText(Rect(px, py, pw, ts::LABEL.lh), "Public key", ts::LABEL, t.text_soft, HAlign::Left,
                           VAlign::Middle);
                py += ts::LABEL.lh + 4.0f;
                std::string pub = truncateToLines(g, kc.importPublicKey, PUB_KEY_STYLE, pw, 2);
                g.drawText(Rect(px, py, pw, m.pubTextH + 1.0f), pub, PUB_KEY_STYLE, t.text_soft, HAlign::Left,
                           VAlign::Top, (unsigned)TextFlags::Wrap);
            }
            cy += m.previewH;
        }

        // Candidate list from scanning ~/.ssh
        if (m.shownCandidates > 0) {
            cy += 8.0f;
            g.drawText(Rect(ix, cy, iw, ts::LABEL.lh), "Keys found in ~/.ssh", ts::LABEL, t.text_soft, HAlign::Left,
                       VAlign::Middle);
            cy += ts::LABEL.lh + 6.0f;
            for (int i = 0; i < m.shownCandidates; ++i) {
                if (i)
                    cy += 2.0f;
                const KeyImportCandidate& c = kc.importCandidates[(size_t)i];
                Rect row(ix, cy, iw, kCandidateRowH);
                std::string rid = "key-import-pick:" + std::to_string(i);
                bool sel = !kc.importPath.empty() && c.path == kc.importPath;
                bool hover = ui.isHot(rid), press = ui.isActive(rid);
                Color fill = Color::transparent();
                if (sel)
                    fill = press ? t.press : hover ? t.accent.withA(0.18f) : t.accent_soft;
                else
                    fill = press ? t.press : hover ? t.hover : Color::transparent();
                if (fill.a > 0)
                    g.fillRound(row, metrics::R_SM, fill);
                if (sel)
                    g.strokeRound(row, metrics::R_SM, t.accent_line, 1.0f);
                Rect tile(row.x + 8.0f, row.cy() - 13.0f, 26.0f, 26.0f);
                g.fillRound(tile, metrics::R_XS, sel ? t.panel : t.raised);
                g.strokeRound(tile, metrics::R_XS, t.hairline, 1.0f);
                drawIcon(g, Icon::Key, Rect(tile.cx() - 7.0f, tile.cy() - 7.0f, 14.0f, 14.0f),
                         sel ? t.accent_text : t.muted);
                float right = row.r() - 8.0f;
                if (c.already_imported) {
                    float bw = widgets::badgeWidth(g, "Imported");
                    widgets::drawBadge(g, right - bw, row.cy() - 10.0f, "Imported", BadgeTone::Neutral, t);
                    right -= bw + 6.0f;
                }
                if (c.encrypted) {
                    drawIcon(g, Icon::Lock, Rect(right - 13.0f, row.cy() - 6.5f, 13.0f, 13.0f), t.muted);
                    right -= 13.0f + 6.0f;
                }
                float tx = tile.r() + 8.0f;
                float tw = std::max(0.0f, right - tx);
                g.drawText(Rect(tx, row.y + 6.0f, tw, ts::SMALL_MEDIUM.lh), c.name, ts::SMALL_MEDIUM, t.text,
                           HAlign::Left, VAlign::Middle, (unsigned)TextFlags::Ellipsis);
                std::string meta = c.key_type + "  \xC2\xB7  " + c.fingerprint_sha256;
                g.drawText(Rect(tx, row.y + 6.0f + ts::SMALL_MEDIUM.lh + 2.0f, tw, ts::MONO_MICRO.lh), meta,
                           ts::MONO_MICRO, t.muted, HAlign::Left, VAlign::Middle, (unsigned)TextFlags::Ellipsis);
                ui.hit(rid, row);
                cy += kCandidateRowH;
            }
            int totalCand = (int)kc.importCandidates.size();
            if (totalCand > m.shownCandidates) {
                cy += 6.0f;
                std::string more = "+" + std::to_string(totalCand - m.shownCandidates) + " more keys in ~/.ssh";
                g.drawText(Rect(ix, cy, iw, ts::SMALL.lh), more, ts::SMALL, t.muted, HAlign::Left, VAlign::Middle);
                cy += ts::SMALL.lh;
            }
        }

        cy += 12.0f;
        drawNameField();
        drawPassField();
    }

    // Actions (right aligned)
    {
        const char* label = m.generating ? "Generate key" : "Import key";
        Icon icon = m.generating ? Icon::Plus : Icon::Key;
        float submitW = widgets::btnWidth(ui, label, true, true);
        float cancelW = widgets::btnWidth(ui, "Cancel", true, false);
        float sx = ix + iw - submitW;
        float cx = sx - 8.0f - cancelW;
        widgets::btn(ui, "key-form:cancel", Rect(cx, cy, cancelW, 28.0f), "Cancel", BtnKind::Ghost, t, true);
        widgets::btn(ui, "keychain:submit-form", Rect(sx, cy, submitW, 28.0f), label, BtnKind::Primary, t, true, true,
                     icon, 14.0f);
    }
}

// Drops the in-progress form (generate or import) while keeping the selected key.
void resetKeyForm(KeychainState& kc) {
    kc.form = KeyForm::None;
    kc.scanning = false;
    kc.name.clear();
    kc.passphrase.clear();
    kc.keyText.clear();
    kc.importPath.clear();
    kc.importCandidates.clear();
    kc.importKeyType.clear();
    kc.importFingerprint.clear();
    kc.importPublicKey.clear();
    kc.importEncrypted = false;
    kc.nameError.clear();
    kc.actionError.clear();
}

void clearImportPreview(KeychainState& kc) {
    kc.importKeyType.clear();
    kc.importFingerprint.clear();
    kc.importPublicKey.clear();
    kc.importEncrypted = false;
}

// Fills the import form from a scanned candidate. The candidate carries type/fingerprint; the file
// is read once more for the public-key preview (a missing file leaves the candidate data intact
// and is reported when the user tries to import).
bool applyImportCandidate(App& app, int idx) {
    KeychainState& kc = app.keychain;
    if (idx < 0 || (size_t)idx >= kc.importCandidates.size())
        return false;
    const KeyImportCandidate c = kc.importCandidates[(size_t)idx];
    kc.importPath = c.path;
    kc.name = c.name;
    kc.importKeyType = c.key_type;
    kc.importFingerprint = c.fingerprint_sha256;
    kc.importPublicKey.clear();
    kc.importEncrypted = c.encrypted;
    kc.actionError.clear();
    kc.nameError.clear();
    cppterm::ImportedKeyInfo info;
    std::string err;
    if (cppterm::readOpenSshPrivateKey(c.path, info, err)) {
        kc.importKeyType = info.key_type;
        kc.importFingerprint = info.fingerprint_sha256;
        kc.importPublicKey = info.public_key;
        kc.importEncrypted = info.encrypted;
    }
    return true;
}

void importKeySubmit(App& app, KeychainState& kc) {
    if (kc.importPath.empty()) {
        kc.actionError = "Choose a private key file, or scan your .ssh folder.";
        return;
    }
    cppterm::ImportedKeyInfo info;
    std::string err;
    if (!cppterm::readOpenSshPrivateKey(kc.importPath, info, err)) {
        kc.actionError = err.empty() ? "Could not read that private key file." : err;
        return;
    }
    if (info.encrypted && kc.passphrase.empty()) {
        kc.actionError = "Enter the passphrase for this encrypted key.";
        return;
    }
    std::string name = trim(kc.name);
    if (name.empty())
        name = fileStem(kc.importPath);
    if (name.empty()) {
        kc.nameError = "Give this key a name.";
        return;
    }
    for (const auto& k : app.data.keys) {
        if (equalsIgnoreCase(k.name, name)) {
            kc.nameError = "A key with this name already exists.";
            return;
        }
    }
    for (const auto& k : app.data.keys) {
        if (k.fingerprint_sha256 == info.fingerprint_sha256) {
            kc.actionError = "This key is already in your keychain.";
            return;
        }
    }
    kc.nameError.clear();
    kc.actionError.clear();
    int64_t stamp = nowMillis();
    SshKey key;
    key.id = newUuid();
    key.name = name;
    key.key_type = info.key_type;
    key.fingerprint_sha256 = info.fingerprint_sha256;
    key.public_key = info.public_key;
    key.has_passphrase = info.encrypted;
    key.created_at = stamp;
    key.updated_at = stamp;
    app.data.keys.push_back(key);

    kc.selected = key.id;
    kc.confirmRemove = false;
    resetKeyForm(kc);
    app.addToast(ToastKind::Success, "Key imported");
}

void keychainSubmitForm(App& app) {
    KeychainState& kc = app.keychain;
    if (kc.form == KeyForm::Import) {
        importKeySubmit(app, kc);
        return;
    }
    if (kc.form != KeyForm::Generate)
        return;
    std::string name = trim(kc.name);
    if (name.empty()) {
        kc.nameError = "Give this key a name.";
        return;
    }
    for (const auto& k : app.data.keys) {
        if (equalsIgnoreCase(k.name, name)) {
            kc.nameError = "A key with this name already exists.";
            return;
        }
    }
    kc.nameError.clear();
    kc.actionError.clear();

    int64_t stamp = nowMillis();
    std::string fp = synthFingerprint("gen|" + name + "|" + std::to_string(stamp));
    SshKey key;
    key.id = newUuid();
    key.name = name;
    key.key_type = "ssh-ed25519";
    key.fingerprint_sha256 = fp;
    key.public_key = synthPublicKey("ssh-ed25519", fp, name + "@cppterm");
    key.has_passphrase = !kc.passphrase.empty();
    key.created_at = stamp;
    key.updated_at = stamp;
    app.data.keys.push_back(key);

    kc.selected = key.id;
    kc.confirmRemove = false;
    resetKeyForm(kc);
    app.addToast(ToastKind::Success, "Key generated");
}

void paintKeychainImpl(App& app, Ui& ui, const Palette& t, float w, float h) {
    Gfx& g = *ui.g;
    Rect full(0, 0, w, h);
    widgets::scrim(g, full, t);
    ui.hit("overlay:scrim", full);

    float dw = std::min(880.0f, w - 40.0f);
    float dh = std::min(600.0f, h - 40.0f);
    if (dw < 320.0f || dh < 200.0f) {
        ui.hit("keychain:dialog", full);
        return;
    }
    Rect dlg((w - dw) * 0.5f, (h - dh) * 0.5f, dw, dh);

    widgets::dialogBox(g, dlg, t);
    ui.hit("keychain:dialog", dlg);
    float headerBottom = widgets::dialogHeader(
        ui, dlg, "Keychain", "SSH keys sealed in your vault. Only public halves and fingerprints are shown.", t);
    float bodyY = headerBottom + 1.0f;
    float bodyH = dlg.b() - bodyY;
    const float leftW = 266.0f;
    KeychainState& kc = app.keychain;

    // ---------------- Left column ----------------
    Rect left(dlg.x, bodyY, leftW, bodyH);
    fillRoundLeft(g, left, metrics::R_XL, t.bg);
    g.fillRect(Rect(left.r() - 1.0f, bodyY, 1.0f, bodyH), t.hairline_soft);

    const float toolbarH = 48.0f;
    {
        float bx = left.x + 12.0f, by = bodyY + 10.0f;
        float gw = widgets::btnWidth(ui, "Generate", true, true);
        widgets::btn(ui, "key-form:generate", Rect(bx, by, gw, 28.0f), "Generate", BtnKind::Primary, t, true, true,
                     Icon::Plus, 14.0f);
        bx += gw + 6.0f;
        float iw = widgets::btnWidth(ui, "Import key", true, true);
        widgets::btn(ui, "key-form:import", Rect(bx, by, iw, 28.0f), "Import key", BtnKind::Subtle, t, true, true,
                     Icon::Download, 14.0f);
        g.fillRect(Rect(left.x, bodyY + toolbarH - 1.0f, leftW - 1.0f, 1.0f), t.hairline_soft);
    }

    Rect listVp(left.x, bodyY + toolbarH, leftW - 1.0f, bodyH - toolbarH);
    if (app.data.keys.empty()) {
        float tw = listVp.w - 24.0f;
        float y = listVp.y + 24.0f;
        g.drawText(Rect(listVp.x + 12.0f, y, tw, ts::SMALL_MEDIUM.lh), "No keys yet", ts::SMALL_MEDIUM, t.text_soft,
                   HAlign::Center, VAlign::Middle);
        y += ts::SMALL_MEDIUM.lh + 6.0f;
        std::string sub = "Generate or import a key to use it for hosts.";
        float sh = wrapH(g, sub, ts::SMALL, tw);
        g.drawText(Rect(listVp.x + 12.0f, y, tw, sh + 1.0f), sub, ts::SMALL, t.muted, HAlign::Center, VAlign::Top,
                   (unsigned)TextFlags::Wrap);
    } else {
        const float pad = 8.0f, gap = 2.0f, rowH = 53.0f;
        size_t n = app.data.keys.size();
        float contentH = pad * 2.0f + (float)n * rowH + (float)(n - 1) * gap;
        float off = ui.scrollBegin("keychain-list", listVp, contentH);
        float rowW = listVp.w - pad * 2.0f;
        float rowY = listVp.y + pad - off;
        for (size_t i = 0; i < n; ++i) {
            const SshKey& key = app.data.keys[i];
            Rect row(listVp.x + pad, rowY, rowW, rowH);
            if (row.b() > listVp.y && row.y < listVp.b()) {
                bool selected = kc.selected && *kc.selected == key.id;
                std::string rowId = "key-select:" + key.id;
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
                Rect tile(row.x + 9.0f, row.y + (rowH - 30.0f) * 0.5f, 30.0f, 30.0f);
                g.fillRound(tile, metrics::R_SM, t.panel);
                g.strokeRound(tile, metrics::R_SM, t.hairline, 1.0f);
                drawIcon(g, Icon::Key, Rect(tile.cx() - 7.5f, tile.cy() - 7.5f, 15.0f, 15.0f),
                         selected ? t.accent_text : t.muted);
                float tx = tile.r() + 9.0f, tw = row.r() - 9.0f - tx;
                g.drawText(Rect(tx, row.y + 8.0f, tw, ts::BODY_MEDIUM.lh), key.name, ts::BODY_MEDIUM, t.text,
                           HAlign::Left, VAlign::Middle, (unsigned)TextFlags::Ellipsis);
                float metaY = row.y + 8.0f + ts::BODY_MEDIUM.lh + 2.0f;
                float kw = std::min(g.textWidth(key.key_type, ts::MONO_MICRO), tw);
                g.drawText(Rect(tx, metaY, tw, ts::MONO_MICRO.lh), key.key_type, ts::MONO_MICRO, t.muted, HAlign::Left,
                           VAlign::Middle, (unsigned)TextFlags::Ellipsis);
                if (key.has_passphrase && kw + 5.0f + 11.0f <= tw) {
                    drawIcon(g, Icon::Lock,
                             Rect(tx + kw + 5.0f, metaY + (ts::MONO_MICRO.lh - 11.0f) * 0.5f, 11.0f, 11.0f), t.muted);
                }
                hitClipped(ui, rowId, row, listVp);
            }
            rowY += rowH + gap;
        }
        ui.scrollEnd();
    }

    // ---------------- Right column ----------------
    Rect rightVp(left.r(), bodyY, dlg.w - leftW, bodyH);
    float cw = rightVp.w - 40.0f;
    int kidx = -1;
    if (kc.selected)
        kidx = app.keyIndex(*kc.selected);

    if (kidx < 0) {
        // Empty detail (optionally with the Generate / Import form so a fresh vault can add keys).
        bool hasForm = kc.form != KeyForm::None;
        float formW = std::min(cw, 440.0f);
        KeyFormLayout fm;
        if (hasForm)
            fm = layoutKeyForm(g, ui, app, formW);
        float actionErrH = kc.actionError.empty() ? 0.0f : widgets::noteHeight(g, formW, "", kc.actionError, t);
        std::string sub = "Generate an Ed25519 key or import one to get started.";
        float subW = std::min(cw, 380.0f);
        float subH = wrapH(g, sub, ts::SMALL, subW);
        float errGap = hasForm ? 10.0f : 14.0f;
        float stackH = 26.0f + 8.0f + ts::BODY_MEDIUM.lh + 8.0f + subH;
        if (hasForm)
            stackH += 24.0f + fm.h;
        if (!kc.actionError.empty())
            stackH += errGap + actionErrH;
        float contentH = std::max(rightVp.h, stackH + 32.0f);
        size_t rightHitsStart = ui.hits.size();
        float off = ui.scrollBegin("keychain-empty", rightVp, contentH);
        float y = rightVp.y - off + (contentH - stackH) * 0.5f;
        float midX = rightVp.x + rightVp.w * 0.5f;
        drawIcon(g, Icon::Key, Rect(midX - 13.0f, y, 26.0f, 26.0f), t.muted);
        y += 26.0f + 8.0f;
        g.drawText(Rect(rightVp.x + 24.0f, y, rightVp.w - 48.0f, ts::BODY_MEDIUM.lh), "No keys yet", ts::BODY_MEDIUM,
                   t.text_soft, HAlign::Center, VAlign::Middle);
        y += ts::BODY_MEDIUM.lh + 8.0f;
        g.drawText(Rect(midX - subW * 0.5f, y, subW, subH + 1.0f), sub, ts::SMALL, t.muted, HAlign::Center, VAlign::Top,
                   (unsigned)TextFlags::Wrap);
        y += subH;
        if (hasForm) {
            y += 24.0f;
            drawKeyForm(ui, app, t, midX - formW * 0.5f, y, formW, fm);
            y += fm.h;
        }
        if (!kc.actionError.empty()) {
            y += errGap;
            widgets::note(ui, midX - formW * 0.5f, y, formW, NoteTone::Danger, Icon::Warning, "", kc.actionError, t);
        }
        ui.scrollEnd();
        clipScrollHits(ui, rightHitsStart, rightVp);
    } else {
        const SshKey& key = app.data.keys[(size_t)kidx];
        const float gap = 14.0f;
        bool hasForm = kc.form != KeyForm::None;
        KeyFormLayout fm;
        if (hasForm)
            fm = layoutKeyForm(g, ui, app, cw);
        float actionErrH = kc.actionError.empty() ? 0.0f : widgets::noteHeight(g, cw, "", kc.actionError, t);

        // Fingerprint block.
        const float copyBtn = 28.0f;
        float fpTextW = cw - 8.0f - copyBtn;
        float fpTextH = wrapH(g, key.fingerprint_sha256, ts::MONO, fpTextW);
        float fpRowH = std::max(fpTextH, copyBtn);
        float fpH = ts::LABEL.lh + 5.0f + fpRowH;
        // Public key block.
        float pubTextW = cw - 24.0f;
        float pubTextH = wrapH(g, key.public_key, PUB_KEY_STYLE, pubTextW);
        float pubCardH = 12.0f + pubTextH + 10.0f + 28.0f + 12.0f;
        float pubH = ts::LABEL.lh + 6.0f + pubCardH;
        // Secrecy note.
        const std::string infoText =
            "Only the public half is shown here. Private material never leaves the vault and is never written to logs.";
        float infoH = widgets::noteHeight(g, cw, "", infoText, t);
        // Remove row / confirm bar.
        const float removeRowH = 28.0f, confirmBarH = 48.0f;
        float removeH = kc.confirmRemove ? confirmBarH : removeRowH;

        float contentH = 16.0f + 46.0f;
        if (hasForm)
            contentH += gap + fm.h;
        if (actionErrH > 0.0f)
            contentH += gap + actionErrH;
        contentH += gap + fpH + gap + pubH + gap + infoH + gap + removeH + 16.0f;

        size_t rightHitsStart = ui.hits.size();
        float off = ui.scrollBegin("keychain-detail", rightVp, contentH);
        float x = rightVp.x + 20.0f;
        float y = rightVp.y - off + 16.0f;

        // Header: name + badges.
        g.drawText(Rect(x, y, cw, ts::H2.lh), key.name, ts::H2, t.text, HAlign::Left, VAlign::Middle,
                   (unsigned)TextFlags::Ellipsis);
        float bx = x;
        float badgeY = y + ts::H2.lh + 6.0f;
        bx += widgets::drawBadge(g, bx, badgeY, key.key_type, BadgeTone::Accent, t) + 6.0f;
        widgets::drawBadge(g, bx, badgeY, key.has_passphrase ? "Passphrase protected" : "No passphrase",
                           BadgeTone::Neutral, t);
        y += 46.0f;

        if (hasForm) {
            y += gap;
            drawKeyForm(ui, app, t, x, y, cw, fm);
            y += fm.h;
        }
        if (actionErrH > 0.0f) {
            y += gap;
            widgets::note(ui, x, y, cw, NoteTone::Danger, Icon::Warning, "", kc.actionError, t);
            y += actionErrH;
        }

        // SHA256 fingerprint.
        y += gap;
        g.drawText(Rect(x, y, cw, ts::LABEL.lh), "SHA256 fingerprint", ts::LABEL, t.text_soft, HAlign::Left,
                   VAlign::Middle);
        y += ts::LABEL.lh + 5.0f;
        g.drawText(Rect(x, y, fpTextW, fpTextH + 1.0f), key.fingerprint_sha256, ts::MONO, t.text, HAlign::Left,
                   VAlign::Top, (unsigned)TextFlags::Wrap);
        widgets::iconBtn(ui, "keychain:copy-fp",
                         Rect(x + cw - copyBtn, y + (fpRowH - copyBtn) * 0.5f, copyBtn, copyBtn), Icon::Copy,
                         IconBtnKind::Subtle, t, 14.0f);
        y += fpRowH;

        // Public key card.
        y += gap;
        g.drawText(Rect(x, y, cw, ts::LABEL.lh), "Public key", ts::LABEL, t.text_soft, HAlign::Left, VAlign::Middle);
        y += ts::LABEL.lh + 6.0f;
        {
            Rect card(x, y, cw, pubCardH);
            g.fillRound(card, metrics::R_MD, t.input_bg);
            g.strokeRound(card, metrics::R_MD, t.hairline, 1.0f);
            float ix = x + 12.0f, iy = y + 12.0f;
            g.drawText(Rect(ix, iy, pubTextW, pubTextH + 1.0f), key.public_key, PUB_KEY_STYLE, t.text_soft,
                       HAlign::Left, VAlign::Top, (unsigned)TextFlags::Wrap);
            float ry = iy + pubTextH + 10.0f;
            float cbw = widgets::btnWidth(ui, "Copy public key", true, true);
            widgets::btn(ui, "keychain:copy-pub", Rect(ix, ry, cbw, 28.0f), "Copy public key", BtnKind::Subtle, t, true,
                         true, Icon::Copy, 14.0f);
            std::string added = "Added " + formatDate(key.created_at);
            g.drawText(Rect(ix + cbw + 8.0f, ry, std::max(0.0f, cw - 24.0f - cbw - 8.0f), 28.0f), added, ts::SMALL,
                       t.muted, HAlign::Right, VAlign::Middle, (unsigned)TextFlags::Ellipsis);
            y += pubCardH;
        }

        // Secrecy note.
        y += gap;
        widgets::note(ui, x, y, cw, NoteTone::Info, Icon::ShieldCheck, "", infoText, t);
        y += infoH;

        // Remove row.
        y += gap;
        std::vector<std::string> usedBy = hostsUsingKey(app, key.id);
        if (kc.confirmRemove) {
            Rect bar(x, y, cw, confirmBarH);
            g.fillRound(bar, metrics::R_MD, t.danger_soft);
            g.strokeRound(bar, metrics::R_MD, t.danger.withA(0.36f), 1.0f);
            float rmW = widgets::btnWidth(ui, "Remove", true, true);
            float cnW = widgets::btnWidth(ui, "Cancel", true, false);
            float ry = y + (confirmBarH - 28.0f) * 0.5f;
            float rmX = x + cw - 10.0f - rmW;
            float cnX = rmX - 8.0f - cnW;
            float tx = x + 10.0f, tw = std::max(0.0f, cnX - 8.0f - tx);
            g.drawText(Rect(tx, ry, tw, 28.0f), "Remove this key from the vault?", ts::SMALL_MEDIUM, t.danger_text,
                       HAlign::Left, VAlign::Middle, (unsigned)TextFlags::Ellipsis);
            widgets::btn(ui, "keychain:remove-cancel", Rect(cnX, ry, cnW, 28.0f), "Cancel", BtnKind::Ghost, t, true);
            widgets::btn(ui, "keychain:remove-confirm", Rect(rmX, ry, rmW, 28.0f), "Remove", BtnKind::Danger, t, true,
                         true, Icon::Trash, 14.0f);
        } else {
            float rw = widgets::btnWidth(ui, "Remove key", true, true);
            widgets::btn(ui, "keychain:remove-ask", Rect(x, y, rw, 28.0f), "Remove key", BtnKind::SoftDanger, t, true,
                         true, Icon::Trash, 14.0f);
            std::string used =
                "Used by " + std::to_string(usedBy.size()) + (usedBy.size() == 1 ? " host user" : " host users");
            g.drawText(Rect(x + rw + 8.0f, y, std::max(0.0f, cw - rw - 8.0f), 28.0f), used, ts::SMALL, t.muted,
                       HAlign::Right, VAlign::Middle, (unsigned)TextFlags::Ellipsis);
        }
        ui.scrollEnd();
        clipScrollHits(ui, rightHitsStart, rightVp);
    }

    // Re-stroke the dialog outline over the column fills.
    g.strokeRound(dlg, metrics::R_XL, t.overlay_border, 1.0f);
}

// ============================ Known hosts ============================

void paintKnownHostsImpl(App& app, Ui& ui, const Palette& t, float w, float h) {
    Gfx& g = *ui.g;
    Rect full(0, 0, w, h);
    widgets::scrim(g, full, t);
    ui.hit("overlay:scrim", full);

    float dw = std::min(900.0f, w - 40.0f);
    float dh = std::min(580.0f, h - 40.0f);
    if (dw < 320.0f || dh < 200.0f) {
        ui.hit("known:dialog", full);
        return;
    }
    Rect dlg((w - dw) * 0.5f, (h - dh) * 0.5f, dw, dh);

    widgets::dialogBox(g, dlg, t);
    ui.hit("known:dialog", dlg);
    float headerBottom =
        widgets::dialogHeader(ui, dlg, "Known hosts",
                              "Servers you trust. A new server is confirmed before connecting (trust on first use); a "
                              "changed key blocks the session until you replace it deliberately.",
                              t);
    float bodyY = headerBottom + 1.0f;

    const KnownHost* deleting = nullptr;
    if (app.knownState.del) {
        int di = app.knownIndex(*app.knownState.del);
        if (di >= 0)
            deleting = &app.data.known_hosts[(size_t)di];
    }

    // ---- Footer metrics (computed first so the table viewport can flex) ----
    const std::string footText =
        "CppTerm checks every host key before it sends credentials. Mismatches block the session.";
    float doneW = widgets::btnWidth(ui, "Done", true, false);
    float footTextX = dlg.x + 20.0f + 15.0f + 8.0f;
    float footTextW = std::max(60.0f, dlg.x + dw - 20.0f - doneW - 10.0f - footTextX);
    float footTextH = wrapH(g, footText, ts::SMALL, footTextW);
    float normalFooterH = 1.0f + 12.0f + std::max(28.0f, footTextH) + 12.0f;

    std::string delTitle, delSub = "The next connection to this server will ask you to trust its key again.";
    float delCancelW = 0.0f, delRemoveW = 0.0f, delTextW = 0.0f, delSubH = 0.0f, delTextH = 0.0f, delInnerH = 28.0f;
    float confirmFooterH = 0.0f;
    if (deleting) {
        delTitle = "Remove the trusted key for " + deleting->hostname + ":" + std::to_string(deleting->port) + "?";
        delCancelW = widgets::btnWidth(ui, "Cancel", true, false);
        delRemoveW = widgets::btnWidth(ui, "Remove key", true, true);
        delTextW = std::max(80.0f, dw - 40.0f - delCancelW - 10.0f - delRemoveW - 10.0f);
        delSubH = wrapH(g, delSub, ts::SMALL, delTextW);
        delTextH = ts::SMALL_MEDIUM.lh + 1.0f + delSubH;
        delInnerH = std::max(delTextH, 28.0f);
        confirmFooterH = 1.0f + 12.0f + delInnerH + 12.0f;
    }
    float footerH = deleting ? confirmFooterH : normalFooterH;
    float footerY = dlg.b() - footerH;

    // ---- Body ----
    if (app.data.known_hosts.empty()) {
        std::string sub =
            "The next time you connect to a new server, CppTerm asks you to verify its fingerprint first.";
        float subW = std::min(420.0f, dw - 48.0f);
        float subH = wrapH(g, sub, ts::SMALL, subW);
        float total = 48.0f + 8.0f + ts::BODY_MEDIUM.lh + 8.0f + subH;
        float midH = footerY - bodyY;
        float y = bodyY + std::max(12.0f, (midH - total) * 0.5f);
        float midX = dlg.x + dw * 0.5f;
        Rect tile(midX - 24.0f, y, 48.0f, 48.0f);
        g.fillRound(tile, metrics::R_LG, t.raised);
        g.strokeRound(tile, metrics::R_LG, t.hairline, 1.0f);
        drawIcon(g, Icon::ShieldCheck, Rect(tile.cx() - 12.0f, tile.cy() - 12.0f, 24.0f, 24.0f), t.muted);
        y += 48.0f + 8.0f;
        g.drawText(Rect(dlg.x + 24.0f, y, dw - 48.0f, ts::BODY_MEDIUM.lh), "No trusted host keys yet", ts::BODY_MEDIUM,
                   t.text_soft, HAlign::Center, VAlign::Middle);
        y += ts::BODY_MEDIUM.lh + 8.0f;
        g.drawText(Rect(midX - subW * 0.5f, y, subW, subH + 1.0f), sub, ts::SMALL, t.muted, HAlign::Center, VAlign::Top,
                   (unsigned)TextFlags::Wrap);
    } else {
        const float padX = 20.0f, colGap = 10.0f;
        const float wKey = 150.0f, wFp = 268.0f, wAdded = 94.0f, wDel = 28.0f;
        const float headH = 32.0f, rowH = 48.0f;
        float hostW = std::max(60.0f, dw - padX * 2.0f - (wKey + wFp + wAdded + wDel + colGap * 4.0f));
        float xHost = dlg.x + padX;
        float xKey = xHost + hostW + colGap;
        float xFp = xKey + wKey + colGap;
        float xAdded = xFp + wFp + colGap;
        float xDel = xAdded + wAdded + colGap;

        // Header row.
        Rect head(dlg.x, bodyY, dw, headH);
        g.fillRect(Rect(head.x, head.b() - 1.0f, head.w, 1.0f), t.hairline_soft);
        g.drawText(Rect(xHost, head.y, hostW, headH), "Host", ts::LABEL, t.muted, HAlign::Left, VAlign::Middle);
        g.drawText(Rect(xKey, head.y, wKey, headH), "Key type", ts::LABEL, t.muted, HAlign::Left, VAlign::Middle);
        g.drawText(Rect(xFp, head.y, wFp, headH), "SHA256 fingerprint", ts::LABEL, t.muted, HAlign::Left,
                   VAlign::Middle);
        g.drawText(Rect(xAdded, head.y, wAdded, headH), "Added", ts::LABEL, t.muted, HAlign::Left, VAlign::Middle);

        // Rows.
        Rect vp(dlg.x, head.b(), dw, std::max(0.0f, footerY - head.b()));
        size_t n = app.data.known_hosts.size();
        float contentH = (float)n * rowH;
        float off = ui.scrollBegin("known-scroll", vp, contentH);
        float ry = vp.y - off;
        for (size_t i = 0; i < n; ++i) {
            const KnownHost& k = app.data.known_hosts[i];
            Rect row(dlg.x, ry, dw, rowH);
            if (row.b() > vp.y && row.y < vp.b()) {
                bool hover = ui.mx >= row.x && ui.mx < row.r() && ui.my >= std::max(row.y, vp.y) &&
                             ui.my < std::min(row.b(), vp.b());
                if (hover)
                    g.fillRect(row, t.hover);
                g.fillRect(Rect(row.x, row.b() - 1.0f, row.w, 1.0f), t.hairline_soft);
                float cellH = ts::BODY_MEDIUM.lh + 1.0f + ts::MONO_MICRO.lh;
                float hy = row.y + (rowH - cellH) * 0.5f;
                g.drawText(Rect(xHost, hy, hostW, ts::BODY_MEDIUM.lh), k.hostname, ts::BODY_MEDIUM, t.text,
                           HAlign::Left, VAlign::Middle, (unsigned)TextFlags::Ellipsis);
                g.drawText(Rect(xHost, hy + ts::BODY_MEDIUM.lh + 1.0f, hostW, ts::MONO_MICRO.lh),
                           "port " + std::to_string(k.port), ts::MONO_MICRO, t.muted, HAlign::Left, VAlign::Middle);
                g.drawText(Rect(xKey, row.y, wKey, rowH), k.key_type, ts::MONO_MICRO, t.text_soft, HAlign::Left,
                           VAlign::Middle, (unsigned)TextFlags::Ellipsis);
                std::string fp = ellipsizeMiddle(g, k.fingerprint_sha256, ts::MONO_MICRO, wFp);
                g.drawText(Rect(xFp, row.y, wFp, rowH), fp, ts::MONO_MICRO, t.muted, HAlign::Left, VAlign::Middle,
                           (unsigned)TextFlags::Ellipsis);
                g.drawText(Rect(xAdded, row.y, wAdded, rowH), formatDate(k.added_at), ts::SMALL, t.muted, HAlign::Left,
                           VAlign::Middle, (unsigned)TextFlags::Ellipsis);
                widgets::iconBtn(ui, "known-del-ask:" + k.id, Rect(xDel, row.y + (rowH - 28.0f) * 0.5f, 28.0f, 28.0f),
                                 Icon::Trash, IconBtnKind::DangerGhost, t, 14.0f);
            }
            ry += rowH;
        }
        ui.scrollEnd();
    }

    // ---- Footer ----
    if (deleting) {
        Rect fr(dlg.x, footerY, dw, footerH);
        fillRoundBottom(g, Rect(fr.x, fr.y + 1.0f, fr.w, fr.h - 1.0f), metrics::R_XL, t.danger_soft);
        g.fillRect(Rect(fr.x, fr.y, fr.w, 1.0f), t.danger.withA(0.36f));
        float innerY = fr.y + 1.0f + 12.0f;
        float by = innerY + (delInnerH - 28.0f) * 0.5f;
        float ty = innerY + (delInnerH - delTextH) * 0.5f;
        float tx = dlg.x + 20.0f;
        g.drawText(Rect(tx, ty, delTextW, ts::SMALL_MEDIUM.lh), delTitle, ts::SMALL_MEDIUM, t.danger_text, HAlign::Left,
                   VAlign::Middle, (unsigned)TextFlags::Ellipsis);
        g.drawText(Rect(tx, ty + ts::SMALL_MEDIUM.lh + 1.0f, delTextW, delSubH + 1.0f), delSub, ts::SMALL, t.text_soft,
                   HAlign::Left, VAlign::Top, (unsigned)TextFlags::Wrap);
        float rx = dlg.x + dw - 20.0f - delRemoveW;
        widgets::btn(ui, "known-del-confirm", Rect(rx, by, delRemoveW, 28.0f), "Remove key", BtnKind::Danger, t, true,
                     true, Icon::Trash, 14.0f);
        widgets::btn(ui, "known-del-cancel", Rect(rx - 10.0f - delCancelW, by, delCancelW, 28.0f), "Cancel",
                     BtnKind::Ghost, t, true);
    } else {
        g.fillRect(Rect(dlg.x, footerY, dw, 1.0f), t.hairline_soft);
        float innerY = footerY + 1.0f + 12.0f;
        float innerH = std::max(28.0f, footTextH);
        float iconX = dlg.x + 20.0f;
        drawIcon(g, Icon::ShieldCheck, Rect(iconX, innerY + (innerH - 15.0f) * 0.5f, 15.0f, 15.0f), t.muted);
        g.drawText(Rect(footTextX, innerY, footTextW, innerH), footText, ts::SMALL, t.muted, HAlign::Left,
                   VAlign::Middle, (unsigned)TextFlags::Wrap);
        widgets::btn(ui, "overlay:close", Rect(dlg.x + dw - 20.0f - doneW, innerY, doneW, 28.0f), "Done",
                     BtnKind::Secondary, t, true);
    }

    g.strokeRound(dlg, metrics::R_XL, t.overlay_border, 1.0f);
}

}  // namespace

// ============================ Entry points ============================

void paintKeychain(App& app, Ui& ui, const Palette& t, float w, float h) {
    paintKeychainImpl(app, ui, t, w, h);
}

void paintKnownHosts(App& app, Ui& ui, const Palette& t, float w, float h) {
    paintKnownHostsImpl(app, ui, t, w, h);
}

bool App::pollKeyImportScan() {
    if (!keyImportScan)
        return false;
    if (!keychain.scanning) {
        keyImportScan.reset();
        return false;
    }
    std::vector<KeyImportCandidate> candidates;
    std::string error;
    {
        std::lock_guard<std::mutex> lk(keyImportScan->mutex);
        if (!keyImportScan->done)
            return false;
        candidates = std::move(keyImportScan->candidates);
        error = std::move(keyImportScan->error);
    }
    keyImportScan.reset();
    keychain.scanning = false;
    if (keychain.form != KeyForm::Import)
        return true;
    keychain.importCandidates = std::move(candidates);
    keychain.actionError = std::move(error);
    if (keychain.importCandidates.size() == 1)
        applyImportCandidate(*this, 0);
    return true;
}

bool cmdKeychain(App& app, const std::string& id) {
    KeychainState& kc = app.keychain;
    if (id == "keychain:dialog")
        return true;

    if (id == "key-form:generate" || id == "key-form:import") {
        app.keyImportScan.reset();
        resetKeyForm(kc);
        kc.form = id == "key-form:generate" ? KeyForm::Generate : KeyForm::Import;
        kc.confirmRemove = false;
        return true;
    }
    if (id == "key-form:pick-file") {
        app.keyImportScan.reset();
        kc.scanning = false;
        std::string path;
        if (app.nativeDialogs)
            path = platform::chooseOpenFile("Choose private key", {{"All files", "*.*"}});
        else if (!kc.importPath.empty())
            path = kc.importPath;  // headless seam: point importPath at the key file and press the button
        if (path.empty())
            return true;
        kc.importPath = path;
        cppterm::ImportedKeyInfo info;
        std::string err;
        if (cppterm::readOpenSshPrivateKey(path, info, err)) {
            kc.importKeyType = info.key_type;
            kc.importFingerprint = info.fingerprint_sha256;
            kc.importPublicKey = info.public_key;
            kc.importEncrypted = info.encrypted;
            kc.name = fileStem(path);
            kc.nameError.clear();
            kc.actionError.clear();
        } else {
            clearImportPreview(kc);
            kc.actionError = err.empty() ? "Could not read that private key file." : err;
        }
        return true;
    }
    if (id == "key-form:scan-ssh") {
        if (kc.scanning)
            return true;
        // Reading and parsing every key in ~/.ssh can block on slow or network-mounted home
        // directories, so run the scan on a worker thread and publish the result on the UI tick.
        std::string dir = platform::homeDir();
        std::string sep = platform::pathSeparator();
        if (!dir.empty() && dir.back() != '\\' && dir.back() != '/')
            dir += sep;
        dir += ".ssh";
        std::vector<std::string> existing;
        existing.reserve(app.data.keys.size());
        for (const auto& k : app.data.keys)
            existing.push_back(k.fingerprint_sha256);
        kc.importCandidates.clear();
        kc.importPath.clear();
        clearImportPreview(kc);
        kc.nameError.clear();
        kc.actionError.clear();
        kc.scanning = true;
        auto scan = std::make_shared<KeyImportScanState>();
        app.keyImportScan = scan;
        std::thread([scan, dir, existing = std::move(existing)]() {
            std::vector<cppterm::KeyFileCandidate> found = cppterm::scanSshDirectory(dir, existing);
            std::vector<KeyImportCandidate> candidates;
            candidates.reserve(found.size());
            for (const auto& c : found) {
                KeyImportCandidate cand;
                cand.path = c.path;
                cand.name = c.name;
                cand.key_type = c.key_type;
                cand.fingerprint_sha256 = c.fingerprint_sha256;
                cand.encrypted = c.encrypted;
                cand.already_imported = c.already_imported;
                candidates.push_back(std::move(cand));
            }
            std::string error = candidates.empty() ? "No OpenSSH private keys found in ~/.ssh." : "";
            std::lock_guard<std::mutex> lk(scan->mutex);
            scan->candidates = std::move(candidates);
            scan->error = std::move(error);
            scan->done = true;
        }).detach();
        return true;
    }
    if (id.rfind("key-import-pick:", 0) == 0) {
        auto idx = parseIndex(id.substr(std::string("key-import-pick:").size()));
        if (idx)
            applyImportCandidate(app, *idx);
        return true;
    }
    if (id == "key-form:cancel") {
        app.keyImportScan.reset();
        resetKeyForm(kc);
        return true;
    }
    if (id == "keychain:submit-form" || id == "submit:keychain:name" || id == "submit:keychain:passphrase") {
        if (kc.form != KeyForm::None)
            keychainSubmitForm(app);
        return true;
    }
    if (id.rfind("key-select:", 0) == 0) {
        std::string keyId = id.substr(std::string("key-select:").size());
        if (app.keyIndex(keyId) >= 0) {
            app.keyImportScan.reset();
            resetKeyForm(kc);
            kc.selected = keyId;
            kc.confirmRemove = false;
        }
        return true;
    }
    if (id == "keychain:copy-fp") {
        if (kc.selected) {
            int i = app.keyIndex(*kc.selected);
            if (i >= 0) {
                clipWrite(app.data.keys[(size_t)i].fingerprint_sha256);
                app.addToast(ToastKind::Success, "Fingerprint copied");
            }
        }
        return true;
    }
    if (id == "keychain:copy-pub" || id == "keychain:copy-public") {
        if (kc.selected) {
            int i = app.keyIndex(*kc.selected);
            if (i >= 0) {
                clipWrite(app.data.keys[(size_t)i].public_key);
                app.addToast(ToastKind::Success, "Public key copied");
            }
        }
        return true;
    }
    if (id == "keychain:remove-ask") {
        if (!kc.selected)
            return true;
        int i = app.keyIndex(*kc.selected);
        if (i < 0)
            return true;
        const SshKey& key = app.data.keys[(size_t)i];
        std::vector<std::string> labels = hostsUsingKey(app, key.id);
        if (!labels.empty()) {
            kc.confirmRemove = false;
            app.addToast(ToastKind::Danger, usedByMessage(key.name, labels));
        } else {
            kc.confirmRemove = true;
            kc.actionError.clear();
        }
        return true;
    }
    if (id == "keychain:remove-cancel") {
        kc.confirmRemove = false;
        return true;
    }
    if (id == "keychain:remove-confirm") {
        if (!kc.selected) {
            kc.confirmRemove = false;
            return true;
        }
        int i = app.keyIndex(*kc.selected);
        if (i < 0) {
            kc.confirmRemove = false;
            return true;
        }
        const SshKey& key = app.data.keys[(size_t)i];
        std::vector<std::string> labels = hostsUsingKey(app, key.id);
        if (!labels.empty()) {
            kc.confirmRemove = false;
            app.addToast(ToastKind::Danger, usedByMessage(key.name, labels));
            return true;
        }
        app.data.keys.erase(app.data.keys.begin() + i);
        kc.confirmRemove = false;
        resetKeyForm(kc);
        if (app.data.keys.empty())
            kc.selected.reset();
        else
            kc.selected = app.data.keys[(size_t)std::min(i, (int)app.data.keys.size() - 1)].id;
        app.addToast(ToastKind::Success, "Key removed");
        return true;
    }
    return false;
}

bool cmdKnownHosts(App& app, const std::string& id) {
    if (id == "known:dialog")
        return true;
    if (id.rfind("known-del-ask:", 0) == 0) {
        std::string kid = id.substr(std::string("known-del-ask:").size());
        if (app.knownIndex(kid) >= 0)
            app.knownState.del = kid;
        return true;
    }
    if (id == "known-del-cancel") {
        app.knownState.del.reset();
        return true;
    }
    if (id == "known-del-confirm") {
        if (app.knownState.del) {
            int i = app.knownIndex(*app.knownState.del);
            app.knownState.del.reset();
            if (i >= 0) {
                app.data.known_hosts.erase(app.data.known_hosts.begin() + i);
                app.addToast(ToastKind::Success, "Trusted key removed");
            }
        }
        return true;
    }
    return false;
}
