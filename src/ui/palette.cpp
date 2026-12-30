// Command palette / quick connect overlay (Ctrl+K) for the C++ rewrite.
//
// One search field drives hosts, snippets, actions and `user@host[:port]` quick-connect rows.
// The result list is rebuilt from the current query every frame (cheap for demo-sized data) and
// the highlighted row is clamped to the live result count. Mirrors `palette.rs` and the palette
// engine in the Rust `state.rs`.
#include "app/app.h"
#include "ui/screen_helpers.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <utility>
#include <vector>

using namespace cppterm::ui;

namespace {

// Search-field typography (14.5 px regular, 20 px line height), matching the Rust palette.
const TextStyle SEARCH_STYLE{FontFace::SansRegular, 14.5f, 20.0f};

constexpr float PANEL_W = 640.0f;
constexpr float PANEL_TOP = 76.0f;
constexpr float SEARCH_H = 54.0f;
constexpr float LIST_PAD = 6.0f;
constexpr float ROW_H = 46.0f;
constexpr float ROW_GAP = 1.0f;
constexpr float ROW_ICON = 30.0f;
constexpr float LIST_MAX_H = 386.0f;
constexpr float FOOTER_H = 36.0f;
constexpr float EMPTY_PAD_Y = 34.0f;
constexpr float EMPTY_TILE = 40.0f;
constexpr float EMPTY_GAP = 6.0f;
constexpr float EMPTY_BODY_W = 360.0f;
constexpr const char* EMPTY_BODY = "Try a host label, a snippet name, or type user@host to connect once.";
constexpr const char* SEARCH_PLACEHOLDER = "Search hosts, snippets, actions — or type user@host";

// ---------------------------------------------------------------------------------------------
// Query parsing + matching helpers
// ---------------------------------------------------------------------------------------------

struct QcTarget {
    bool ok = false;
    std::string user, host;
    int port = 22;
};
// 1..65535, digits only. Leaves `out` untouched on failure.
// Parse `user@host[:port]` from a palette query. `[v6-literal]:port` is accepted as well.
QcTarget parseQuickConnect(const std::string& query) {
    QcTarget out;
    std::string q = trim(query);
    size_t at = q.find('@');
    if (at == std::string::npos)
        return out;
    std::string user = trim(q.substr(0, at));
    std::string rest = q.substr(at + 1);
    auto hasWs = [](const std::string& s) {
        for (unsigned char c : s)
            if (std::isspace(c))
                return true;
        return false;
    };
    if (user.empty() || rest.empty() || hasWs(user) || hasWs(rest))
        return out;

    std::string host;
    int port = 22;
    if (rest.front() == '[') {
        size_t rb = rest.find(']');
        if (rb == std::string::npos)
            return out;
        host = rest.substr(1, rb - 1);
        std::string tail = rest.substr(rb + 1);
        if (!tail.empty()) {
            if (tail[0] != ':' || !parsePort(tail.substr(1), port))
                return out;
        }
    } else {
        size_t colon = rest.rfind(':');
        if (colon != std::string::npos) {
            if (!parsePort(rest.substr(colon + 1), port))
                return out;
            host = rest.substr(0, colon);
        } else {
            host = rest;
        }
    }
    if (host.empty())
        return out;

    out.ok = true;
    out.user = user;
    out.host = host;
    out.port = port;
    return out;
}

// ---------------------------------------------------------------------------------------------
// Result engine
// ---------------------------------------------------------------------------------------------

enum class ItemKind { QuickConnect, Host, Snippet, Action };

struct PaletteItem {
    ItemKind kind = ItemKind::Action;
    std::string title, detail, badge;
    Icon icon = Icon::Search;
    int action = -1;
    std::string hostId, snippetId;
    QcTarget qc;
};

struct ActionDef {
    const char* title;
    const char* detail;
    Icon icon;
};

const ActionDef kActions[] = {
    {"New host", "Add an SSH host to the sidebar", Icon::Plus},
    {"Open keychain", "SSH keys, fingerprints and public keys", Icon::Key},
    {"Known hosts", "Servers you trust (TOFU)", Icon::ShieldCheck},
    {"Open snippets", "Reusable commands for any session", Icon::Snippets},
    {"Port forwarding", "Local, remote and dynamic tunnels", Icon::Forward},
    {"Browse files (SFTP)", "Browse local and remote files", Icon::Folder},
    {"Import or export", "Move your vault between devices", Icon::Transfer},
    {"Toggle light / dark theme", "Switch the workspace appearance", Icon::Sun},
    {"Lock vault", "Close sessions and seal the vault", Icon::Lock},
    {"Settings", "Appearance, terminal and security", Icon::Sliders},
};
constexpr int kActionCount = (int)(sizeof(kActions) / sizeof(kActions[0]));

// Order: quick connect (when the query parses), matching hosts, matching snippets (only while
// searching), matching actions.
std::vector<PaletteItem> buildResults(const App& app) {
    std::vector<PaletteItem> items;
    const std::string q = trim(app.palette.query);
    const std::string ql = lowerAscii(q);
    const bool emptyQ = q.empty();

    // 1) Quick connect — always first whenever the query parses as user@host[:port].
    QcTarget qc = parseQuickConnect(q);
    if (qc.ok) {
        PaletteItem it;
        it.kind = ItemKind::QuickConnect;
        std::string target = qc.user + "@" + qc.host + ":" + std::to_string(qc.port);
        it.title = app.isDemo() ? ("Connect once to " + target) : ("Save and connect to " + target);
        it.detail = app.isDemo() ? "One-off session — not saved to your hosts"
                                 : "Saved as a host so the session can use a key or password";
        it.badge = "Connect once";
        it.icon = Icon::Bolt;
        it.qc = qc;
        items.push_back(it);
    }

    // 2) Hosts — empty query lists every host in data order.
    for (const Host& h : app.data.hosts) {
        std::string group = app.data.groupName(h.group_id);
        if (!emptyQ) {
            std::string hay = h.label + " " + h.hostname + " " + group;
            for (const auto& ident : h.identities) {
                hay += " ";
                hay += ident.username;
            }
            for (const auto& tag : h.tags) {
                hay += " ";
                hay += tag;
            }
            if (!containsIgnoreCase(hay, ql))
                continue;
        }
        PaletteItem it;
        it.kind = ItemKind::Host;
        it.title = h.label;
        const HostIdentity* ident = h.defaultIdentity();
        it.detail = hostTarget(h.hostname, h.port, ident ? ident->username : "") + " · " +
                    (group.empty() ? "Ungrouped" : group);
        if (h.identities.size() > 1)
            it.detail += " · " + std::to_string(h.identities.size()) + " users";
        it.badge = "Host";
        it.icon = Icon::Server;
        it.hostId = h.id;
        items.push_back(it);
    }

    // 3) Snippets — only while searching.
    if (!emptyQ) {
        for (const Snippet& s : app.data.snippets) {
            std::string hay = s.name + " " + s.command + " " + s.description;
            if (!containsIgnoreCase(hay, ql))
                continue;
            PaletteItem it;
            it.kind = ItemKind::Snippet;
            it.title = s.name;
            it.detail = s.command;
            it.badge = "Snippet";
            it.icon = Icon::Snippets;
            it.snippetId = s.id;
            items.push_back(it);
        }
    }

    // 4) Actions — fixed order.
    for (int i = 0; i < kActionCount; ++i) {
        if (!emptyQ) {
            std::string hay = std::string(kActions[i].title) + " " + kActions[i].detail;
            if (!containsIgnoreCase(hay, ql))
                continue;
        }
        PaletteItem it;
        it.kind = ItemKind::Action;
        it.title = kActions[i].title;
        it.detail = kActions[i].detail;
        it.badge = "Action";
        it.icon = kActions[i].icon;
        it.action = i;
        items.push_back(it);
    }
    return items;
}

int actionIndex(const std::string& slug) {
    static const std::pair<const char*, int> kMap[] = {
        {"new-host", 0}, {"keychain", 1}, {"known-hosts", 2},  {"snippets", 3}, {"forwarding", 4},
        {"sftp", 5},     {"transfer", 6}, {"toggle-theme", 7}, {"lock", 8},     {"settings", 9},
    };
    for (const auto& kv : kMap)
        if (slug == kv.first)
            return kv.second;
    return -1;
}

// ---------------------------------------------------------------------------------------------
// Layout helpers
// ---------------------------------------------------------------------------------------------

float listContentH(int n) {
    if (n <= 0)
        return 0.0f;
    return LIST_PAD * 2.0f + n * ROW_H + (n - 1) * ROW_GAP;
}

float rowContentTop(int i) {
    return LIST_PAD + i * (ROW_H + ROW_GAP);
}

float emptyContentH(Gfx& g) {
    float bodyH = g.measureText(EMPTY_BODY, ts::SMALL, EMPTY_BODY_W, (unsigned)TextFlags::Wrap).height;
    return EMPTY_PAD_Y * 2.0f + EMPTY_TILE + EMPTY_GAP + ts::BODY_MEDIUM.lh + EMPTY_GAP + bodyH;
}

// ---------------------------------------------------------------------------------------------
// Bridge between paint and commands
// ---------------------------------------------------------------------------------------------
// `cmdPalette` has no Ui reference, so paint leaves the live Ui here (single-window app) so that
// closing the palette can drop the search-field focus. Without that, focus would stay on
// "palette-query" after Enter runs an item and the shell would keep swallowing Enter as
// "submit:palette-query".
Ui* g_paletteUi = nullptr;
// Tracks the previous query so edits can reset the highlight, and requests one-time
// scroll-into-view when the highlight moves from the keyboard.
std::string g_lastQuery;
bool g_haveLastQuery = false;
bool g_revealSelected = false;

void closePalette(App& app) {
    app.overlay = Overlay::None;
    if (g_paletteUi && g_paletteUi->focus == "palette-query")
        g_paletteUi->focus.clear();
}

void runAction(App& app, int idx) {
    if (idx < 0 || idx >= kActionCount)
        return;
    app.palette.query.clear();
    app.palette.selected = 0;
    closePalette(app);
    switch (idx) {
        case 0:
            app.openHostEditor(std::nullopt, "search-trigger");
            break;
        case 1:
            app.openKeychain("tool-keys");
            break;
        case 2:
            app.openKnownHosts("tool-known-hosts");
            break;
        case 3:
            app.openSnippets(std::nullopt, "tool-snippets");
            break;
        case 4:
            app.openForwarding("tool-forwards");
            break;
        case 5:
            // Browse files (SFTP): full-window Files view with the demo tree when none is loaded.
            if (app.sftp.localDirs.empty())
                app.sftp = SftpState::demo();
            app.view = MainView::Sftp;
            app.filesDock = false;
            break;
        case 6:
            app.openImportExport(IeTab::Export, "tool-transfer");
            break;
        case 7:
            app.settings.theme = app.resolvedDark() ? ThemePref::Light : ThemePref::Dark;
            app.addToast(ToastKind::Success, app.resolvedDark() ? "Dark theme" : "Light theme");
            break;
        case 8:
            app.lockVault();
            break;
        case 9:
            app.openSettings("tool-settings");
            break;
        default:
            break;
    }
}

void runItem(App& app, const PaletteItem& item) {
    switch (item.kind) {
        case ItemKind::QuickConnect: {
            std::string input = item.qc.user + "@" + item.qc.host + ":" + std::to_string(item.qc.port);
            app.palette.query.clear();
            app.palette.selected = 0;
            closePalette(app);
            // Demo: opens an existing tab/host or an ephemeral session. Live mode uses the same
            // demo path until the backend hook lands.
            app.connectQuickDemo(input);
            break;
        }
        case ItemKind::Host: {
            std::string hostId = item.hostId;
            app.palette.query.clear();
            app.palette.selected = 0;
            closePalette(app);
            app.openHost(hostId);
            break;
        }
        case ItemKind::Snippet: {
            std::string snippetId = item.snippetId;
            app.palette.query.clear();
            app.palette.selected = 0;
            closePalette(app);
            app.openSnippets(snippetId, "tool-snippets");
            break;
        }
        case ItemKind::Action:
            runAction(app, item.action);
            break;
    }
}

void runSelected(App& app) {
    std::vector<PaletteItem> results = buildResults(app);
    if (results.empty())
        return;
    int idx = std::clamp(app.palette.selected, 0, (int)results.size() - 1);
    runItem(app, results[idx]);
}

// ---------------------------------------------------------------------------------------------
// Painting
// ---------------------------------------------------------------------------------------------

void drawEmptyState(Gfx& g, const Palette& t, Rect viewport, float off, const std::string& query) {
    float bodyH =
        g.measureText(EMPTY_BODY, ts::SMALL, std::min(EMPTY_BODY_W, viewport.w - 48.0f), (unsigned)TextFlags::Wrap)
            .height;
    float cx = viewport.cx();
    float y = viewport.y + EMPTY_PAD_Y - off;

    Rect tile(cx - EMPTY_TILE * 0.5f, y, EMPTY_TILE, EMPTY_TILE);
    g.fillRound(tile, metrics::R_MD, t.raised);
    g.strokeRound(tile, metrics::R_MD, t.hairline, 1.0f);
    drawIcon(g, Icon::Search, Rect(tile.cx() - 9.5f, tile.cy() - 9.5f, 19.0f, 19.0f), t.muted);
    y = tile.b() + EMPTY_GAP;

    std::string title = "No matches for “" + query + "”";
    float availW = std::max(80.0f, viewport.w - 48.0f);
    float tw = g.textWidth(title, ts::BODY_MEDIUM);
    unsigned titleFlags = tw > availW ? (unsigned)TextFlags::Ellipsis : 0u;
    g.drawText(Rect(cx - availW * 0.5f, y, availW, ts::BODY_MEDIUM.lh), title, ts::BODY_MEDIUM, t.text_soft,
               HAlign::Center, VAlign::Middle, titleFlags);
    y += ts::BODY_MEDIUM.lh + EMPTY_GAP;

    float bw = std::min(EMPTY_BODY_W, std::max(120.0f, viewport.w - 48.0f));
    g.drawText(Rect(cx - bw * 0.5f, y, bw, bodyH), EMPTY_BODY, ts::SMALL, t.muted, HAlign::Center, VAlign::Top,
               (unsigned)TextFlags::Wrap);
}

void drawResultRow(Ui& ui, const Palette& t, const PaletteItem& item, int i, bool selected, Rect row) {
    Gfx& g = *ui.g;
    const std::string id = "palette:item:" + std::to_string(i);
    const bool hover = ui.isHot(id), press = ui.isActive(id);

    Color fill = selected ? t.accent_soft : Color::transparent();
    if (press)
        fill = t.press;
    else if (hover)
        fill = selected ? t.accent.withA(0.18f) : t.hover;
    if (fill.a > 0)
        g.fillRound(row, metrics::R_SM, fill);
    if (selected)
        g.strokeRound(row, metrics::R_SM, t.accent_line, 1.0f);

    // Icon tile.
    Rect tile(row.x + 9.0f, row.cy() - ROW_ICON * 0.5f, ROW_ICON, ROW_ICON);
    g.fillRound(tile, metrics::R_SM, selected ? t.panel : t.raised);
    g.strokeRound(tile, metrics::R_SM, t.hairline_soft, 1.0f);
    drawIcon(g, item.icon, Rect(tile.cx() - 8.0f, tile.cy() - 8.0f, 16.0f, 16.0f), selected ? t.accent_text : t.muted);

    // Right-hand affordance: quick connect shows Enter, everything else shows its type label.
    const float rightEdge = row.r() - 9.0f;
    float rightW = 0.0f;
    if (item.kind == ItemKind::QuickConnect) {
        float kw = widgets::kbdWidth(g, "Enter");
        widgets::drawKbd(g, rightEdge - kw, row.cy() - 10.0f, "Enter", t);
        rightW = kw;
    } else {
        float tw = g.textWidth(item.badge, ts::SMALL);
        g.drawText(Rect(rightEdge - tw - 2.0f, row.y, tw + 2.0f, row.h), item.badge, ts::SMALL,
                   selected ? t.accent_text : t.muted, HAlign::Right, VAlign::Middle);
        rightW = tw;
    }

    // Title + detail column.
    float colX = row.x + 9.0f + ROW_ICON + 10.0f;
    float colW = rightEdge - rightW - 8.0f - colX;
    if (colW > 4.0f) {
        float top = row.y + (ROW_H - (ts::BODY_MEDIUM.lh + 1.0f + ts::SMALL.lh)) * 0.5f;
        g.drawText(Rect(colX, top, colW, ts::BODY_MEDIUM.lh), item.title, ts::BODY_MEDIUM, t.text, HAlign::Left,
                   VAlign::Middle, (unsigned)TextFlags::Ellipsis);
        g.drawText(Rect(colX, top + ts::BODY_MEDIUM.lh + 1.0f, colW, ts::SMALL.lh), item.detail, ts::SMALL, t.muted,
                   HAlign::Left, VAlign::Middle, (unsigned)TextFlags::Ellipsis);
    }
}

void drawFooter(Gfx& g, const Palette& t, Rect footer, int count) {
    g.fillRect(Rect(footer.x, footer.y, footer.w, 1.0f), t.hairline_soft);

    std::string countText = std::to_string(count) + (count == 1 ? " result" : " results");
    g.drawText(Rect(footer.x + 14.0f, footer.y, footer.w - 28.0f, footer.h), countText, ts::SMALL, t.muted,
               HAlign::Left, VAlign::Middle);

    struct Hint {
        const char* key;
        const char* label;
    };
    const Hint hints[] = {{"\xE2\x86\x91\xE2\x86\x93", "Move"}, {"Enter", "Run"}, {"Esc", "Close"}};
    float rx = footer.r() - 14.0f;
    for (int i = 2; i >= 0; --i) {
        float lw = g.textWidth(hints[i].label, ts::SMALL);
        rx -= lw;
        g.drawText(Rect(rx, footer.y, lw + 2.0f, footer.h), hints[i].label, ts::SMALL, t.muted, HAlign::Left,
                   VAlign::Middle);
        rx -= 5.0f;
        float kw = widgets::kbdWidth(g, hints[i].key);
        rx -= kw;
        widgets::drawKbd(g, rx, footer.y + (footer.h - 20.0f) * 0.5f, hints[i].key, t);
        rx -= 12.0f;
    }
}

// Nearest caret boundary (UTF-8 byte offset) in the single-line palette query for a click at clickX.
size_t paletteCaretFromX(Gfx& g, const std::string& s, float clickX, float textX) {
    if (s.empty())
        return 0;
    size_t best = 0;
    float bestDist = std::fabs(clickX - textX);
    size_t pos = 0;
    while (pos < s.size()) {
        size_t nx = pos + 1;
        while (nx < s.size() && ((unsigned char)s[nx] & 0xC0) == 0x80)
            ++nx;
        float w = g.textWidth(s.substr(0, nx), SEARCH_STYLE);
        float d = std::fabs(clickX - (textX + w));
        if (d < bestDist) {
            bestDist = d;
            best = nx;
        }
        pos = nx;
    }
    return best;
}

}  // namespace

