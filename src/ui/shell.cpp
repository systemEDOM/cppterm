#include "app/app.h"
#include "ui/screen_helpers.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

using namespace cppterm::ui;

namespace {
bool hostOpen(const App& app, const std::string& hostId, bool& connected, bool& connecting) {
    bool open = false;
    connected = false;
    connecting = false;
    for (auto& t : app.tabs) {
        if (t.profile.host_id && *t.profile.host_id == hostId) {
            open = true;
            if (t.status == ConnStatus::Connected)
                connected = true;
            if (t.status == ConnStatus::Connecting || t.status == ConnStatus::WaitingHostKey)
                connecting = true;
        }
    }
    return open;
}

Color statusColor(const Palette& t, ConnStatus s) {
    switch (s) {
        case ConnStatus::Connected:
            return t.success;
        case ConnStatus::Connecting:
        case ConnStatus::WaitingHostKey:
            return t.accent;
        case ConnStatus::Disconnected:
            return t.muted;
        case ConnStatus::Failed:
            return t.danger;
    }
    return t.muted;
}

std::string paneStatusWord(ConnStatus s) {
    switch (s) {
        case ConnStatus::Connected:
            return "Connected";
        case ConnStatus::Connecting:
            return "Connecting";
        case ConnStatus::WaitingHostKey:
            return "Host key";
        case ConnStatus::Disconnected:
            return "Disconnected";
        case ConnStatus::Failed:
            return "Failed";
    }
    return "";
}

std::string statusBarWord(ConnStatus s) {
    switch (s) {
        case ConnStatus::Connected:
            return "Connected";
        case ConnStatus::Connecting:
            return "Connecting…";
        case ConnStatus::WaitingHostKey:
            return "Waiting for host key…";
        case ConnStatus::Disconnected:
            return "Disconnected";
        case ConnStatus::Failed:
            return "Connection failed";
    }
    return "";
}

// `W` is the live sidebar width (resizable between SIDEBAR_MIN_W and SIDEBAR_MAX_W); all internal
// geometry flows from it. The default is metrics::SIDEBAR_W.
void paintSidebar(App& app, Ui& ui, const Palette& t, float W, float h) {
    Gfx& g = *ui.g;
    Palette tsb = t.sidebar();
    g.fillRect(Rect(0, 0, W, h), tsb.bg);
    g.fillRect(Rect(W - 1.0f, 0, 1.0f, h), tsb.hairline);

    // Header (54). Narrow sidebars drop the "by OmSoft" tag rather than run it into the button.
    drawBrandMark(g, Rect(14.0f, 13.0f, 28.0f, 28.0f), Color::hex(0xFFFFFF), brandAzureBright());
    float brandW = g.drawTextAt(50.0f, 16.0f, "CppTerm", ts::BRAND, tsb.text);
    float collapseX = W - 8.0f - 30.0f;
    float subX = 50.0f + brandW + 5.0f;
    float subW = std::min(90.0f, collapseX - 6.0f - subX);
    // Narrow sidebars drop the tag instead of clipping it against the collapse button.
    if (subW >= g.textWidth("by OmSoft", ts::LABEL))
        g.drawText(Rect(subX, 19.0f, subW, ts::LABEL.lh), "by OmSoft", ts::LABEL, tsb.muted, HAlign::Left,
                   VAlign::Middle);
    widgets::iconBtn(ui, "collapse-sidebar", Rect(collapseX, 12.0f, 30.0f, 30.0f), Icon::PanelLeft, IconBtnKind::Ghost,
                     tsb, 17.0f);

    // Search trigger (36)
    {
        Rect r(14.0f, 54.0f, W - 28.0f, 36.0f);
        bool hover = ui.isHot("search-trigger"), press = ui.isActive("search-trigger");
        g.fillRound(r, metrics::R_SM, press ? tsb.press : hover ? tsb.raised : tsb.input_bg);
        g.strokeRound(r, metrics::R_SM, tsb.hairline, 1.0f);
        drawIcon(g, Icon::Search, Rect(r.x + 10.0f, r.cy() - 7.5f, 15.0f, 15.0f), tsb.muted);
        g.drawText(Rect(r.x + 33.0f, r.y, r.w - 33.0f - 68.0f, r.h), "Search or connect…", ts::BODY, tsb.faint,
                   HAlign::Left, VAlign::Middle, (unsigned)TextFlags::Ellipsis);
        float kw = widgets::kbdWidth(g, "Ctrl K");
        widgets::drawKbd(g, r.r() - 10.0f - kw, r.cy() - 10.0f, "Ctrl K", tsb);
        ui.hit("search-trigger", r);
    }

    // Hosts header
    float y = 100.0f;
    {
        std::string label = "Hosts · " + std::to_string(app.data.hosts.size());
        g.drawText(Rect(14.0f, y, 160.0f, 28.0f), label, ts::LABEL, tsb.muted, HAlign::Left, VAlign::Middle);
        if (!app.data.hosts.empty()) {
            float bw = widgets::btnWidth(ui, "New host", true, true);
            widgets::btn(ui, "new-host", Rect(W - 10.0f - bw, y, bw, 28.0f), "New host", BtnKind::Primary, tsb, true,
                         true, Icon::Plus, 14.0f);
        }
        y += 36.0f;
    }

    // Filter chips (only when hosts exist)
    if (!app.data.hosts.empty()) {
        struct ChipDef {
            std::string id, label;
            bool selected;
        };
        std::vector<ChipDef> chips;
        chips.push_back({"filter:all", "All", app.sidebarFilter.kind == SidebarFilter::All});
        chips.push_back({"filter:fav", "Favorites", app.sidebarFilter.kind == SidebarFilter::Favorites});
        for (auto& gr : app.data.groups)
            chips.push_back({"filter:g:" + gr.id, gr.name,
                             app.sidebarFilter.kind == SidebarFilter::Group && app.sidebarFilter.groupId == gr.id});
        float cx = 14.0f, cy = y;
        const float gapX = 6.0f, gapY = 6.0f, maxX = W - 14.0f;
        for (auto& c : chips) {
            float cw = widgets::chipWidth(ui, c.label);
            if (cx + cw > maxX && cx > 14.0f) {
                cx = 14.0f;
                cy += 24.0f + gapY;
            }
            widgets::filterChip(ui, c.id, cx, cy, c.label, c.selected, tsb);
            cx += cw + gapX;
            if (cx > maxX) {
                cx = 14.0f;
                cy += 24.0f + gapY;
            }
        }
        y = cy + 24.0f + 10.0f;
    }

    // Tools footer geometry (bottom)
    float toolsTop = h - 45.0f;
    g.fillRect(Rect(0, toolsTop, W - 1.0f, 1.0f), tsb.hairline);

    // Host list viewport
    Rect view(0, y, W - 1.0f, std::max(0.0f, toolsTop - y));
    auto matches = [&](const Host& host) {
        switch (app.sidebarFilter.kind) {
            case SidebarFilter::All:
                return true;
            case SidebarFilter::Favorites:
                return host.favorite;
            case SidebarFilter::Group:
                return host.group_id && *host.group_id == app.sidebarFilter.groupId;
        }
        return true;
    };

    if (app.data.hosts.empty()) {
        // Empty hosts state
        float cx = W * 0.5f;
        float yy = view.y + 28.0f;
        Rect tile(cx - 22.0f, yy, 44.0f, 44.0f);
        g.fillRound(tile, metrics::R_LG, tsb.raised);
        g.strokeRound(tile, metrics::R_LG, tsb.hairline, 1.0f);
        drawIcon(g, Icon::Server, Rect(tile.cx() - 11.0f, tile.cy() - 11.0f, 22.0f, 22.0f), tsb.muted);
        yy += 44.0f + 8.0f;
        g.drawText(Rect(14.0f, yy, W - 28.0f, 19.0f), "No hosts yet", ts::BODY_MEDIUM, tsb.text_soft, HAlign::Center,
                   VAlign::Middle);
        yy += 19.0f + 8.0f;
        std::string sub = "Add a host, or import an export to fill your sidebar.";
        float sh = wrapH(g, sub, ts::SMALL, W - 28.0f);
        g.drawText(Rect(14.0f, yy, W - 28.0f, sh + 1.0f), sub, ts::SMALL, tsb.muted, HAlign::Center, VAlign::Top,
                   (unsigned)TextFlags::Wrap);
        yy += sh + 8.0f + 2.0f;
        float bw = widgets::btnWidth(ui, "Add host", true, true);
        widgets::btn(ui, "empty-add-host", Rect(cx - bw * 0.5f, yy, bw, 28.0f), "Add host", BtnKind::Primary, tsb, true,
                     true, Icon::Plus, 14.0f);
        return;
    }

    // Build flat list of draw items to measure total height for scrolling.
    // kind: 0 = group header, 1 = host row, 2 = identity sub-row (shown for expanded multi-user hosts)
    struct Item {
        int kind;
        const Host* host;
        const HostIdentity* ident;
        std::string text;
        int count;
    };
    auto itemHeight = [](int kind) {
        return kind == 0 ? 31.0f : kind == 2 ? 30.0f : 52.0f;
    };
    std::vector<Item> items;
    int shown = 0;
    auto appendHost = [&](const Host* host) {
        items.push_back({1, host, nullptr, "", 0});
        ++shown;
        if (host->identities.size() > 1 && app.expandedHosts.count(host->id)) {
            for (const auto& ident : host->identities)
                items.push_back({2, host, &ident, "", 0});
        }
    };
    for (auto& gr : app.data.groups) {
        std::vector<const Host*> hs;
        for (auto& host : app.data.hosts)
            if (host.group_id && *host.group_id == gr.id && matches(host))
                hs.push_back(&host);
        if (hs.empty())
            continue;
        items.push_back({0, nullptr, nullptr, gr.name, (int)hs.size()});
        for (auto* host : hs)
            appendHost(host);
    }
    {
        std::vector<const Host*> hs;
        for (auto& host : app.data.hosts)
            if (!host.group_id && matches(host))
                hs.push_back(&host);
        if (!hs.empty()) {
            items.push_back({0, nullptr, nullptr, "Ungrouped", (int)hs.size()});
            for (auto* host : hs)
                appendHost(host);
        }
    }
    if (shown == 0) {
        float yy = view.y + 26.0f;
        g.drawText(Rect(14.0f, yy, W - 28.0f, 19.0f), "Nothing here yet", ts::BODY_MEDIUM, tsb.text_soft,
                   HAlign::Center, VAlign::Middle);
        yy += 19.0f + 8.0f;
        g.drawText(Rect(14.0f, yy, W - 28.0f, 17.0f), "No hosts match this filter.", ts::SMALL, tsb.muted,
                   HAlign::Center, VAlign::Middle);
        yy += 17.0f + 8.0f;
        float bw = widgets::btnWidth(ui, "Show all hosts", true, false);
        widgets::btn(ui, "filter:all", Rect((W - bw) * 0.5f, yy, bw, 28.0f), "Show all hosts", BtnKind::Subtle, tsb,
                     true, true);
        return;
    }
    // total height with padding 8, gap 2
    float contentH = 16.0f;
    for (size_t i = 0; i < items.size(); ++i) {
        contentH += itemHeight(items[i].kind);
        if (i + 1 < items.size())
            contentH += 2.0f;
    }
    float off = ui.scrollBegin("sidebar-hosts", view, contentH);
    float x = 8.0f, wInner = W - 1.0f - 16.0f;
    float rowY = view.y + 8.0f - off;
    for (size_t i = 0; i < items.size(); ++i) {
        auto& it = items[i];
        if (it.kind == 0) {
            Rect hr(x, rowY + 10.0f, wInner, 17.0f);
            g.drawText(Rect(hr.x + 2.0f, hr.y, wInner - 40.0f, 17.0f), it.text, ts::SMALL_MEDIUM, tsb.muted,
                       HAlign::Left, VAlign::Middle);
            std::string cnt = std::to_string(it.count);
            g.drawText(Rect(hr.x + wInner - 50.0f, hr.y, 50.0f, 17.0f), cnt, ts::MONO_MICRO, tsb.faint, HAlign::Right,
                       VAlign::Middle);
            rowY += itemHeight(0) + 2.0f;
            continue;
        }
        if (it.kind == 2) {
            // Compact identity sub-row under an expanded multi-user host.
            const Host& host = *it.host;
            const HostIdentity& ident = *it.ident;
            Rect r(x + 22.0f, rowY, wInner - 22.0f, 30.0f);
            std::string rid = "host-identity:" + host.id + ":" + ident.id;
            bool hover = ui.isHot(rid), press = ui.isActive(rid);
            Tab* identTab = app.terminalTabForIdentity(host.id, ident.username);
            bool open = identTab != nullptr;
            bool conn = identTab && identTab->status == ConnStatus::Connected;
            bool connct = identTab && (identTab->status == ConnStatus::Connecting ||
                                       identTab->status == ConnStatus::WaitingHostKey);
            Tab* ft = app.focusedTab();
            bool focusedHere = ft && ft->profile.host_id && *ft->profile.host_id == host.id &&
                               equalsIgnoreCase(trim(ft->profile.username), trim(ident.username));
            Color fill = Color::transparent(), border = Color::transparent();
            if (focusedHere) {
                fill = press ? tsb.accent.withA(0.26f) : hover ? tsb.accent.withA(0.18f) : tsb.accent_soft;
                border = tsb.accent_line;
            } else if (open) {
                fill = press ? tsb.press : hover ? tsb.hover : tsb.raised;
            } else if (press)
                fill = tsb.press;
            else if (hover)
                fill = tsb.hover;
            if (fill.a > 0)
                g.fillRound(r, metrics::R_SM, fill);
            if (border.a > 0)
                g.strokeRound(r, metrics::R_SM, border, 1.0f);
            if (focusedHere)
                g.fillRound(Rect(r.x, r.y + 7.0f, 2.0f, r.h - 14.0f), 1.0f, tsb.accent);
            float dcx = r.x + 8.0f + 4.0f, dcy = r.cy();
            if (conn)
                g.fillCircle(dcx, dcy, 3.5f, tsb.success);
            else if (connct)
                g.fillCircle(dcx, dcy, 3.5f, tsb.accent);
            else {
                g.fillCircle(dcx, dcy, 3.0f, tsb.bg);
                g.strokeCircle(dcx, dcy, 2.5f, tsb.faint, 1.25f);
            }
            float tx = r.x + 8.0f + 8.0f + 6.0f;
            float right = r.r() - 8.0f;
            if (ident.is_default) {
                float bw = widgets::badgeWidth(g, "default");
                widgets::drawBadge(g, right - bw, r.cy() - 10.0f, "default", BadgeTone::Accent, tsb);
                right -= bw + 6.0f;
            }
            std::string authLabel = ident.auth_method == "agent" ? "agent"
                                    : ident.auth_method == "key" ? "key: " + app.data.keyName(ident.key_id)
                                                                 : "password";
            float authW = 0.0f;
            float userAvail = right - tx;
            if (userAvail > 40.0f) {
                float authFull = g.textWidth(authLabel, ts::MONO_MICRO);
                float room = std::min(authFull, std::min(110.0f, userAvail - 44.0f - 8.0f));
                if (room >= 34.0f)
                    authW = room;
            }
            float userW = std::max(0.0f, right - tx - (authW > 0.0f ? authW + 8.0f : 0.0f));
            g.drawText(Rect(tx, r.y, userW, r.h), ident.username, ts::SMALL_MEDIUM,
                       focusedHere ? tsb.text : tsb.text_soft, HAlign::Left, VAlign::Middle,
                       (unsigned)TextFlags::Ellipsis);
            if (authW > 0.0f) {
                g.drawText(Rect(right - authW, r.y, authW, r.h), authLabel, ts::MONO_MICRO, tsb.muted, HAlign::Right,
                           VAlign::Middle, (unsigned)TextFlags::Ellipsis);
            }
            hitClipped(ui, rid, r, view);
            rowY += itemHeight(2) + 2.0f;
            continue;
        }
        const Host& host = *it.host;
        Rect r(x, rowY, wInner, 52.0f);
        bool conn = false, connct = false;
        bool open = hostOpen(app, host.id, conn, connct);
        Tab* ft = app.focusedTab();
        bool focusedHere = ft && ft->profile.host_id && *ft->profile.host_id == host.id;
        std::string rowId = "host-row:" + host.id;
        bool hover = ui.isHot(rowId);
        Color fill = Color::transparent(), border = Color::transparent();
        if (focusedHere) {
            fill = tsb.accent_soft;
            border = tsb.accent_line;
            if (hover)
                fill = tsb.accent.withA(0.18f);
        } else if (open) {
            fill = tsb.raised;
            if (hover)
                fill = tsb.hover;
        } else if (hover)
            fill = tsb.hover;
        if (fill.a > 0)
            g.fillRound(r, metrics::R_MD, fill);
        if (border.a > 0)
            g.strokeRound(r, metrics::R_MD, border, 1.0f);
        if (focusedHere)
            g.fillRound(Rect(r.x, r.y + 9.0f, 2.0f, r.h - 18.0f), 1.0f, tsb.accent);
        // status dot
        float dcx = r.x + 6.0f + 6.0f, dcy = r.cy();
        if (conn)
            g.fillCircle(dcx, dcy, 4.0f, tsb.success);
        else if (connct)
            g.fillCircle(dcx, dcy, 4.0f, tsb.accent);
        else {
            g.fillCircle(dcx, dcy, 4.0f, tsb.bg);
            g.strokeCircle(dcx, dcy, 3.25f, tsb.faint, 1.5f);
        }
        // text (subtitle shows the default identity)
        const bool multi = host.identities.size() > 1;
        const bool expanded = multi && app.expandedHosts.count(host.id) > 0;
        const HostIdentity* hostIdent = host.defaultIdentity();
        float tx = r.x + 6.0f + 12.0f + 8.0f;
        float textW = r.w - (tx - r.x) - 60.0f - (multi ? 24.0f : 0.0f);
        g.drawText(Rect(tx, r.y + 8.0f, textW, ts::BODY_MEDIUM.lh), host.label, ts::BODY_MEDIUM, tsb.text, HAlign::Left,
                   VAlign::Middle, (unsigned)TextFlags::Ellipsis);
        g.drawText(Rect(tx, r.y + 27.0f, textW, ts::MONO_MICRO.lh),
                   hostTarget(host.hostname, host.port, hostIdent ? hostIdent->username : ""), ts::MONO_MICRO,
                   tsb.muted, HAlign::Left, VAlign::Middle, (unsigned)TextFlags::Ellipsis);
        // star / edit buttons (+ identities chevron for multi-user hosts)
        Rect starR(r.r() - 4.0f - 26.0f - 26.0f, r.cy() - 13.0f, 26.0f, 26.0f);
        Rect editR(r.r() - 4.0f - 26.0f, r.cy() - 13.0f, 26.0f, 26.0f);
        Rect chevR(starR.x - 24.0f, r.cy() - 13.0f, 24.0f, 26.0f);
        if (multi)
            widgets::iconBtn(ui, "host-identities:" + host.id, chevR, expanded ? Icon::ChevronDown : Icon::ChevronRight,
                             IconBtnKind::Ghost, tsb, 14.0f);
        widgets::iconBtn(ui, "host-star:" + host.id, starR, host.favorite ? Icon::StarFill : Icon::Star,
                         IconBtnKind::Ghost, tsb, 15.0f);
        if (host.favorite)
            drawIcon(g, Icon::StarFill, Rect(starR.x + 5.5f, starR.y + 5.5f, 15.0f, 15.0f), tsb.accent_text);
        widgets::iconBtn(ui, "host-edit:" + host.id, editR, Icon::Pencil, IconBtnKind::Ghost, tsb, 13.0f);
        ui.hit(rowId, r);
        // Re-register star/edit/chevron hits above row hit so they take precedence.
        if (multi)
            ui.hit("host-identities:" + host.id, chevR);
        ui.hit("host-star:" + host.id, starR);
        ui.hit("host-edit:" + host.id, editR);
        rowY += itemHeight(1) + 2.0f;
    }
    ui.scrollEnd();

    // Tools footer
    {
        Icon icons[6] = {Icon::Key, Icon::ShieldCheck, Icon::Snippets, Icon::Forward, Icon::Transfer, Icon::Sliders};
        const char* ids[6] = {"tool-keys",     "tool-known-hosts", "tool-snippets",
                              "tool-forwards", "tool-transfer",    "tool-settings"};
        float gap = (W - 20.0f - 6.0f * 30.0f) / 5.0f;
        for (int i = 0; i < 6; ++i) {
            bool active = false;
            switch (app.overlay) {
                case Overlay::Keychain:
                    active = i == 0;
                    break;
                case Overlay::KnownHosts:
                    active = i == 1;
                    break;
                case Overlay::Snippets:
                    active = i == 2;
                    break;
                case Overlay::Forwarding:
                    active = i == 3;
                    break;
                case Overlay::ImportExport:
                    active = i == 4;
                    break;
                case Overlay::Settings:
                    active = i == 5;
                    break;
                default:
                    break;
            }
            Rect r(10.0f + i * (30.0f + gap), toolsTop + 7.0f, 30.0f, 30.0f);
            widgets::iconBtn(ui, ids[i], r, icons[i], active ? IconBtnKind::Active : IconBtnKind::Ghost, tsb, 17.0f);
        }
    }
}

struct TabChipLayout {
    int tabId;
    Rect outer, chip, inner, close;
    float labelW = 0.0f;
    float sepW = 0.0f;
    float userW = 0.0f;
};

std::vector<TabChipLayout> tabChipLayouts(App& app, Ui& ui, float startX, float rightLimit) {
    std::vector<TabChipLayout> out;
    Gfx& g = *ui.g;
    const float maxTextW = 184.0f;
    const float maxLabelW = 128.0f;
    const float maxUserW = 96.0f;
    const std::string sep = " \xC2\xB7 ";
    float x = startX;
    for (auto& tb : app.tabs) {
        std::string user = trim(tb.profile.username);
        float labelW = std::min(g.textWidth(tb.profile.label, ts::BODY_MEDIUM), maxLabelW);
        float sepFull = user.empty() ? 0.0f : g.textWidth(sep, ts::SMALL);
        float userFull = user.empty() ? 0.0f : g.textWidth(user, ts::SMALL);
        float room = std::max(0.0f, maxTextW - labelW - sepFull);
        float userW = user.empty() ? 0.0f : std::min(userFull, std::min(room, maxUserW));
        float sepW = userW > 0.0f ? sepFull : 0.0f;
        if (sepW > 0.0f && userW < 12.0f) {
            sepW = 0.0f;
            userW = 0.0f;
        }
        float textW = labelW + sepW + userW;
        bool isSplit = app.splitTab && *app.splitTab == tb.id;
        float splitW = isSplit ? 12.0f + 5.0f : 0.0f;
        float w = 9.0f + 7.0f + 7.0f + textW + 5.0f + splitW + 24.0f + 4.0f;
        if (x + w > rightLimit - 180.0f && x > startX)
            break;
        TabChipLayout l;
        l.tabId = tb.id;
        l.outer = Rect(x, 5.0f, w, 34.0f);
        l.chip = Rect(x, 5.0f, w, 34.0f);
        l.inner = Rect(x, 5.0f, w, 32.0f);
        l.close = Rect(x + w - 4.0f - 24.0f, 10.0f, 24.0f, 24.0f);
        l.labelW = labelW;
        l.sepW = sepW;
        l.userW = userW;
        out.push_back(l);
        x += w + 4.0f;
    }
    return out;
}

void paintTabStrip(App& app, Ui& ui, const Palette& t, float mainX, float mainW) {
    Gfx& g = *ui.g;
    g.fillRect(Rect(mainX, 0, mainW, metrics::TAB_STRIP_H), t.bg);
    g.fillRect(Rect(mainX, metrics::TAB_STRIP_H - 1.0f, mainW, 1.0f), t.hairline);
    float x = mainX + 8.0f;
    if (app.sidebarCollapsed) {
        widgets::iconBtn(ui, "expand-sidebar", Rect(mainX + 8.0f, 7.0f, 30.0f, 30.0f), Icon::PanelLeft,
                         IconBtnKind::Ghost, t, 17.0f);
        x = mainX + 42.0f;
    }
    if (app.tabs.empty()) {
        g.drawText(Rect(x, 0, 140.0f, 44.0f), "No open sessions", ts::SMALL, t.muted, HAlign::Left, VAlign::Middle);
    }
    int activeChip = (app.focusPane == 1 && app.splitTab) ? *app.splitTab : app.activeTab.value_or(-1);
    auto chips = tabChipLayouts(app, ui, x, mainX + mainW);
    for (auto& l : chips) {
        Tab* tb = app.tabById(l.tabId);
        if (!tb)
            continue;
        bool active = l.tabId == activeChip;
        std::string tabHit = "tab:" + std::to_string(l.tabId);
        std::string closeHit = "tab-close:" + std::to_string(l.tabId);
        Color fill = active ? t.panel : Color::transparent();
        if (!active) {
            if (ui.isHot(tabHit) || ui.isHot(closeHit))
                fill = t.panel;
            if (ui.isActive(tabHit))
                fill = t.hover;
        }
        if (fill.a > 0)
            g.fillRound(l.outer, metrics::R_SM, fill);
        if (active)
            g.fillRound(Rect(l.outer.x, l.outer.y + l.outer.h - 2.0f, l.outer.w, 2.0f), 1.0f, t.accent);
        float cx = l.outer.x + 9.0f;
        g.fillCircle(cx + 3.5f, 22.0f, 3.5f, statusColor(t, tb->status));
        cx += 7.0f + 7.0f;
        g.drawText(Rect(cx, 5.0f, l.labelW + 1.0f, 32.0f), tb->profile.label, ts::BODY_MEDIUM,
                   active ? t.text : t.muted, HAlign::Left, VAlign::Middle, (unsigned)TextFlags::Ellipsis);
        cx += l.labelW;
        if (l.sepW > 0.0f) {
            g.drawText(Rect(cx, 5.0f, l.sepW + 1.0f, 32.0f), " \xC2\xB7 ", ts::SMALL, t.faint, HAlign::Left,
                       VAlign::Middle);
            cx += l.sepW;
            g.drawText(Rect(cx, 5.0f, l.userW + 1.0f, 32.0f), tb->profile.username, ts::SMALL,
                       active ? t.text_soft : t.muted, HAlign::Left, VAlign::Middle, (unsigned)TextFlags::Ellipsis);
            cx += l.userW;
        }
        cx += 5.0f;
        if (app.splitTab && *app.splitTab == l.tabId) {
            drawIcon(g, Icon::PanelRight, Rect(cx, 15.5f, 12.0f, 12.0f), active ? t.accent_text : t.muted);
            cx += 17.0f;
        }
        widgets::iconBtn(ui, closeHit, l.close, Icon::X, IconBtnKind::Ghost, t, 12.0f);
        ui.hit(tabHit, Rect(l.outer.x, l.outer.y, l.outer.w - 28.0f, l.outer.h));
        ui.hit(closeHit, l.close);
    }
    // Right action group
    float end = mainX + mainW - 10.0f;
    float by = 8.0f;
    bool hasTabs = !app.tabs.empty();
    bool filesOpen = app.filesDock || app.view == MainView::Sftp;
    {
        float bw = widgets::btnWidth(ui, "Split", true, true);
        Rect r(end - bw, by, bw, 28.0f);
        BtnKind kind = (app.splitTab || app.filesDock) ? BtnKind::Active : hasTabs ? BtnKind::Subtle : BtnKind::Subtle;
        widgets::btn(ui, "split-action", r, "Split", kind, t, true, hasTabs, Icon::PanelRight, 14.0f);
        end = r.x - 4.0f;
    }
    {
        float bw = widgets::btnWidth(ui, "Files", true, true);
        Rect r(end - bw, by, bw, 28.0f);
        BtnKind kind = filesOpen ? BtnKind::Active : hasTabs ? BtnKind::Subtle : BtnKind::Subtle;
        widgets::btn(ui, "files-action", r, "Files", kind, t, true, hasTabs, Icon::Folder, 14.0f);
        end = r.x - 8.0f;
    }
    g.fillRect(Rect(end - 1.0f, 13.0f, 1.0f, 18.0f), t.hairline_soft);
    end -= 8.0f;
    widgets::iconBtn(ui, "quick-connect", Rect(end - 30.0f, 7.0f, 30.0f, 30.0f), Icon::Plus, IconBtnKind::Ghost, t,
                     17.0f);
}

void paintEmptyStates(App& app, Ui& ui, const Palette& t, Rect area) {
    Gfx& g = *ui.g;
    g.fillRect(area, t.bg);
    bool noHosts = app.data.hosts.empty();
    // Measure total height
    float bodyW = std::min(440.0f, area.w - 64.0f);
    std::string title = noHosts ? "Add your first host" : "No open session";
    std::string body = noHosts ? "No hosts yet. Add one by hand, or import an export from another CppTerm device. "
                                 "Everything stays in your local vault."
                               : "Choose a host from the sidebar, or search with Ctrl K. Sessions open in tabs and "
                                 "keep running while you switch.";
    float bodyH = wrapH(g, body, ts::BODY, bodyW);
    float tile = 64.0f;
    float totalH = tile + 10.0f + ts::H1.lh + 6.0f + bodyH + 10.0f + 32.0f + 7.0f + 20.0f;
    std::vector<Host*> favs;
    for (auto& hh : app.data.hosts)
        if (hh.favorite)
            favs.push_back(&hh);
    if (!noHosts && !favs.empty())
        totalH += 16.0f + 17.0f + 8.0f + 28.0f;
    float cx = area.cx();
    float y = area.y + std::max(16.0f, (area.h - totalH) * 0.5f);
    Rect tileR(cx - 32.0f, y, 64.0f, 64.0f);
    g.fillRound(tileR, 18.0f, t.panel);
    g.strokeRound(tileR, 18.0f, t.hairline, 1.0f);
    drawIcon(g, noHosts ? Icon::Server : Icon::Terminal, Rect(cx - 14.0f, y + 18.0f, 28.0f, 28.0f),
             noHosts ? t.accent_text : t.accent_text);
    y += tile + 10.0f;
    g.drawText(Rect(area.x + 24.0f, y, area.w - 48.0f, ts::H1.lh), title, ts::H1, t.text, HAlign::Center,
               VAlign::Middle);
    y += ts::H1.lh + 6.0f;
    g.drawText(Rect(cx - bodyW * 0.5f, y, bodyW, bodyH + 2.0f), body, ts::BODY, t.text_soft, HAlign::Center,
               VAlign::Top, (unsigned)TextFlags::Wrap);
    y += bodyH + 10.0f;
    if (noHosts) {
        float w1 = widgets::btnWidth(ui, "Add your first host", false, true);
        float w2 = widgets::btnWidth(ui, "Import an export", false, true);
        float totalW = w1 + 8.0f + w2;
        float sx = cx - totalW * 0.5f;
        widgets::btn(ui, "empty-add-host", Rect(sx, y, w1, 32.0f), "Add your first host", BtnKind::Primary, t, false,
                     true, Icon::Plus, 15.0f);
        widgets::btn(ui, "empty-import", Rect(sx + w1 + 8.0f, y, w2, 32.0f), "Import an export", BtnKind::Secondary, t,
                     false, true, Icon::Transfer, 15.0f);
        y += 32.0f + 7.0f;
        std::string hint = "creates a host from anywhere";
        float kw = widgets::kbdWidth(g, "Ctrl Shift N");
        float tw = g.textWidth(hint, ts::SMALL);
        float total = kw + 7.0f + tw;
        float hx = cx - total * 0.5f;
        widgets::drawKbd(g, hx, y, "Ctrl Shift N", t);
        g.drawText(Rect(hx + kw + 7.0f, y, tw + 2.0f, 20.0f), hint, ts::SMALL, t.muted, HAlign::Left, VAlign::Middle);
    } else {
        float w1 = widgets::btnWidth(ui, "Quick connect", false, true);
        float w2 = widgets::btnWidth(ui, "New host", false, true);
        float totalW = w1 + 8.0f + w2;
        float sx = cx - totalW * 0.5f;
        widgets::btn(ui, "empty-quick-connect", Rect(sx, y, w1, 32.0f), "Quick connect", BtnKind::Primary, t, false,
                     true, Icon::Bolt, 15.0f);
        widgets::btn(ui, "empty-new-host", Rect(sx + w1 + 8.0f, y, w2, 32.0f), "New host", BtnKind::Secondary, t, false,
                     true, Icon::Plus, 15.0f);
        y += 32.0f;
        if (!favs.empty()) {
            y += 16.0f;
            // Wrap favorite pills centered, max width 520.
            float maxW = std::min(520.0f, area.w - 64.0f);
            std::vector<std::pair<Host*, float>> pills;
            float rowW = 0.0f;
            float labelW = g.textWidth("Favorites", ts::LABEL);
            float curW = labelW + 8.0f;
            float lineW = curW;
            // simple single/two-line layout: compute row widths including pills
            struct Row {
                std::vector<std::pair<Host*, float>> pill;
                float width;
            };
            std::vector<Row> rows;
            Row row;
            row.width = curW;
            for (auto* hh : favs) {
                float pw = 10.0f + 6.0f + 6.0f + g.textWidth(hh->label, ts::SMALL_MEDIUM) + 10.0f;
                if (row.width + 6.0f + pw > maxW && !row.pill.empty()) {
                    rows.push_back(row);
                    row = Row{};
                    row.width = 0.0f;
                }
                row.pill.push_back({hh, pw});
                row.width += (row.pill.size() == 1 ? 0.0f : 6.0f) + pw;
            }
            if (!row.pill.empty())
                rows.push_back(row);
            for (size_t ri = 0; ri < rows.size(); ++ri) {
                float rw = rows[ri].width + (ri == 0 ? labelW + 8.0f : 0.0f);
                float rx = cx - rw * 0.5f;
                if (ri == 0) {
                    g.drawText(Rect(rx, y, labelW + 2.0f, 28.0f), "Favorites", ts::LABEL, t.muted, HAlign::Left,
                               VAlign::Middle);
                    rx += labelW + 8.0f;
                }
                for (auto& pp : rows[ri].pill) {
                    Rect pr(rx, y, pp.second, 28.0f);
                    std::string id = "empty-fav:" + pp.first->id;
                    bool hover = ui.isHot(id);
                    g.fillRound(pr, 14.0f, hover ? t.raised : t.panel);
                    g.strokeRound(pr, 14.0f, t.hairline, 1.0f);
                    g.fillCircle(pr.x + 10.0f + 3.0f, pr.cy(), 3.0f, t.accent);
                    g.drawText(Rect(pr.x + 10.0f + 6.0f + 6.0f, pr.y, pr.w - 26.0f, pr.h), pp.first->label,
                               ts::SMALL_MEDIUM, t.text, HAlign::Left, VAlign::Middle);
                    ui.hit(id, pr);
                    rx += pp.second + 6.0f;
                }
                y += 28.0f + (ri + 1 < rows.size() ? 6.0f : 0.0f);
            }
        }
    }
}

void paintSplitPane(App& app, Ui& ui, const Palette& t, Tab& tab, Rect area, bool focused) {
    Gfx& g = *ui.g;
    g.fillRect(area, t.term_bg);
    Rect head(area.x, area.y, area.w, 28.0f);
    g.fillRect(head, t.term_bg_soft);
    if (focused)
        g.fillRect(Rect(head.x, head.y, head.w, 2.0f), t.accent);
    std::string paneHit = "pane-focus:" + std::to_string(tab.id);
    // status dot
    g.fillCircle(head.x + 12.0f + 3.0f, head.cy(), 3.0f, statusColor(t, tab.status));
    float lx = head.x + 12.0f + 6.0f + 7.0f;
    std::string closeHit = "tab-close:" + std::to_string(tab.id);
    Rect closeR(head.r() - 4.0f - 24.0f, head.y + 2.0f, 24.0f, 24.0f);
    // status word right aligned before close
    std::string word = paneStatusWord(tab.status);
    float wordW = g.textWidth(word, ts::MICRO);
    g.drawText(Rect(closeR.x - 7.0f - wordW - 2.0f, head.y, wordW + 2.0f, head.h), word, ts::MICRO, t.term_dim,
               HAlign::Right, VAlign::Middle);
    float rightEdge = closeR.x - 7.0f - wordW - 7.0f;
    // target on the right-ish: label max 160, target after; compute sizes
    std::string label = tab.profile.label;
    float labelW = std::min(g.textWidth(label, ts::SMALL_MEDIUM), 160.0f);
    g.drawText(Rect(lx, head.y, labelW + 2.0f, head.h), label, ts::SMALL_MEDIUM, t.term_white, HAlign::Left,
               VAlign::Middle, (unsigned)TextFlags::Ellipsis);
    std::string target = tab.profile.targetFull();
    float targetAvail = rightEdge - (lx + labelW + 7.0f);
    if (targetAvail > 20.0f) {
        g.drawText(Rect(lx + labelW + 7.0f, head.y, targetAvail, head.h), target, ts::MONO_MICRO, t.term_dim,
                   HAlign::Left, VAlign::Middle, (unsigned)TextFlags::Ellipsis);
    }
    widgets::iconBtn(ui, closeHit, closeR, Icon::X, IconBtnKind::Ghost, t, 12.0f);
    ui.hit(paneHit, head);
    ui.hit(closeHit, closeR);
    Rect body(area.x, area.y + 28.0f, area.w, area.h - 28.0f);
    paintTerminalSurface(app, ui, t, tab, body, focused, true);
}

void paintTerminalArea(App& app, Ui& ui, const Palette& t, Rect area) {
    Gfx& g = *ui.g;
    if (app.tabs.empty()) {
        paintEmptyStates(app, ui, t, area);
        return;
    }
    Tab* a = app.activeTabPtr();
    Tab* b = app.splitTabPtr();
    if (a && b && a != b) {
        float leftW = std::floor((area.w - 1.0f) * 0.5f);
        Rect la(area.x, area.y, leftW, area.h);
        g.fillRect(Rect(area.x + leftW, area.y, 1.0f, area.h), t.term_line);
        Rect rb(area.x + leftW + 1.0f, area.y, area.w - leftW - 1.0f, area.h);
        paintSplitPane(app, ui, t, *a, la, app.focusPane == 0);
        paintSplitPane(app, ui, t, *b, rb, app.focusPane == 1);
    } else {
        Tab* t0 = a ? a : b;
        if (!t0) {
            paintEmptyStates(app, ui, t, area);
            return;
        }
        paintTerminalSurface(app, ui, t, *t0, area, true, true);
    }
}

void paintStatusBar(App& app, Ui& ui, const Palette& t, float w, float y) {
    Gfx& g = *ui.g;
    Rect bar(0, y, w, metrics::STATUS_H);
    g.fillRect(bar, t.bar);
    g.fillRect(Rect(0, y, w, 1.0f), t.hairline);
    float cy = bar.cy();
    Tab* tb = app.focusedTab();
    if (tb) {
        float x = 12.0f;
        g.fillCircle(x + 3.5f, cy, 3.5f, statusColor(t, tb->status));
        x += 7.0f + 9.0f;
        std::string target = tb->profile.targetFull();
        float maxTarget = 230.0f;
        float tw = std::min(g.textWidth(target, ts::MONO_MICRO), maxTarget);
        g.drawText(Rect(x, y, tw + 2.0f, bar.h), target, ts::MONO_MICRO, t.text_soft, HAlign::Left, VAlign::Middle,
                   (unsigned)TextFlags::Ellipsis);
        x += tw + 9.0f;
        std::string word = statusBarWord(tb->status);
        Color sc = tb->status == ConnStatus::Connected      ? t.success_text
                   : tb->status == ConnStatus::Disconnected ? t.muted
                   : tb->status == ConnStatus::Failed       ? t.danger_text
                                                            : t.accent_text;
        float ww = g.textWidth(word, ts::SMALL);
        g.drawText(Rect(x, y, ww + 2.0f, bar.h), word, ts::SMALL, sc, HAlign::Left, VAlign::Middle);
        x += ww + 9.0f;
        g.fillRect(Rect(x, cy - 6.0f, 1.0f, 12.0f), t.hairline_soft);
        x += 1.0f + 9.0f;
        auto dims = tb->dims();
        std::string grid = std::to_string(dims.first) + " × " + std::to_string(dims.second);
        float gw = g.textWidth(grid, ts::MONO_MICRO);
        g.drawText(Rect(x, y, gw + 2.0f, bar.h), grid, ts::MONO_MICRO, t.muted, HAlign::Left, VAlign::Middle);
        x += gw + 9.0f;
        if (!tb->live && tb->status == ConnStatus::Connected) {
            g.fillRect(Rect(x, cy - 6.0f, 1.0f, 12.0f), t.hairline_soft);
            x += 1.0f + 9.0f;
            std::string rtt = "RTT " + std::to_string(app.rttFor(*tb)) + " ms";
            g.drawText(Rect(x, y, g.textWidth(rtt, ts::MONO_MICRO) + 2.0f, bar.h), rtt, ts::MONO_MICRO, t.muted,
                       HAlign::Left, VAlign::Middle);
        }
    } else {
        g.drawText(Rect(12.0f, y, 260.0f, bar.h), "No active session", ts::SMALL, t.muted, HAlign::Left,
                   VAlign::Middle);
    }
    // Right group
    float rx = w - 6.0f;
    widgets::iconBtn(ui, "tool-settings", Rect(rx - 28.0f, cy - 14.0f, 28.0f, 28.0f), Icon::Sliders, IconBtnKind::Ghost,
                     t, 15.0f);
    rx -= 28.0f + 4.0f;
    widgets::iconBtn(ui, "toggle-theme", Rect(rx - 28.0f, cy - 14.0f, 28.0f, 28.0f),
                     app.resolvedDark() ? Icon::Sun : Icon::Moon, IconBtnKind::Ghost, t, 15.0f);
    rx -= 28.0f + 4.0f;
    {
        float bw = widgets::btnWidth(ui, "Lock vault", true, true);
        Rect r(rx - bw, cy - 14.0f, bw, 28.0f);
        widgets::btn(ui, "lock-vault", r, "Lock vault", BtnKind::Ghost, t, true, true, Icon::Lock, 14.0f);
        rx = r.x - 4.0f;
    }
    int fwd = app.fwdActiveCount();
    if (fwd > 0) {
        std::string label = std::to_string(fwd) + " active";
        float tw = g.textWidth(label, ts::SMALL_MEDIUM);
        Rect r(rx - (13.0f + 5.0f + tw + 14.0f), cy - 12.0f, 13.0f + 5.0f + tw + 14.0f, 24.0f);
        if (ui.isHot("status-forwards"))
            ui.g->fillRound(r, metrics::R_XS, t.hover);
        drawIcon(g, Icon::Forward, Rect(r.x + 7.0f, cy - 6.5f, 13.0f, 13.0f), t.accent_text);
        g.drawText(Rect(r.x + 7.0f + 13.0f + 5.0f, r.y, tw + 2.0f, r.h), label, ts::SMALL_MEDIUM, t.accent_text,
                   HAlign::Left, VAlign::Middle);
        ui.hit("status-forwards", r);
    }
}

// ---- Resize handle affordances ----
// At rest both handles show a quiet hint: a small centered grip pill on an accent seam that fades
// out within ~50 px of the pill, so the affordance is discoverable without adding clutter along the
// full height. Hovering or dragging amplifies it to a full-height accent hairline with a soft glow,
// a larger grip pill and the resize cursor. A small badge reports the width while dragging.

// Resting-state grip: shared by the sidebar edge and the Files dock divider so they read as siblings.
constexpr float RESIZE_REST_GRIP_W = 3.0f;       // hover 4-5 px, drag 4-5 px
constexpr float RESIZE_REST_GRIP_H = 26.0f;      // hover 40 px, drag 56 px
constexpr float RESIZE_REST_GRIP_A = 0.45f;      // hover 0.8, drag 1.0
constexpr float RESIZE_REST_SEAM_REACH = 48.0f;  // seam glow fades to 0 this far above/below the grip
constexpr float RESIZE_REST_SEAM_A = 0.55f;      // accent strength where the seam meets the grip

// Fades a 1px accent seam in and out around the grip so the resting hint stays local to the middle.
void paintRestSeam(Gfx& g, float x, float cy, float reach, Color accent) {
    if (reach <= 0.0f)
        return;
    g.linearGradient(Rect(x, cy - reach, 1.0f, reach), accent.withA(0.0f), accent.withA(RESIZE_REST_SEAM_A));
    g.linearGradient(Rect(x, cy, 1.0f, reach), accent.withA(RESIZE_REST_SEAM_A), accent.withA(0.0f));
}

// Floating width readout that follows the pointer while a divider is dragged.
void paintResizeBadge(Gfx& g, const Palette& t, float anchorX, float pointerY, const std::string& label, float w,
                      float h) {
    float tw = g.textWidth(label, ts::MICRO);
    float bw = 12.0f + tw + 12.0f, bh = 24.0f;
    float x = std::clamp(anchorX - bw * 0.5f, 8.0f, std::max(8.0f, w - bw - 8.0f));
    float y = std::clamp(pointerY + 22.0f, 8.0f, std::max(8.0f, h - bh - 8.0f));
    Rect r(x, y, bw, bh);
    g.shadow(r, metrics::R_SM, 2.0f, t.shadow_soft);
    g.fillRound(r, metrics::R_SM, t.panel);
    g.strokeRound(r, metrics::R_SM, t.accent_line, 1.0f);
    g.drawText(r, label, ts::MICRO, t.text, HAlign::Center, VAlign::Middle);
}

// Sidebar right edge: 8px grab zone kept inside the sidebar so the terminal never loses clicks.
void paintSidebarResize(App& app, Ui& ui, const Palette& t, float sideW, float bodyH) {
    if (app.sidebarCollapsed || sideW <= 0.0f || bodyH <= 0.0f)
        return;
    Gfx& g = *ui.g;
    const std::string id = "sidebar:resize";
    bool dragging = app.shellDrag == ShellDrag::Sidebar;
    bool hover = !dragging && ui.isHot(id) && app.overlay == Overlay::None && !app.updater.restartConfirm;
    ui.hit(id, Rect(sideW - 8.0f, 0.0f, 8.0f, bodyH), false, UiCursor::ResizeH);
    Palette tsb = t.sidebar();  // the sidebar keeps its navy palette in both themes
    Color accent = tsb.accent;
    if (!dragging && !hover) {
        // Quiet resting hint: a small grip pill centered on the edge inside a short accent seam.
        const float cy = bodyH * 0.5f;
        paintRestSeam(g, sideW - 1.0f, cy, std::min(RESIZE_REST_SEAM_REACH, bodyH * 0.5f), accent);
        g.fillRound(Rect(sideW - 2.0f, cy - RESIZE_REST_GRIP_H * 0.5f, RESIZE_REST_GRIP_W, RESIZE_REST_GRIP_H), 1.5f,
                    accent.withA(RESIZE_REST_GRIP_A));
        return;
    }
    float glowW = dragging ? 6.0f : 3.0f;
    g.fillRect(Rect(sideW - 2.0f - glowW, 0.0f, glowW, bodyH), accent.withA(dragging ? 0.16f : 0.08f));
    g.fillRect(Rect(sideW - 2.0f, 0.0f, 2.0f, bodyH), dragging ? accent : accent.withA(0.65f));
    // Centered grip pill: the cue that this edge can be dragged.
    float gripH = dragging ? 56.0f : 40.0f;
    g.fillRound(Rect(sideW - 3.0f, bodyH * 0.5f - gripH * 0.5f, 5.0f, gripH), 2.5f,
                dragging ? accent : accent.withA(0.8f));
    if (dragging)
        paintResizeBadge(g, t, sideW, ui.my,
                         "Sidebar " + std::to_string((int)std::lround(app.effectiveSidebarWidth(app.viewportW))) +
                             " px",
                         app.viewportW, app.viewportH);
}

// Terminal | Files dock divider: 9px grab zone straddling the 1px hairline.
void paintDockResize(App& app, Ui& ui, const Palette& t, Rect content, float dividerX) {
    if (content.h <= 0.0f)
        return;
    Gfx& g = *ui.g;
    const std::string id = "files-dock:resize";
    bool dragging = app.shellDrag == ShellDrag::Dock;
    bool hover = !dragging && ui.isHot(id) && app.overlay == Overlay::None && !app.updater.restartConfirm;
    ui.hit(id, Rect(dividerX - 4.0f, content.y, 9.0f, content.h), false, UiCursor::ResizeH);
    if (!dragging && !hover) {
        // Same resting hint as the sidebar edge, centered on the hairline between terminal and dock.
        const float cy = content.y + content.h * 0.5f;
        paintRestSeam(g, dividerX, cy, std::min(RESIZE_REST_SEAM_REACH, content.h * 0.5f), t.accent);
        g.fillRound(Rect(dividerX - 1.0f, cy - RESIZE_REST_GRIP_H * 0.5f, RESIZE_REST_GRIP_W, RESIZE_REST_GRIP_H), 1.5f,
                    t.accent.withA(RESIZE_REST_GRIP_A));
        return;
    }
    float glowW = dragging ? 5.0f : 2.0f;
    g.fillRect(Rect(dividerX - 1.0f - glowW, content.y, glowW, content.h), t.accent.withA(dragging ? 0.15f : 0.08f));
    g.fillRect(Rect(dividerX + 1.0f, content.y, glowW, content.h), t.accent.withA(dragging ? 0.15f : 0.08f));
    g.fillRect(Rect(dividerX, content.y, 2.0f, content.h), dragging ? t.accent : t.accent.withA(0.65f));
    float gripH = dragging ? 56.0f : 40.0f;
    g.fillRound(Rect(dividerX - 1.0f, content.y + content.h * 0.5f - gripH * 0.5f, 4.0f, gripH), 2.0f,
                dragging ? t.accent : t.accent.withA(0.8f));
    if (dragging) {
        float dockW = app.effectiveDockWidth(app.viewportW, app.mainWidthFor(app.viewportW));
        paintResizeBadge(g, t, dividerX + 1.0f, ui.my, "Files " + std::to_string((int)std::lround(dockW)) + " px",
                         app.viewportW, app.viewportH);
    }
}

}  // namespace

