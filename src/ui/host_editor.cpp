// Host editor: right-hand side sheet for creating or editing a host.
// Mirrors apps/desktop/src/ui/host_editor.rs + the host_* handlers in actions.rs.
#include "app/app.h"
#include <algorithm>
#include <cctype>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {

float wrapH(Gfx& g, const std::string& s, const TextStyle& st, float w) {
    return g.measureText(s, st, w, (unsigned)TextFlags::Wrap).height;
}

bool isSpaceCh(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && isSpaceCh(s[a]))
        ++a;
    while (b > a && isSpaceCh(s[b - 1]))
        --b;
    return s.substr(a, b - a);
}

std::string lowerAscii(std::string s) {
    for (char& c : s)
        c = (char)std::tolower((unsigned char)c);
    return s;
}

bool hasControlChars(const std::string& s) {
    for (size_t i = 0; i < s.size(); ++i) {
        unsigned char c = (unsigned char)s[i];
        if (c < 0x20 || c == 0x7F)
            return true;
        if (c == 0xC2 && i + 1 < s.size()) {
            unsigned char d = (unsigned char)s[i + 1];
            if (d >= 0x80 && d <= 0x9F)
                return true;  // U+0080..U+009F
        }
    }
    return false;
}

size_t utf8Count(const std::string& s) {
    size_t n = 0;
    for (unsigned char c : s)
        if ((c & 0xC0) != 0x80)
            ++n;
    return n;
}

int authIndex(const std::string& a) {
    if (a == "key")
        return 1;
    if (a == "agent")
        return 2;
    return 0;
}

std::string authMethodForIndex(int idx) {
    if (idx == 1)
        return "key";
    if (idx == 2)
        return "agent";
    return "password";
}

std::optional<int> parseIndex(const std::string& s) {
    if (s.empty() || s.size() > 6)
        return std::nullopt;
    int v = 0;
    for (char c : s) {
        if (c < '0' || c > '9')
            return std::nullopt;
        v = v * 10 + (c - '0');
    }
    return v;
}

std::optional<int> parsePort(const std::string& raw) {
    std::string s = trim(raw);
    if (s.empty() || s.size() > 5)
        return std::nullopt;
    int v = 0;
    for (char c : s) {
        if (c < '0' || c > '9')
            return std::nullopt;
        v = v * 10 + (c - '0');
    }
    if (v < 1 || v > 65535)
        return std::nullopt;
    return v;
}

std::vector<std::string> parseTags(const std::string& raw) {
    std::vector<std::string> out;
    size_t start = 0;
    while (start <= raw.size()) {
        size_t comma = raw.find(',', start);
        std::string part = raw.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
        part = lowerAscii(trim(part));
        if (!part.empty() && std::find(out.begin(), out.end(), part) == out.end())
            out.push_back(part);
        if (comma == std::string::npos)
            break;
        start = comma + 1;
    }
    return out;
}

// Only keep hits registered inside a clip rect (scroll areas), clamping the visible part.
void clipNewHits(Ui& ui, size_t start, Rect clip) {
    if (start >= ui.hits.size())
        return;
    std::vector<Hit> kept;
    kept.reserve(ui.hits.size() - start);
    for (size_t i = start; i < ui.hits.size(); ++i) {
        Hit h = ui.hits[i];
        float x1 = std::max(h.rect.x, clip.x), y1 = std::max(h.rect.y, clip.y);
        float x2 = std::min(h.rect.r(), clip.r()), y2 = std::min(h.rect.b(), clip.b());
        if (x2 - x1 > 0.5f && y2 - y1 > 0.5f) {
            h.rect = Rect(x1, y1, x2 - x1, y2 - y1);
            kept.push_back(h);
        }
    }
    ui.hits.resize(start);
    ui.hits.insert(ui.hits.end(), kept.begin(), kept.end());
}

// Last painted input values: clears a field error once the focused field is edited.
struct FieldWatch {
    std::string label, hostname, port, username, newGroup;
};
FieldWatch g_fieldWatch;

void watchField(Ui& ui, const std::string& id, const std::string& current, std::string& prev, std::string& error) {
    if (ui.isFocus(id) && prev != current)
        error.clear();
    prev = current;
}

void drawFieldLabel(Gfx& g, const Palette& t, float x, float y, float w, const std::string& label, bool err) {
    g.drawText(Rect(x, y, w, ts::LABEL.lh), label, ts::LABEL, err ? t.danger_text : t.text_soft, HAlign::Left,
               VAlign::Middle);
}

void drawFieldBelow(Gfx& g, const Palette& t, float x, float y, float w, const std::string& error,
                    const std::string& hint) {
    const std::string& msg = !error.empty() ? error : hint;
    if (msg.empty())
        return;
    float h = wrapH(g, msg, ts::SMALL, w);
    g.drawText(Rect(x, y + 5.0f, w, h + 2.0f), msg, ts::SMALL, !error.empty() ? t.danger_text : t.muted, HAlign::Left,
               VAlign::Top, (unsigned)TextFlags::Wrap);
}