void paintPalette(App& app, Ui& ui, const Palette& t, float w, float h) {
    Gfx& g = *ui.g;
    g_paletteUi = &ui;

    std::vector<PaletteItem> results = buildResults(app);
    const int n = (int)results.size();

    // Autofocus: the search field is the only focusable control in the palette, so focus lands
    // there on open and returns after clicks on the panel chrome. While a mouse button is held
    // (ui.active is set — e.g. pressing on the scrim or the clear button) focus is left alone so
    // closing the palette does not leave a stale "palette-query" focus behind.
    if (ui.active.empty() && ui.focus != "palette-query")
        ui.focus = "palette-query";

    // Editing the query resets the highlight to the first row (Rust palette_changed()).
    if (!g_haveLastQuery || g_lastQuery != app.palette.query) {
        g_lastQuery = app.palette.query;
        g_haveLastQuery = true;
        app.palette.selected = 0;
        g_revealSelected = true;
    }

    if (n > 0)
        app.palette.selected = std::clamp(app.palette.selected, 0, n - 1);
    else
        app.palette.selected = 0;
    const int sel = app.palette.selected;

    // Geometry. The panel is 640 wide, top-anchored at y=76, and centred horizontally.
    const float pw = std::min(PANEL_W, w);
    const float px = (w - pw) * 0.5f;
    const float py = PANEL_TOP;
    const float contentH = n > 0 ? listContentH(n) : emptyContentH(g);
    const float viewportH = std::min(contentH, LIST_MAX_H);
    const float searchY = py;
    const float listY = searchY + SEARCH_H;
    const float footerY = listY + viewportH;
    const float panelH = SEARCH_H + viewportH + FOOTER_H;
    Rect panel(px, py, pw, panelH);
    Rect search(px, searchY, pw, SEARCH_H);
    Rect viewport(px, listY, pw, viewportH);
    Rect footer(px, footerY, pw, FOOTER_H);

    // Scroll-into-view for keyboard moves (only when requested, so the wheel can scroll freely).
    if (n > 0) {
        float maxOff = std::max(0.0f, contentH - viewportH);
        float off = std::clamp(ui.scrollOffsets["palette-list"], 0.0f, maxOff);
        if (g_revealSelected) {
            float top = rowContentTop(sel);
            float bottom = top + ROW_H;
            if (top < off)
                off = top;
            else if (bottom > off + viewportH)
                off = bottom - viewportH;
            ui.scrollOffsets["palette-list"] = std::clamp(off, 0.0f, maxOff);
        }
    }
    g_revealSelected = false;

    // Scrim, then the panel (registered so clicks on the panel chrome do not reach the scrim).
    widgets::scrim(g, Rect(0, 0, w, h), t);
    ui.hit("overlay:scrim", Rect(0, 0, w, h), false);

    g.shadow(panel, metrics::R_LG, 12.0f, t.shadow);
    g.fillRound(panel, metrics::R_LG, t.panel);
    g.strokeRound(panel, metrics::R_LG, t.overlay_border, 1.0f);
    ui.hit("palette:panel", panel, false);

    // ---- search row ----
    drawIcon(g, Icon::Search, Rect(search.x + 16.0f, search.cy() - 9.0f, 18.0f, 18.0f), t.muted);
    const float escW = widgets::kbdWidth(g, "Esc");
    const float escX = search.r() - 12.0f - escW;
    widgets::drawKbd(g, escX, search.cy() - 10.0f, "Esc", t);
    const float clearX = escX - 10.0f - 26.0f;
    Rect clearR(clearX, search.cy() - 13.0f, 26.0f, 26.0f);
    const float fieldX = search.x + 16.0f + 18.0f + 10.0f;
    Rect field(fieldX, search.cy() - 17.0f, std::max(40.0f, clearX - 10.0f - fieldX), 34.0f);

    {
        ui.bindInput("palette-query", &app.palette.query);
        const bool focused = ui.isFocus("palette-query");
        if (focused)
            ui.syncInputState();
        const std::string& query = app.palette.query;
        const float textX = field.x + 7.0f;
        const float avail = std::max(10.0f, field.w - 9.0f);
        if (focused) {
            Ui::InputPointer ip;
            if (ui.consumeInputPointer("palette-query", ip)) {
                float origin = textX - ui.inputScrollX;
                size_t pressPos = paletteCaretFromX(g, query, ip.pressX, origin);
                size_t dragPos = paletteCaretFromX(g, query, ip.x, origin);
                if (ip.dragging)
                    ui.setInputCaretAnchor(dragPos, pressPos);
                else
                    ui.setInputCaretAnchor(pressPos, pressPos);
            }
            size_t caret = ui.inputCaretPos();
            size_t anchor = ui.inputAnchorPos();
            float totalW = query.empty() ? 0.0f : g.textWidth(query, SEARCH_STYLE);
            float caretPx = caret == 0 ? 0.0f : g.textWidth(query.substr(0, caret), SEARCH_STYLE);
            float maxScroll = std::max(0.0f, totalW - avail + 2.0f);
            float s = ui.inputScrollX;
            if (caretPx > s + avail - 2.0f)
                s = caretPx - avail + 2.0f;
            else if (caretPx < s)
                s = caretPx;
            s = std::clamp(s, 0.0f, maxScroll);
            ui.inputScrollX = s;
            g.pushClip(Rect(field.x, field.y - 2.0f, field.w, field.h + 4.0f));
            if (query.empty()) {
                g.drawText(Rect(textX, field.y, avail, field.h), SEARCH_PLACEHOLDER, SEARCH_STYLE, t.faint,
                           HAlign::Left, VAlign::Middle, (unsigned)TextFlags::Ellipsis);
            } else {
                if (anchor != caret) {
                    size_t a = std::min(anchor, caret);
                    size_t b = std::max(anchor, caret);
                    float x0 = a == 0 ? 0.0f : g.textWidth(query.substr(0, a), SEARCH_STYLE);
                    float x1 = b == 0 ? 0.0f : g.textWidth(query.substr(0, b), SEARCH_STYLE);
                    g.fillRect(Rect(textX + x0 - s, field.cy() - 10.0f, std::max(0.0f, x1 - x0), 20.0f),
                               t.accent.withA(0.32f));
                }
                g.drawText(Rect(textX - s, field.y, totalW + 4.0f, field.h), query, SEARCH_STYLE, t.text, HAlign::Left,
                           VAlign::Middle);
            }
            g.fillRect(Rect(textX - s + caretPx, field.cy() - 9.0f, 1.5f, 18.0f), t.text);
            g.popClip();
        } else if (query.empty()) {
            g.drawText(Rect(field.x + 7.0f, field.y, std::max(20.0f, field.w - 7.0f), field.h), SEARCH_PLACEHOLDER,
                       SEARCH_STYLE, t.faint, HAlign::Left, VAlign::Middle, (unsigned)TextFlags::Ellipsis);
        } else {
            float tw = g.textWidth(query, SEARCH_STYLE);
            float shift = tw > avail ? tw - avail : 0.0f;
            g.pushClip(Rect(field.x, field.y - 2.0f, field.w, field.h + 4.0f));
            g.drawText(Rect(textX - shift, field.y, tw + 4.0f, field.h), query, SEARCH_STYLE, t.text, HAlign::Left,
                       VAlign::Middle);
            g.popClip();
        }
        ui.hit("palette-query", Rect(field.x, search.y, field.w + 10.0f, search.h), true);
    }
    widgets::iconBtn(ui, "palette:clear", clearR, Icon::X, IconBtnKind::Ghost, t, 13.0f);
    g.fillRect(Rect(px, searchY + SEARCH_H - 1.0f, pw, 1.0f), t.hairline_soft);

    // ---- results ----
    float off = ui.scrollBegin("palette-list", viewport, contentH);
    if (n == 0) {
        drawEmptyState(g, t, viewport, off, trim(app.palette.query));
    } else {
        for (int i = 0; i < n; ++i) {
            Rect row(px + LIST_PAD, viewport.y + rowContentTop(i) - off, pw - LIST_PAD * 2.0f, ROW_H);
            // Rows fully outside the viewport are neither drawn nor clickable.
            if (row.b() <= viewport.y || row.y >= viewport.b())
                continue;
            drawResultRow(ui, t, results[i], i, i == sel, row);
            float hitTop = std::max(row.y, viewport.y);
            float hitBottom = std::min(row.b(), viewport.b());
            ui.hit("palette:item:" + std::to_string(i), Rect(row.x, hitTop, row.w, hitBottom - hitTop));
        }
    }
    ui.scrollEnd();

    // ---- footer ----
    drawFooter(g, t, footer, n);
}