void paintToasts(App& app, Ui& ui, const Palette& t, float w, float h) {
    if (app.toasts.empty())
        return;
    Gfx& g = *ui.g;
    float ta = std::clamp(ui.toastAnim, 0.0f, 1.0f);
    bool layer = ta < 0.999f;
    if (layer)
        g.pushLayer(ta, 0.0f, (1.0f - ta) * 12.0f);
    float bottom = h - 16.0f;
    float maxTextW = 300.0f;
    for (int i = (int)app.toasts.size() - 1; i >= 0; --i) {
        const Toast& toast = app.toasts[i];
        float th = wrapH(g, toast.text, ts::SMALL_MEDIUM, maxTextW);
        float tw = std::min(g.textWidth(toast.text, ts::SMALL_MEDIUM), maxTextW);
        float cw = 12.0f + 16.0f + 9.0f + std::max(tw, 20.0f) + 12.0f;
        float ch = std::max(40.0f, 20.0f + th);
        float x = w - 16.0f - cw;
        float y = bottom - ch;
        Rect r(x, y, cw, ch);
        Color border = toast.kind == ToastKind::Success  ? t.success.withA(0.45f)
                       : toast.kind == ToastKind::Danger ? t.danger.withA(0.45f)
                                                         : t.hairline;
        Color iconCol = toast.kind == ToastKind::Success  ? t.success_text
                        : toast.kind == ToastKind::Danger ? t.danger_text
                                                          : t.focus;
        Icon icon = toast.kind == ToastKind::Success  ? Icon::Check
                    : toast.kind == ToastKind::Danger ? Icon::Warning
                                                      : Icon::Info;
        g.shadow(r, metrics::R_MD, 4.0f, t.shadow);
        g.fillRound(r, metrics::R_MD, t.panel);
        g.strokeRound(r, metrics::R_MD, border, 1.0f);
        drawIcon(g, icon, Rect(x + 12.0f, y + 11.0f, 16.0f, 16.0f), iconCol);
        g.drawText(Rect(x + 12.0f + 16.0f + 9.0f, y + 10.0f, maxTextW, th + 1.0f), toast.text, ts::SMALL_MEDIUM, t.text,
                   HAlign::Left, VAlign::Top, (unsigned)TextFlags::Wrap);
        bottom = y - 8.0f;
    }
    if (layer)
        g.popLayer();
}