struct ChipPos {
    std::string id, label;
    float x = 0, y = 0, w = 0;
    bool selected = false;
};

void layoutChips(Gfx& g, float maxW, const std::vector<std::pair<std::string, std::string>>& items,
                 const std::vector<bool>& sel, std::vector<ChipPos>& out) {
    float cx = 0.0f, cy = 0.0f;
    bool first = true;
    for (size_t i = 0; i < items.size(); ++i) {
        float w = g.textWidth(items[i].second, ts::SMALL_MEDIUM) + 18.0f;
        if (!first && cx + w > maxW + 0.01f) {
            cx = 0.0f;
            cy += 26.0f + 6.0f;
        }
        ChipPos p;
        p.id = items[i].first;
        p.label = items[i].second;
        p.x = cx;
        p.y = cy;
        p.w = w;
        p.selected = i < sel.size() && sel[i];
        out.push_back(p);
        cx += w + 6.0f;
        first = false;
    }
}

void drawGroupChip(Ui& ui, const Palette& t, const ChipPos& p, float ox, float oy) {
    Gfx& g = *ui.g;
    Rect r(ox + p.x, oy + p.y, p.w, 26.0f);
    bool hover = ui.isHot(p.id), press = ui.isActive(p.id);
    Color fill = p.selected ? t.accent_soft : Color::transparent();
    if (press)
        fill = t.press;
    else if (hover)
        fill = p.selected ? t.accent.withA(0.18f) : t.hover;
    if (fill.a > 0)
        g.fillRound(r, 13.0f, fill);
    g.strokeRound(r, 13.0f, p.selected ? t.accent_line : t.hairline, 1.0f);
    g.drawText(r, p.label, ts::SMALL_MEDIUM, p.selected ? t.accent_text : t.muted, HAlign::Center, VAlign::Middle);
    ui.hit(p.id, r);
}

// ---------------------------------------------------------------- commands

void addGroup(App& app) {
    HostForm& f = app.hostForm;
    f.groupError.clear();
    std::string name = trim(f.newGroup);
    if (name.empty()) {
        f.groupError = "Enter a group name.";
        return;
    }
    std::string key = lowerAscii(name);
    for (const auto& g : app.data.groups) {
        if (lowerAscii(trim(g.name)) == key) {
            f.groupError = "A group named \"" + name + "\" already exists.";
            return;
        }
    }
    if (utf8Count(name) > 200) {
        f.groupError = "Group names can be at most 200 characters.";
        return;
    }
    if (hasControlChars(name)) {
        f.groupError = "Group names can't contain control characters.";
        return;
    }
    int sortOrder = 0;
    for (const auto& g : app.data.groups)
        sortOrder = std::max(sortOrder, g.sort_order + 1);
    int64_t stamp = nowMillis();
    Group grp;
    grp.id = newUuid();
    grp.name = name;
    grp.sort_order = sortOrder;
    grp.created_at = stamp;
    grp.updated_at = stamp;
    app.data.groups.push_back(grp);
    f.groupId = grp.id;
    f.newGroup.clear();
    f.groupError.clear();
    app.addToast(ToastKind::Success, "Group added and selected");
}

bool validateHost(App& app) {
    HostForm& f = app.hostForm;
    HostErrors e;
    std::string label = trim(f.label);
    std::string hostname = trim(f.hostname);
    std::string username = trim(f.username);
    if (label.empty())
        e.label = "Give this host a label.";
    if (hostname.empty())
        e.hostname = "Enter a hostname or IP address.";
    else {
        for (char c : hostname) {
            if (isSpaceCh(c)) {
                e.hostname = "Hostnames can't contain spaces.";
                break;
            }
        }
    }
    if (!parsePort(f.port))
        e.port = "Use a port between 1 and 65535.";
    if (username.empty())
        e.username = "Enter the SSH username.";
    if (authIndex(f.auth) == 1 && !f.keyId)
        e.key = "Choose a key, or generate one in the keychain.";
    f.errors = e;
    return !e.any();
}