bool cmdPalette(App& app, const std::string& id) {
    // Only act while the palette is actually open, so a stale "submit:palette-query" from the
    // shell can never run a row.
    if (app.overlay != Overlay::Palette)
        return false;

    if (id == "submit:palette-query" || id == "palette:run") {
        runSelected(app);
        return true;
    }
    if (id == "palette:clear") {
        app.palette.query.clear();
        app.palette.selected = 0;
        return true;
    }
    if (id == "palette:up" || id == "palette:down") {
        std::vector<PaletteItem> results = buildResults(app);
        int n = (int)results.size();
        if (n == 0) {
            app.palette.selected = 0;
            return true;
        }
        int cur = std::clamp(app.palette.selected, 0, n - 1);
        int next = ((cur + (id == "palette:up" ? -1 : 1)) % n + n) % n;
        app.palette.selected = next;
        g_revealSelected = true;
        return true;
    }
    if (id == "palette:panel")
        return true;
    if (id.rfind("palette:item:", 0) == 0) {
        int idx = -1;
        try {
            idx = std::stoi(id.substr(13));
        } catch (...) {
            idx = -1;
        }
        std::vector<PaletteItem> results = buildResults(app);
        if (idx >= 0 && idx < (int)results.size()) {
            app.palette.selected = idx;
            runItem(app, results[idx]);
        }
        return true;
    }
    if (id.rfind("palette:act:", 0) == 0) {
        int ai = actionIndex(id.substr(12));
        if (ai >= 0)
            runAction(app, ai);
        return true;
    }
    return false;
}