void paintTabMenu(App& app, Ui& ui, const Palette& t, float w, float h) {
    Gfx& g = *ui.g;
    // Transparent scrim: catches clicks anywhere outside the menu so the popup dismisses.
    ui.hit("overlay:scrim", Rect(0, 0, w, h));
    if (app.tabMenu.tabId < 0)
        return;

    struct MenuItem {
        const char* id;
        const char* label;
        Icon icon;
    };
    const MenuItem items[] = {
        {"tab-menu:close", "Close", Icon::X},
        {"tab-menu:close-all", "Close all", Icon::X},
    };
    const float pw = 184.0f, pad = 6.0f, rowH = 32.0f, iconSize = 14.0f;
    const int count = (int)(sizeof(items) / sizeof(items[0]));
    const float ph = pad * 2.0f + rowH * (float)count;
    float px = std::clamp(app.tabMenu.x, 6.0f, std::max(6.0f, w - pw - 6.0f));
    float py = std::clamp(app.tabMenu.y, 6.0f, std::max(6.0f, h - ph - 6.0f));
    Rect panel(px, py, pw, ph);
    g.shadow(panel, metrics::R_MD, 6.0f, t.shadow);
    g.fillRound(panel, metrics::R_MD, t.panel);
    g.strokeRound(panel, metrics::R_MD, t.overlay_border, 1.0f);
    ui.hit("tab-menu:panel", panel);

    float y = py + pad;
    for (int i = 0; i < count; ++i) {
        const MenuItem& it = items[i];
        Rect r(px + pad, y, pw - pad * 2.0f, rowH);
        bool hover = ui.isHot(it.id);
        bool press = ui.isActive(it.id);
        Color fill = press ? t.press : hover ? t.hover : Color::transparent();
        if (fill.a > 0)
            g.fillRound(r, metrics::R_SM, fill);
        drawIcon(g, it.icon, Rect(r.x + 9.0f, r.cy() - iconSize * 0.5f, iconSize, iconSize),
                 hover || press ? t.text : t.muted);
        g.drawText(Rect(r.x + 9.0f + iconSize + 9.0f, r.y, r.w - (9.0f + iconSize + 9.0f) - 8.0f, r.h), it.label,
                   ts::SMALL_MEDIUM, t.text, HAlign::Left, VAlign::Middle);
        ui.hit(it.id, r);
        y += rowH;
    }
}