void saveHost(App& app, bool connect) {
    HostForm& f = app.hostForm;
    f.actionError.clear();
    if (!validateHost(app))
        return;

    std::string label = trim(f.label);
    std::string hostname = trim(f.hostname);
    int port = parsePort(f.port).value_or(22);
    std::string username = trim(f.username);
    std::string notes = trim(f.notes);
    std::vector<std::string> tags = parseTags(f.tags);
    int ai = authIndex(f.auth);
    std::string auth = authMethodForIndex(ai);
    std::optional<std::string> keyId = ai == 1 ? f.keyId : std::nullopt;
    std::optional<std::string> groupId = f.groupId;
    bool favorite = f.favorite;

    // Natural duplicate check against every other host.
    std::string natural = hostNaturalKey(hostname, port, username);
    for (const auto& h : app.data.hosts) {
        if (f.editing && h.id == *f.editing)
            continue;
        if (hostNaturalKey(h.hostname, h.port, h.username) == natural) {
            f.actionError = "A host with " + hostname + ":" + std::to_string(port) + " and user " + username +
                            " already exists (" + h.label + ").";
            return;
        }
    }

    int64_t stamp = nowMillis();
    Host* existing = f.editing ? app.hostById(*f.editing) : nullptr;
    std::string hostId;
    if (existing) {
        existing->label = label;
        existing->hostname = hostname;
        existing->port = port;
        existing->username = username;
        existing->auth_method = auth;
        existing->key_id = keyId;
        existing->group_id = groupId;
        existing->tags = tags;
        existing->favorite = favorite;
        existing->notes = notes;
        existing->updated_at = stamp;
        hostId = existing->id;
    } else {
        Host h;
        h.id = newUuid();
        h.label = label;
        h.hostname = hostname;
        h.port = port;
        h.username = username;
        h.auth_method = auth;
        h.key_id = keyId;
        h.group_id = groupId;
        h.tags = tags;
        h.favorite = favorite;
        h.notes = notes;
        h.created_at = stamp;
        h.updated_at = stamp;
        app.data.hosts.push_back(h);
        hostId = h.id;
    }

    app.closeOverlay();
    app.addToast(ToastKind::Success, "Host saved");
    if (connect)
        app.openHost(hostId);
}

void deleteHost(App& app) {
    HostForm& f = app.hostForm;
    if (!f.editing)
        return;
    std::string id = *f.editing;
    app.data.hosts.erase(
        std::remove_if(app.data.hosts.begin(), app.data.hosts.end(), [&](const Host& h) { return h.id == id; }),
        app.data.hosts.end());
    app.data.forwards.erase(std::remove_if(app.data.forwards.begin(), app.data.forwards.end(),
                                           [&](const PortForward& fw) { return fw.host_id == id; }),
                            app.data.forwards.end());
    for (auto it = app.fwdRunning.begin(); it != app.fwdRunning.end();) {
        bool exists = false;
        for (const auto& fw : app.data.forwards)
            if (fw.id == *it) {
                exists = true;
                break;
            }
        if (!exists)
            it = app.fwdRunning.erase(it);
        else
            ++it;
    }
    // Close every session bound to the deleted host.
    std::vector<int> tabIds;
    for (const auto& tb : app.tabs) {
        if (tb.profile.host_id && *tb.profile.host_id == id)
            tabIds.push_back(tb.id);
    }
    for (int tid : tabIds)
        app.closeTab(tid, true);
    f.confirmDelete = false;
    app.closeOverlay();
    app.addToast(ToastKind::Success, "Host deleted");
}

}  // namespace

void paintHostEditor(App& app, Ui& ui, const Palette& t, float w, float h) {
    Gfx& g = *ui.g;
    widgets::scrim(g, Rect(0, 0, w, h), t);
    ui.hit("overlay:scrim", Rect(0, 0, w, h));

    // ---- sheet surface (468 wide, full height, 20px inset) ----
    const float sheetW = 468.0f;
    const float sheetX0 = w - 20.0f - sheetW;
    Rect sheet(sheetX0, 20.0f, sheetW, std::max(0.0f, h - 40.0f));
    g.shadow(sheet, metrics::R_XL, 10.0f, t.shadow);
    g.shadow(sheet, metrics::R_XL, 3.0f, t.shadow_soft);
    g.fillRound(sheet, metrics::R_XL, t.panel);
    g.strokeRound(sheet, metrics::R_XL, t.overlay_border, 1.0f);
    ui.hit("host-editor:sheet", sheet);

    HostForm& f = app.hostForm;

    // Editing a field clears its error once the user actually types in it.
    watchField(ui, "host-editor:label", f.label, g_fieldWatch.label, f.errors.label);
    watchField(ui, "host-editor:hostname", f.hostname, g_fieldWatch.hostname, f.errors.hostname);
    watchField(ui, "host-editor:port", f.port, g_fieldWatch.port, f.errors.port);
    watchField(ui, "host-editor:username", f.username, g_fieldWatch.username, f.errors.username);
    watchField(ui, "host-editor:new-group", f.newGroup, g_fieldWatch.newGroup, f.groupError);

    const bool editing = f.editing.has_value();
    const bool hasErr = f.errors.any();
    const float padX = 22.0f;
    const float bodyW = sheetW - padX * 2.0f;  // 424
    const float sheetLeft = sheet.x + padX, sheetRight = sheet.r() - padX;
    const float gap = 13.0f;
    const float inputH = metrics::INPUT_H;  // 34
    const float labelH = ts::LABEL.lh;      // 16
    const float fieldBase = labelH + 5.0f + inputH;
    const float sectionH = 20.0f;

    // ---- header metrics ----
    std::string title = editing ? "Edit host" : "New host";
    std::string subtitle = editing ? "Changes are saved to your local vault."
                                   : "Add an SSH endpoint to your sidebar. You can connect right after saving.";
    const float closeSize = 30.0f;
    const float headerTextW = bodyW - closeSize - 12.0f;
    float subtitleH = wrapH(g, subtitle, ts::SMALL, headerTextW);
    const float headerDividerY = sheet.y + 20.0f + ts::H1.lh + 3.0f + subtitleH + 14.0f;
    const float bodyTop = headerDividerY + 1.0f;

    // ---- footer metrics ----
    const bool showConfirm = f.confirmDelete && editing;
    const std::string formErrText = "Some fields need attention before this host can be saved.";
    float footErrH = hasErr ? wrapH(g, formErrText, ts::SMALL, bodyW) : 0.0f;
    float actionErrH = !f.actionError.empty() ? widgets::noteHeight(g, bodyW, "", f.actionError, t) : 0.0f;
    float delCancelW = 0.0f, delConfirmW = 0.0f, confirmTextH = 0.0f, confirmRowH = 0.0f;
    const std::string confirmText = "Delete this host and close its sessions?";
    float footerH = 0.0f;
    if (showConfirm) {
        delCancelW = widgets::btnWidth(ui, "Cancel", true, false);
        delConfirmW = widgets::btnWidth(ui, "Delete", true, true);
        float textW = bodyW - delCancelW - delConfirmW - 16.0f;
        confirmTextH = wrapH(g, confirmText, ts::SMALL_MEDIUM, textW);
        confirmRowH = std::max(28.0f, confirmTextH);
        footerH = 1.0f + 14.0f + confirmRowH + 14.0f;
    } else {
        int childCount = 1 + (hasErr ? 1 : 0) + (!f.actionError.empty() ? 1 : 0);
        float contentH = 32.0f + footErrH + actionErrH + (childCount - 1) * 8.0f;
        footerH = 1.0f + 14.0f + contentH + 14.0f;
    }
    float footerY = sheet.b() - footerH;

    // ---- body measurements ----
    auto belowH = [&](const std::string& err, const std::string& hint, float width) -> float {
        if (!err.empty())
            return 5.0f + wrapH(g, err, ts::SMALL, width);
        if (!hint.empty())
            return 5.0f + wrapH(g, hint, ts::SMALL, width);
        return 0.0f;
    };

    const std::string labelHint = "Shown in the sidebar, e.g. prod-web-01.";
    float labelFieldH = fieldBase + belowH(f.errors.label, labelHint, bodyW);

    const float hostW = bodyW - 10.0f - 92.0f;
    const float portW = 92.0f;
    float hostFieldH = fieldBase + belowH(f.errors.hostname, "", hostW);
    float portFieldH = fieldBase + belowH(f.errors.port, "", portW);
    float hostRowH = std::max(hostFieldH, portFieldH);

    float userFieldH = fieldBase + belowH(f.errors.username, "", bodyW);

    const std::string pwHint = editing ? "Leave blank to keep the saved password. It is sealed in the vault and never "
                                         "shown in the sidebar or logs."
                                       : "Sealed in the vault; never shown in the sidebar or logs.";
    float pwHintH = wrapH(g, pwHint, ts::SMALL, bodyW);
    float pwBlockH = labelH + 5.0f + inputH + 5.0f + pwHintH;

    const bool keyErr = !f.errors.key.empty();
    const float keyRowH = 50.0f;
    const std::string keyEmptyText = "No keys yet. Generate or import one in the keychain.";
    float keyInnerH = 0.0f;
    if (app.data.keys.empty())
        keyInnerH = 12.0f + wrapH(g, keyEmptyText, ts::SMALL, bodyW - 12.0f);
    else
        keyInnerH = (float)app.data.keys.size() * keyRowH + (float)(app.data.keys.size() - 1) * 2.0f;
    float keyErrTextH = keyErr ? wrapH(g, f.errors.key, ts::SMALL, bodyW - 16.0f) : 0.0f;
    float keyListContentH = 4.0f + keyInnerH + (keyErr ? 2.0f + keyErrTextH + 6.0f : 0.0f) + 4.0f;
    float keyListH = std::min(keyListContentH, 158.0f);
    const std::string keyHint = "Passphrase-protected keys show a lock.";
    float keyHintH = wrapH(g, keyHint, ts::SMALL, bodyW);
    float keyBlockH = 28.0f + 6.0f + keyListH + 6.0f + keyHintH;

    const std::string agentTitle = "Use the SSH agent";
    const std::string agentBody = "CppTerm asks the ssh-agent on this device to sign the challenge. No key material is "
                                  "copied into the vault for this host.";
    float agentH = widgets::noteHeight(g, bodyW, agentTitle, agentBody, t);

    const std::string groupHelp = "Optional. Choose a group to organize hosts in the sidebar, or create one here.";
    float groupHelpH = wrapH(g, groupHelp, ts::SMALL, bodyW);
    std::vector<ChipPos> chips;
    {
        std::vector<std::pair<std::string, std::string>> items;
        std::vector<bool> sels;
        items.push_back({"host-editor:group:none", "No group"});
        sels.push_back(!f.groupId.has_value());
        for (size_t i = 0; i < app.data.groups.size(); ++i) {
            items.push_back({"host-editor:group:" + std::to_string(i), app.data.groups[i].name});
            sels.push_back(f.groupId.has_value() && *f.groupId == app.data.groups[i].id);
        }
        layoutChips(g, bodyW, items, sels, chips);
    }
    float chipsH = 26.0f;
    for (const auto& c : chips)
        chipsH = std::max(chipsH, c.y + 26.0f);
    float addGroupW = widgets::btnWidth(ui, "Add group", true, true);
    float ngInputW = bodyW - 6.0f - addGroupW;
    const std::string groupHint =
        "Name a new group for this host. Press Enter or use Add group; the new group is selected for this host.";
    float groupErrH = !f.groupError.empty() ? wrapH(g, f.groupError, ts::SMALL, bodyW) : 0.0f;
    float groupHintH = wrapH(g, groupHint, ts::SMALL, ngInputW);
    float groupBelowH = 5.0f + (!f.groupError.empty() ? groupErrH : groupHintH);
    float groupBlockH = labelH + 5.0f + groupHelpH + 5.0f + chipsH + 5.0f + inputH + groupBelowH;

    const std::string tagsHint = "Comma separated, e.g. web, nginx, eu-west.";
    float tagsFieldH = fieldBase + belowH("", tagsHint, bodyW);
    const float notesAreaH = 76.0f;
    float notesH = labelH + 5.0f + notesAreaH;

    const std::string favHelp = "Pin to the top of the sidebar and rank first in the palette.";
    float favHelpW = bodyW - 20.0f - 34.0f - 12.0f;
    float favH = 14.0f + ts::BODY_MEDIUM.lh + 2.0f + wrapH(g, favHelp, ts::SMALL, favHelpW);

    const int authIdx = authIndex(f.auth);
    float authBlockH = authIdx == 0 ? pwBlockH : authIdx == 1 ? keyBlockH : agentH;

    const float items[12] = {sectionH,   labelFieldH, hostRowH,    userFieldH, sectionH, 30.0f,
                             authBlockH, sectionH,    groupBlockH, tagsFieldH, notesH,   favH};
    float bodyContentH = 18.0f + 18.0f + gap * 11.0f;
    for (float v : items)
        bodyContentH += v;

    float bodyViewportH = std::max(0.0f, footerY - bodyTop);
    Rect bodyView(sheet.x, bodyTop, sheet.w, bodyViewportH);

    // ---- body (scrollable, clipped) ----
    size_t bodyHitsStart = ui.hits.size();
    if (bodyViewportH > 1.0f) {
        float off = ui.scrollBegin("host-editor-body", bodyView, bodyContentH);
        float x = sheetLeft;
        float y = bodyTop + 18.0f - off;

        // 1. Connection
        widgets::formSection(g, x, y, "Connection", t);
        y += sectionH + gap;

        // 2. Label
        {
            bool err = !f.errors.label.empty();
            drawFieldLabel(g, t, x, y, bodyW, "Label", err);
            float iy = y + labelH + 5.0f;
            widgets::textField(ui, "host-editor:label", Rect(x, iy, bodyW, inputH), f.label, "prod-web-01", t, false,
                               err);
            drawFieldBelow(g, t, x, iy + inputH, bodyW, f.errors.label, labelHint);
            y += labelFieldH + gap;
        }

        // 3. Hostname + Port
        {
            bool herr = !f.errors.hostname.empty(), perr = !f.errors.port.empty();
            drawFieldLabel(g, t, x, y, hostW, "Hostname or IP", herr);
            drawFieldLabel(g, t, x + hostW + 10.0f, y, portW, "Port", perr);
            float iy = y + labelH + 5.0f;
            widgets::textField(ui, "host-editor:hostname", Rect(x, iy, hostW, inputH), f.hostname,
                               "10.24.8.11 or web.example.com", t, false, herr);
            widgets::textField(ui, "host-editor:port", Rect(x + hostW + 10.0f, iy, portW, inputH), f.port, "22", t,
                               true, perr);
            drawFieldBelow(g, t, x, iy + inputH, hostW, f.errors.hostname, "");
            drawFieldBelow(g, t, x + hostW + 10.0f, iy + inputH, portW, f.errors.port, "");
            y += hostRowH + gap;
        }

        // 4. Username
        {
            bool err = !f.errors.username.empty();
            drawFieldLabel(g, t, x, y, bodyW, "Username", err);
            float iy = y + labelH + 5.0f;
            widgets::textField(ui, "host-editor:username", Rect(x, iy, bodyW, inputH), f.username, "deploy", t, false,
                               err);
            drawFieldBelow(g, t, x, iy + inputH, bodyW, f.errors.username, "");
            y += userFieldH + gap;
        }

        // 5. Authentication
        widgets::formSection(g, x, y, "Authentication", t);
        y += sectionH + gap;

        // 6. Method segmented control
        widgets::segmented(ui, "host-editor-auth", x, y, bodyW, {"Password", "SSH key", "Agent"}, authIdx, t);
        y += 30.0f + gap;

        // 7. Method details
        if (authIdx == 0) {
            drawFieldLabel(g, t, x, y, bodyW, "Password", false);
            float iy = y + labelH + 5.0f;
            float pwW = bodyW - 36.0f;
            widgets::textField(ui, "host-editor:password", Rect(x, iy, pwW, inputH), f.password,
                               editing ? "Leave blank to keep the saved password" : "Stored sealed in the vault", t,
                               false, false, true, f.showPassword);
            widgets::iconBtn(ui, "host-editor:show-pw",
                             Rect(x + pwW + 6.0f, iy + (inputH - 30.0f) * 0.5f, 30.0f, 30.0f),
                             f.showPassword ? Icon::EyeOff : Icon::Eye, IconBtnKind::Subtle, t, 17.0f);
            g.drawText(Rect(x, iy + inputH + 5.0f, bodyW, pwHintH + 2.0f), pwHint, ts::SMALL, t.muted, HAlign::Left,
                       VAlign::Top, (unsigned)TextFlags::Wrap);
            y += pwBlockH + gap;
        } else if (authIdx == 1) {
            float mw = widgets::btnWidth(ui, "Manage keys", true, true);
            g.drawText(Rect(x, y, bodyW - mw - 8.0f, 28.0f), "SSH key", ts::LABEL, keyErr ? t.danger_text : t.text_soft,
                       HAlign::Left, VAlign::Middle);
            widgets::btn(ui, "host-editor:manage-keys", Rect(sheetRight - mw, y, mw, 28.0f), "Manage keys",
                         BtnKind::Ghost, t, true, true, Icon::Key, 14.0f);
            float listY = y + 28.0f + 6.0f;
            Rect listRect(x, listY, bodyW, keyListH);
            g.fillRound(listRect, metrics::R_MD, t.input_bg);
            g.strokeRound(listRect, metrics::R_MD, keyErr ? t.danger : t.hairline, 1.0f);

            size_t listHitsStart = ui.hits.size();
            float loff = ui.scrollBegin("host-editor-key-list", listRect, keyListContentH);
            float cy = listRect.y + 4.0f - loff;
            if (app.data.keys.empty()) {
                float eh = wrapH(g, keyEmptyText, ts::SMALL, bodyW - 12.0f);
                g.drawText(Rect(listRect.x + 4.0f + 6.0f, cy + 6.0f, bodyW - 8.0f - 12.0f, eh + 2.0f), keyEmptyText,
                           ts::SMALL, t.muted, HAlign::Left, VAlign::Top, (unsigned)TextFlags::Wrap);
                cy += keyInnerH;
            } else {
                float rowX = listRect.x + 4.0f, rowW = bodyW - 8.0f;
                for (size_t i = 0; i < app.data.keys.size(); ++i) {
                    const SshKey& key = app.data.keys[i];
                    std::string rid = "host-editor:key:" + std::to_string(i);
                    Rect row(rowX, cy, rowW, keyRowH);
                    bool sel = f.keyId.has_value() && *f.keyId == key.id;
                    bool hover = ui.isHot(rid);
                    Color fill = sel ? t.accent_soft : Color::transparent();
                    if (hover)
                        fill = sel ? t.accent.withA(0.18f) : t.hover;
                    if (fill.a > 0)
                        g.fillRound(row, metrics::R_SM, fill);
                    widgets::radioDot(g, row.x + 8.0f, row.cy() - 8.0f, sel, t, 16.0f);
                    float tx = row.x + 8.0f + 16.0f + 8.0f;
                    float rightPad = key.has_passphrase ? (8.0f + 13.0f + 8.0f) : 8.0f;
                    float tw = row.r() - rightPad - tx;
                    g.drawText(Rect(tx, row.y + 7.0f, tw, ts::BODY_MEDIUM.lh), key.name, ts::BODY_MEDIUM, t.text,
                               HAlign::Left, VAlign::Middle, (unsigned)TextFlags::Ellipsis);
                    std::string meta = key.key_type + "  \xC2\xB7  " + key.fingerprint_sha256;
                    g.drawText(Rect(tx, row.y + 7.0f + ts::BODY_MEDIUM.lh + 1.0f, tw, ts::MONO_MICRO.lh), meta,
                               ts::MONO_MICRO, t.muted, HAlign::Left, VAlign::Middle, (unsigned)TextFlags::Ellipsis);
                    if (key.has_passphrase) {
                        drawIcon(g, Icon::Lock, Rect(row.r() - 8.0f - 13.0f, row.cy() - 6.5f, 13.0f, 13.0f), t.muted);
                    }
                    ui.hit(rid, row);
                    cy += keyRowH;
                    if (i + 1 < app.data.keys.size())
                        cy += 2.0f;
                }
            }
            if (keyErr) {
                g.drawText(Rect(listRect.x + 8.0f, cy + 2.0f, bodyW - 16.0f, keyErrTextH + 2.0f), f.errors.key,
                           ts::SMALL, t.danger_text, HAlign::Left, VAlign::Top, (unsigned)TextFlags::Wrap);
            }
            ui.scrollEnd();
            clipNewHits(ui, listHitsStart, listRect);

            float hy = listY + keyListH + 6.0f;
            g.drawText(Rect(x, hy, bodyW, keyHintH + 2.0f), keyHint, ts::SMALL, t.muted, HAlign::Left, VAlign::Top,
                       (unsigned)TextFlags::Wrap);
            y += keyBlockH + gap;
        } else {
            widgets::note(ui, x, y, bodyW, NoteTone::Info, Icon::Key, agentTitle, agentBody, t);
            y += agentH + gap;
        }

        // 8. Organization
        widgets::formSection(g, x, y, "Organization", t);
        y += sectionH + gap;

        // 9. Group
        {
            drawFieldLabel(g, t, x, y, bodyW, "Group", false);
            y += labelH + 5.0f;
            g.drawText(Rect(x, y, bodyW, groupHelpH + 2.0f), groupHelp, ts::SMALL, t.muted, HAlign::Left, VAlign::Top,
                       (unsigned)TextFlags::Wrap);
            y += groupHelpH + 5.0f;
            for (const auto& c : chips)
                drawGroupChip(ui, t, c, x, y);
            y += chipsH + 5.0f;
            widgets::textField(ui, "host-editor:new-group", Rect(x, y, ngInputW, inputH), f.newGroup, "Production", t,
                               false, !f.groupError.empty());
            widgets::btn(ui, "host-editor:add-group",
                         Rect(x + ngInputW + 6.0f, y + (inputH - 28.0f) * 0.5f, addGroupW, 28.0f), "Add group",
                         BtnKind::Subtle, t, true, true, Icon::Plus, 14.0f);
            y += inputH;
            if (!f.groupError.empty()) {
                g.drawText(Rect(x, y + 5.0f, bodyW, groupErrH + 2.0f), f.groupError, ts::SMALL, t.danger_text,
                           HAlign::Left, VAlign::Top, (unsigned)TextFlags::Wrap);
            } else {
                g.drawText(Rect(x, y + 5.0f, ngInputW, groupHintH + 2.0f), groupHint, ts::SMALL, t.muted, HAlign::Left,
                           VAlign::Top, (unsigned)TextFlags::Wrap);
            }
            y += groupBelowH + gap;
        }

        // 10. Tags
        {
            drawFieldLabel(g, t, x, y, bodyW, "Tags", false);
            float iy = y + labelH + 5.0f;
            widgets::textField(ui, "host-editor:tags", Rect(x, iy, bodyW, inputH), f.tags, "web, nginx, eu-west", t);
            drawFieldBelow(g, t, x, iy + inputH, bodyW, "", tagsHint);
            y += tagsFieldH + gap;
        }

        // 11. Notes
        {
            drawFieldLabel(g, t, x, y, bodyW, "Notes", false);
            float iy = y + labelH + 5.0f;
            widgets::textArea(ui, "host-editor:notes", Rect(x, iy, bodyW, notesAreaH), f.notes,
                              "What runs on this server? Anything worth remembering before you log in.", t);
            y += notesH + gap;
        }

        // 12. Favorite
        {
            widgets::switchRow(ui, "host-editor:favorite", x, y, bodyW, "Favorite", favHelp, f.favorite, true, t);
            y += favH + gap;
        }

        ui.scrollEnd();
        clipNewHits(ui, bodyHitsStart, bodyView);
    }

    // ---- header ----
    g.drawText(Rect(sheetLeft, sheet.y + 20.0f, headerTextW, ts::H1.lh), title, ts::H1, t.text, HAlign::Left,
               VAlign::Middle);
    g.drawText(Rect(sheetLeft, sheet.y + 20.0f + ts::H1.lh + 3.0f, headerTextW, subtitleH + 2.0f), subtitle, ts::SMALL,
               t.muted, HAlign::Left, VAlign::Top, (unsigned)TextFlags::Wrap);
    widgets::iconBtn(ui, "overlay:close", Rect(sheetRight - closeSize, sheet.y + 20.0f, closeSize, closeSize), Icon::X,
                     IconBtnKind::Ghost, t, 17.0f);
    g.fillRect(Rect(sheet.x, headerDividerY, sheet.w, 1.0f), t.hairline_soft);

    // ---- footer ----
    g.fillRect(Rect(sheet.x, footerY, sheet.w, 1.0f), t.hairline_soft);
    float fy = footerY + 1.0f + 14.0f;
    if (showConfirm) {
        float textW = bodyW - delCancelW - delConfirmW - 16.0f;
        g.drawText(Rect(sheetLeft, fy + (confirmRowH - confirmTextH) * 0.5f, textW, confirmTextH + 2.0f), confirmText,
                   ts::SMALL_MEDIUM, t.danger_text, HAlign::Left, VAlign::Top, (unsigned)TextFlags::Wrap);
        float by = fy + (confirmRowH - 28.0f) * 0.5f;
        float cancelX = sheetRight - delConfirmW - 8.0f - delCancelW;
        widgets::btn(ui, "host-editor:delete-cancel", Rect(cancelX, by, delCancelW, 28.0f), "Cancel", BtnKind::Ghost, t,
                     true);
        widgets::btn(ui, "host-editor:delete-confirm", Rect(sheetRight - delConfirmW, by, delConfirmW, 28.0f), "Delete",
                     BtnKind::Danger, t, true, true, Icon::Trash, 14.0f);
    } else {
        if (hasErr) {
            g.drawText(Rect(sheetLeft, fy, bodyW, footErrH + 2.0f), formErrText, ts::SMALL, t.danger_text, HAlign::Left,
                       VAlign::Top, (unsigned)TextFlags::Wrap);
            fy += footErrH + 8.0f;
        }
        if (!f.actionError.empty()) {
            widgets::note(ui, sheetLeft, fy, bodyW, NoteTone::Danger, Icon::Warning, "", f.actionError, t);
            fy += actionErrH + 8.0f;
        }
        if (editing) {
            float dw = widgets::btnWidth(ui, "Delete", true, true);
            widgets::btn(ui, "host-editor:delete-ask", Rect(sheetLeft, fy + 2.0f, dw, 28.0f), "Delete",
                         BtnKind::SoftDanger, t, true, true, Icon::Trash, 14.0f);
        }
        float cancelW = widgets::btnWidth(ui, "Cancel", false, false);
        float saveW = widgets::btnWidth(ui, "Save", false, false);
        float connectW = widgets::btnWidth(ui, "Save & connect", false, false);
        float connectX = sheetRight - connectW;
        float saveX = connectX - 8.0f - saveW;
        float cancelX = saveX - 8.0f - cancelW;
        widgets::btn(ui, "overlay:close", Rect(cancelX, fy, cancelW, 32.0f), "Cancel", BtnKind::Ghost, t);
        widgets::btn(ui, "host-editor:save", Rect(saveX, fy, saveW, 32.0f), "Save", BtnKind::Secondary, t);
        widgets::btn(ui, "host-editor:save-connect", Rect(connectX, fy, connectW, 32.0f), "Save & connect",
                     BtnKind::Primary, t);
    }
}