void paintShell(App& app, Ui& ui, const Palette& t, float w, float h) {
    Gfx& g = *ui.g;
    g.fillRect(Rect(0, 0, w, h), t.bg);
    bool strip = app.live && app.mode == AppMode::Unlocked && app.overlay == Overlay::None &&
                 app.updater.phase == "Ready" && !app.updater.stripDismissed;
    float stripH = strip ? 32.0f : 0.0f;
    float statusY = h - metrics::STATUS_H;
    float bodyH = statusY - stripH;
    float sideW = app.sidebarCollapsed ? 0.0f : app.effectiveSidebarWidth(w);
    if (!app.sidebarCollapsed)
        paintSidebar(app, ui, t, sideW, bodyH);
    float mainX = sideW, mainW = w - sideW;
    g.fillRect(Rect(mainX, 0, mainW, bodyH), t.bg);
    paintTabStrip(app, ui, t, mainX, mainW);
    Rect content(mainX, metrics::TAB_STRIP_H, mainW, bodyH - metrics::TAB_STRIP_H);
    bool sideBySide = filesDockSideBySide(app, w);
    float dividerX = 0.0f;
    if (sideBySide) {
        float dockW = app.effectiveDockWidth(w, mainW);
        float termW = mainW - dockW - 1.0f;
        Rect termR(content.x, content.y, termW, content.h);
        paintTerminalArea(app, ui, t, termR);
        dividerX = content.x + termW;
        g.fillRect(Rect(dividerX, content.y, 1.0f, content.h), t.hairline);
        Rect dockR(dividerX + 1.0f, content.y, dockW, content.h);
        paintFilesDock(app, ui, t, dockR);
    } else if (app.view == MainView::Sftp || app.filesDock) {
        paintSftp(app, ui, t, content.x, content.y, content.w, content.h);
    } else {
        paintTerminalArea(app, ui, t, content);
    }
    if (strip)
        paintUpdateStrip(app, ui, t, w, Rect(0, bodyH, w, 32.0f));
    paintStatusBar(app, ui, t, w, statusY);
    // Resize handles sit above the shell content but below overlays and toasts (painted afterwards).
    if (!app.sidebarCollapsed)
        paintSidebarResize(app, ui, t, sideW, bodyH);
    if (sideBySide)
        paintDockResize(app, ui, t, content, dividerX);
    paintSftpDragGhost(app, ui, t, w, h);
}