bool cmdHostEditor(App& app, const std::string& id) {
    auto starts = [&](const char* p) {
        return id.rfind(p, 0) == 0;
    };
    HostForm& f = app.hostForm;

    if (id == "host-editor:sheet")
        return true;
    if (id == "host-editor:show-pw") {
        f.showPassword = !f.showPassword;
        return true;
    }
    if (id == "host-editor:favorite") {
        f.favorite = !f.favorite;
        return true;
    }

    if (id == "host-editor:manage-keys") {
        std::optional<std::string> current = f.keyId;
        app.openKeychain("host-editor");
        app.keychain.returnToEditor = true;
        if (current && app.keyIndex(*current) >= 0)
            app.keychain.selected = *current;
        return true;
    }

    if (starts("host-editor-auth:")) {
        auto idx = parseIndex(id.substr(17));
        if (idx && *idx >= 0 && *idx <= 2) {
            f.auth = authMethodForIndex(*idx);
            f.errors.key.clear();
            if (*idx == 1 && (!f.keyId || app.keyIndex(*f.keyId) < 0) && !app.data.keys.empty()) {
                f.keyId = app.data.keys.front().id;
            }
        }
        return true;
    }

    if (starts("host-editor:key:")) {
        auto idx = parseIndex(id.substr(16));
        if (idx && *idx >= 0 && (size_t)*idx < app.data.keys.size()) {
            f.keyId = app.data.keys[(size_t)*idx].id;
            f.errors.key.clear();
        }
        return true;
    }

    if (id == "host-editor:group:none") {
        f.groupId.reset();
        return true;
    }
    if (starts("host-editor:group:")) {
        auto idx = parseIndex(id.substr(18));
        if (idx && *idx >= 0 && (size_t)*idx < app.data.groups.size()) {
            f.groupId = app.data.groups[(size_t)*idx].id;
        }
        return true;
    }

    if (id == "host-editor:add-group" || id == "submit:host-editor:new-group") {
        addGroup(app);
        return true;
    }

    if (id == "host-editor:delete-ask") {
        if (f.editing)
            f.confirmDelete = true;
        return true;
    }
    if (id == "host-editor:delete-cancel") {
        f.confirmDelete = false;
        return true;
    }
    if (id == "host-editor:delete-confirm") {
        deleteHost(app);
        return true;
    }

    if (id == "host-editor:save") {
        saveHost(app, false);
        return true;
    }
    if (id == "host-editor:save-connect") {
        saveHost(app, true);
        return true;
    }

    if (id == "submit:host-editor:notes") {
        f.notes.push_back('\n');
        return true;
    }
    if (starts("submit:host-editor:")) {
        saveHost(app, true);
        return true;
    }

    return false;
}