bool cmdShell(App& app, const std::string& id) {
    auto starts = [&](const char* p) {
        return id.rfind(p, 0) == 0;
    };
    if (id == "collapse-sidebar") {
        app.sidebarCollapsed = true;
        return true;
    }
    if (id == "expand-sidebar") {
        app.sidebarCollapsed = false;
        return true;
    }
    if (id == "search-trigger" || id == "quick-connect" || id == "empty-quick-connect") {
        app.openPalette("search-trigger");
        return true;
    }
    if (id == "new-host" || id == "empty-new-host" || id == "empty-add-host") {
        app.openHostEditor(std::nullopt, "new-host");
        return true;
    }
    if (id == "empty-import") {
        app.openImportExport(IeTab::Export, "tool-transfer");
        return true;
    }
    if (id == "filter:all") {
        app.sidebarFilter = SidebarFilter{};
        return true;
    }
    if (id == "filter:fav") {
        app.sidebarFilter = SidebarFilter{SidebarFilter::Favorites, ""};
        return true;
    }
    if (starts("filter:g:")) {
        app.sidebarFilter = SidebarFilter{SidebarFilter::Group, id.substr(9)};
        return true;
    }
    if (starts("host-row:")) {
        app.openHost(id.substr(9));
        return true;
    }
    if (starts("empty-fav:")) {
        app.openHost(id.substr(10));
        return true;
    }
    if (starts("host-identities:")) {
        std::string hid = id.substr(std::string("host-identities:").size());
        auto it = app.expandedHosts.find(hid);
        if (it == app.expandedHosts.end())
            app.expandedHosts.insert(hid);
        else
            app.expandedHosts.erase(it);
        return true;
    }
    if (starts("host-identity:")) {
        std::string rest = id.substr(std::string("host-identity:").size());
        size_t sep = rest.find(':');
        if (sep != std::string::npos)
            app.openHostIdentity(rest.substr(0, sep), rest.substr(sep + 1));
        return true;
    }
    if (starts("host-edit:")) {
        app.openHostEditor(id.substr(10), "host-row");
        return true;
    }
    if (starts("host-star:")) {
        if (Host* h = app.hostById(id.substr(10)))
            h->favorite = !h->favorite;
        return true;
    }
    if (id == "tool-keys") {
        app.openKeychain("tool-keys");
        return true;
    }
    if (id == "tool-known-hosts") {
        app.openKnownHosts("tool-known-hosts");
        return true;
    }
    if (id == "tool-snippets") {
        app.openSnippets(app.data.snippets.empty() ? std::nullopt
                                                   : std::optional<std::string>(app.data.snippets.front().id),
                         "tool-snippets");
        return true;
    }
    if (id == "tool-forwards" || id == "status-forwards") {
        app.openForwarding("tool-forwards");
        return true;
    }
    if (id == "tool-transfer") {
        app.openImportExport(IeTab::Export, "tool-transfer");
        return true;
    }
    if (id == "tool-settings") {
        app.openSettings("tool-settings");
        return true;
    }
    if (id == "files-action") {
        if (app.filesDock || app.view == MainView::Sftp) {
            app.filesDock = false;
            app.view = MainView::Terminal;
        } else if (!app.tabs.empty()) {
            app.filesDock = true;
            app.view = MainView::Terminal;
        }
        return true;
    }
    // Explicit layouts shared by the Split menu and the SFTP/Files pane headers. They live in
    // cmdShell so demo and live use the same path; live SFTP follows (view == Sftp || filesDock).
    if (id == "layout:terminal" || id == "layout:split" || id == "layout:sftp") {
        if (app.overlay == Overlay::SplitMenu)
            app.overlay = Overlay::None;  // choosing an option closes the popover
        if (id == "layout:terminal") {
            // Maximize the terminal: hide Files and return to the terminal view.
            if (!app.tabs.empty()) {
                app.view = MainView::Terminal;
                app.filesDock = false;
            }
            return true;
        }
        if (app.tabs.empty()) {
            app.addToast(ToastKind::Info, "Connect to a host first");
            return true;
        }
        if (id == "layout:split") {
            // Split terminal + Files dock (narrow windows keep filesDock and fall back to full-window Files).
            app.view = MainView::Terminal;
            app.filesDock = true;
        } else {
            // Maximize SFTP: full-window Files browser.
            app.view = MainView::Sftp;
            app.filesDock = false;
        }
        return true;
    }
    if (id == "split-action") {
        app.openSplitMenu("split-action");
        return true;
    }
    if (id == "tab-menu:close") {
        int tid = app.tabMenu.tabId;
        app.closeOverlay();
        if (tid >= 0)
            app.closeTab(tid);
        return true;
    }
    if (id == "tab-menu:close-all") {
        app.closeOverlay();
        app.closeAllTabs();
        return true;
    }
    if (id == "tab-menu:panel")
        return true;
    if (starts("tab-close:")) {
        try {
            app.closeTab(std::stoi(id.substr(10)));
        } catch (...) {
        }
        return true;
    }
    if (starts("tab-cancel:")) {
        try {
            app.closeTab(std::stoi(id.substr(11)));
        } catch (...) {
        }
        return true;
    }
    if (starts("tab:")) {
        try {
            int tid = std::stoi(id.substr(4));
            if (app.splitTab && *app.splitTab == tid)
                app.activateTab(tid, 1);
            else
                app.activateTab(tid, 0);
            app.overlay = Overlay::None;
        } catch (...) {
        }
        return true;
    }
    if (starts("pane-focus:")) {
        try {
            int tid = std::stoi(id.substr(11));
            Tab* tb = app.tabById(tid);
            if (tb)
                app.activateTab(tid, app.splitTab && *app.splitTab == tid ? 1 : 0);
        } catch (...) {
        }
        return true;
    }
    if (starts("terminal:")) {
        try {
            int tid = std::stoi(id.substr(9));
            app.activateTab(tid, app.splitTab && *app.splitTab == tid ? 1 : 0);
        } catch (...) {
        }
        return true;
    }
    if (id == "lock-vault") {
        app.lockVault();
        return true;
    }
    if (id == "toggle-theme") {
        app.settings.theme = app.resolvedDark() ? ThemePref::Light : ThemePref::Dark;
        app.addToast(ToastKind::Success, app.resolvedDark() ? "Dark theme" : "Light theme");
        return true;
    }
    return false;
}

bool filesDockSideBySide(const App& app, float width) {
    if (!app.filesDock || app.view != MainView::Terminal || app.tabs.empty())
        return false;
    // The dock needs room for its minimum width beside the terminal's minimum; the sidebar's actual
    // width (collapsed or resized) is already accounted for by mainWidthFor.
    const float mainW = app.mainWidthFor(width);
    return mainW >= DOCK_MIN_W + DOCK_MIN_TERMINAL_W + 1.0f;
}
