// Port forwarding overlay (immediate-mode Qt implementation).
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

// Clip a hit rect to a scrolling viewport so clipped rows are not clickable.
void hitClipped(Ui& ui, const std::string& id, Rect r, Rect vp) {
    float x0 = std::max(r.x, vp.x), y0 = std::max(r.y, vp.y);
    float x1 = std::min(r.r(), vp.r()), y1 = std::min(r.b(), vp.b());
    if (x1 > x0 && y1 > y0)
        ui.hit(id, Rect(x0, y0, x1 - x0, y1 - y0));
}

// Panel fill that keeps only the bottom-right (dialog) corner round.
void fillRoundRight(Gfx& g, Rect r, float rad, Color c) {
    if (r.w <= 0 || r.h <= 0)
        return;
    g.fillRound(r, rad, c);
    g.fillRect(Rect(r.x, r.y, r.w, std::max(0.0f, r.h - rad)), c);
    g.fillRect(Rect(r.x + rad, r.y + r.h - rad, std::max(0.0f, r.w - rad), rad), c);
}

bool parsePort(const std::string& raw, int& out) {
    std::string s = trimStr(raw);
    if (s.empty() || s.size() > 5)
        return false;
    int v = 0;
    for (char c : s) {
        if (!std::isdigit((unsigned char)c))
            return false;
        v = v * 10 + (c - '0');
    }
    if (v < 1 || v > 65535)
        return false;
    out = v;
    return true;
}

int kindIndex(const std::string& kind) {
    if (kind == "remote")
        return 1;
    if (kind == "dynamic")
        return 2;
    return 0;
}

std::string kindFromIndex(int i) {
    if (i == 1)
        return "remote";
    if (i == 2)
        return "dynamic";
    return "local";
}

BadgeTone kindTone(const std::string& kind) {
    if (kind == "remote")
        return BadgeTone::Info;
    if (kind == "dynamic")
        return BadgeTone::Success;
    return BadgeTone::Accent;
}

std::string fwdHostLabel(const App& app, const std::string& hostId) {
    const Host* h = app.data.hostById(hostId);
    return h ? h->label : std::string("Unknown host");
}

// ============================ Save ============================

void fwdSave(App& app) {
    ForwardState& f = app.fwd;
    FwdErrors e;
    bool dyn = f.kind == "dynamic";
    std::string name = trimStr(f.name);
    std::string bindHost = trimStr(f.bindHost);
    std::string targetHost = trimStr(f.targetHost);
    int bindPort = 0, targetPort = 0;

    if (bindHost.empty())
        e.bindHost = "Enter a bind address.";
    if (!parsePort(f.bindPort, bindPort))
        e.bindPort = "Use a port between 1 and 65535.";
    if (!dyn) {
        if (targetHost.empty())
            e.targetHost = "Enter the destination host.";
        if (!parsePort(f.targetPort, targetPort))
            e.targetPort = "Use a port between 1 and 65535.";
    }
    std::string hostId = f.hostId.value_or("");
    if (hostId.empty() || app.hostIndex(hostId) < 0)
        e.host = "Choose the host that carries this tunnel.";
    if (name.size() > 200)
        e.name = "Keep the rule name under 200 characters.";
    else if (name.empty())
        name = (bindHost.empty() ? trimStr(f.bindHost) : bindHost) + ":" + trimStr(f.bindPort);

    f.errors = e;
    if (e.any())
        return;

    int64_t stamp = nowMillis();
    std::string kind = kindFromIndex(kindIndex(f.kind));
    std::optional<std::string> th = dyn ? std::nullopt : std::optional<std::string>(targetHost);
    std::optional<int> tp = dyn ? std::nullopt : std::optional<int>(targetPort);

    int existing = f.editingId ? app.fwdIndex(*f.editingId) : -1;
    if (existing >= 0 && f.editingId) {
        PortForward& fw = app.data.forwards[(size_t)existing];
        fw.host_id = hostId;
        fw.name = name;
        fw.kind = kind;
        fw.bind_host = bindHost;
        fw.bind_port = bindPort;
        fw.target_host = th;
        fw.target_port = tp;
        fw.auto_start = f.autoStart;
        fw.updated_at = stamp;
    } else {
        PortForward fw;
        fw.id = newUuid();
        fw.host_id = hostId;
        fw.name = name;
        fw.kind = kind;
        fw.bind_host = bindHost;
        fw.bind_port = bindPort;
        fw.target_host = th;
        fw.target_port = tp;
        fw.auto_start = f.autoStart;
        fw.created_at = stamp;
        fw.updated_at = stamp;
        app.data.forwards.push_back(fw);
    }

    f.formOpen = false;
    f.editingId.reset();
    f.confirmDelete = false;
    f.errors = FwdErrors{};
    app.addToast(ToastKind::Success, "Forward rule saved");
}

// ============================ Paint ============================

void paintForwardingImpl(App& app, Ui& ui, const Palette& t, float w, float h) {
    Gfx& g = *ui.g;
    Rect full(0, 0, w, h);
    widgets::scrim(g, full, t);
    ui.hit("overlay:scrim", full);

    float dw = std::min(960.0f, w - 40.0f);
    float dh = std::min(600.0f, h - 40.0f);
    if (dw < 360.0f || dh < 240.0f) {
        ui.hit("fwd:dialog", full);
        return;
    }
    Rect dlg((w - dw) * 0.5f, (h - dh) * 0.5f, dw, dh);

    widgets::dialogBox(g, dlg, t);
    ui.hit("fwd:dialog", dlg);
    float headerBottom =
        widgets::dialogHeader(ui, dlg, "Port forwarding",
                              "Tunnels carried over your SSH sessions. Start, stop and organise rules per host.", t);
    float bodyY = headerBottom + 1.0f;
    float bodyH = std::max(0.0f, dlg.b() - bodyY);
    ForwardState& f = app.fwd;

    const float formW = 348.0f;
    float leftX = dlg.x;
    float leftW = (f.formOpen ? dw - formW : dw);

    // ---------------- Summary row ----------------
    {
        const float rowH = 46.0f;
        float bx = leftX + 16.0f, by = bodyY + 13.0f;
        int active = app.fwdActiveCount();
        std::string aLabel = active > 0 ? std::to_string(active) + " running" : "None running";
        bx += widgets::drawBadge(g, bx, by, aLabel, active > 0 ? BadgeTone::Success : BadgeTone::Neutral, t) + 8.0f;
        std::string tLabel = std::to_string(app.data.forwards.size()) + " rules";
        bx += widgets::drawBadge(g, bx, by, tLabel, BadgeTone::Neutral, t) + 8.0f;
        float newW = widgets::btnWidth(ui, "New rule", true, true);
        float newX = leftX + leftW - 16.0f - newW;
        float textW = newX - 8.0f - bx;
        if (textW > 24.0f) {
            g.drawText(Rect(bx, bodyY + 14.0f, textW, ts::SMALL.lh),
                       "Local -L and Remote -R forward TCP; Dynamic -D opens a SOCKS5 proxy.", ts::SMALL, t.muted,
                       HAlign::Left, VAlign::Middle, (unsigned)TextFlags::Ellipsis);
        }
        widgets::btn(ui, "fwd:new", Rect(newX, bodyY + 9.0f, newW, 28.0f), "New rule", BtnKind::Primary, t, true, true,
                     Icon::Plus, 14.0f);
        g.fillRect(Rect(leftX, bodyY + rowH - 1.0f, leftW, 1.0f), t.hairline_soft);
    }

    // ---------------- Rule list ----------------
    Rect listVp(leftX, bodyY + 46.0f, leftW, std::max(0.0f, bodyH - 46.0f));
    if (app.data.forwards.empty()) {
        std::string sub =
            "Create a rule to reach a service behind your SSH session, or to expose a local port to a remote host.";
        float subW = std::min(380.0f, listVp.w - 48.0f);
        float subH = wrapH(g, sub, ts::SMALL, subW);
        float nbw = widgets::btnWidth(ui, "New rule", true, true);
        float midX = listVp.x + listVp.w * 0.5f;
        float y = listVp.y + 46.0f;
        Rect tile(midX - 24.0f, y, 48.0f, 48.0f);
        g.fillRound(tile, metrics::R_LG, t.raised);
        g.strokeRound(tile, metrics::R_LG, t.hairline, 1.0f);
        drawIcon(g, Icon::Forward, Rect(tile.cx() - 11.5f, tile.cy() - 11.5f, 23.0f, 23.0f), t.muted);
        y += 48.0f + 8.0f;
        g.drawText(Rect(listVp.x + 24.0f, y, listVp.w - 48.0f, ts::BODY_MEDIUM.lh), "No forwarding rules yet",
                   ts::BODY_MEDIUM, t.text_soft, HAlign::Center, VAlign::Middle);
        y += ts::BODY_MEDIUM.lh + 8.0f;
        g.drawText(Rect(midX - subW * 0.5f, y, subW, subH + 1.0f), sub, ts::SMALL, t.muted, HAlign::Center, VAlign::Top,
                   (unsigned)TextFlags::Wrap);
        y += subH + 10.0f;
        widgets::btn(ui, "fwd:new-empty", Rect(midX - nbw * 0.5f, y, nbw, 28.0f), "New rule", BtnKind::Primary, t, true,
                     true, Icon::Plus, 14.0f);
    } else {
        const float pad = 12.0f, gap = 8.0f, cardH = 80.0f;
        size_t n = app.data.forwards.size();
        float contentH = pad * 2.0f + (float)n * cardH + (float)(n - 1) * gap;
        float off = ui.scrollBegin("fwd-scroll", listVp, contentH);
        float cardX = listVp.x + pad, cardW = listVp.w - pad * 2.0f;
        float cardY = listVp.y + pad - off;
        for (size_t i = 0; i < n; ++i) {
            const PortForward& fw = app.data.forwards[i];
            Rect card(cardX, cardY, cardW, cardH);
            if (card.b() > listVp.y && card.y < listVp.b()) {
                bool running = app.fwdIsRunning(fw.id);
                g.fillRound(card, metrics::R_MD, t.panel);
                g.strokeRound(card, metrics::R_MD, t.hairline, 1.0f);
                float innerX = card.x + 12.0f, innerR = card.r() - 12.0f;
                float row1Y = card.y + 12.0f, row2Y = row1Y + 20.0f + 8.0f;

                // Row 1: kind badge, name, "via host", running badge.
                float bx = innerX;
                bx += widgets::drawBadge(g, bx, row1Y, App::forwardKindLabel(fw.kind), kindTone(fw.kind), t) + 8.0f;
                std::string statusLabel = running ? "Running" : "Stopped";
                float statusW = widgets::badgeWidth(g, statusLabel);
                float statusX = innerR - statusW;
                widgets::drawBadge(g, statusX, row1Y, statusLabel, running ? BadgeTone::Success : BadgeTone::Neutral,
                                   t);
                std::string via = "via " + fwdHostLabel(app, fw.host_id);
                float viaW = g.textWidth(via, ts::SMALL);
                float viaIconX = statusX - 8.0f - (12.0f + 5.0f + viaW);
                drawIcon(g, Icon::Server, Rect(viaIconX, row1Y + (20.0f - 12.0f) * 0.5f, 12.0f, 12.0f), t.muted);
                g.drawText(Rect(viaIconX + 17.0f, row1Y, viaW + 2.0f, 20.0f), via, ts::SMALL, t.muted, HAlign::Left,
                           VAlign::Middle);
                float nameW = std::max(0.0f, viaIconX - 8.0f - bx);
                g.drawText(Rect(bx, row1Y, nameW, 20.0f), fw.name, ts::BODY_MEDIUM, t.text, HAlign::Left,
                           VAlign::Middle, (unsigned)TextFlags::Ellipsis);

                // Row 2: route, auto-start switch, start/stop, edit.
                std::string toggleLabel = running ? "Stop" : "Start";
                float toggleW = widgets::btnWidth(ui, toggleLabel, true, true);
                float editX = innerR - 28.0f;
                float toggleX = editX - 8.0f - toggleW;
                float switchX = toggleX - 8.0f - 42.0f;
                const std::string autoStr = "Auto-start";
                float autoW = g.textWidth(autoStr, ts::MICRO);
                float autoX = switchX - 9.0f - autoW;
                float routeW = std::max(0.0f, autoX - 9.0f - innerX);
                g.drawText(Rect(innerX, row2Y, routeW, 28.0f), app.forwardRoute(fw), ts::MONO_MICRO, t.text_soft,
                           HAlign::Left, VAlign::Middle, (unsigned)TextFlags::Ellipsis);
                g.drawText(Rect(autoX, row2Y, autoW + 2.0f, 28.0f), autoStr, ts::MICRO, t.muted, HAlign::Left,
                           VAlign::Middle);
                widgets::inlineSwitch(ui, "fwd:auto:" + fw.id, switchX, row2Y, fw.auto_start, t);
                if (running) {
                    widgets::btn(ui, "fwd:start:" + fw.id, Rect(toggleX, row2Y, toggleW, 28.0f), "Stop",
                                 BtnKind::Subtle, t, true, true, Icon::Minus, 14.0f);
                } else {
                    widgets::btn(ui, "fwd:start:" + fw.id, Rect(toggleX, row2Y, toggleW, 28.0f), "Start",
                                 BtnKind::Active, t, true, true, Icon::Bolt, 14.0f);
                }
                widgets::iconBtn(ui, "fwd:edit:" + fw.id, Rect(editX, row2Y, 28.0f, 28.0f), Icon::Pencil,
                                 IconBtnKind::Ghost, t, 14.0f);
            }
            cardY += cardH + gap;
        }
        ui.scrollEnd();
    }

    // ---------------- Rule form (right column) ----------------
    if (f.formOpen) {
        float formX = dlg.r() - formW;
        Rect col(formX, bodyY, formW, bodyH);
        fillRoundRight(g, col, metrics::R_XL, t.bg);
        g.fillRect(Rect(formX, bodyY, 1.0f, bodyH), t.hairline_soft);
        const float colInnerX = formX + 1.0f, colInnerW = formW - 1.0f;
        const float headH = 50.0f;
        g.fillRect(Rect(colInnerX, bodyY + headH - 1.0f, colInnerW, 1.0f), t.hairline_soft);
        bool editing = f.editingId.has_value();
        {
            float hx = colInnerX + 16.0f, hy = bodyY + 11.0f;
            float closeX = colInnerX + colInnerW - 16.0f - 28.0f;
            g.drawText(Rect(hx, hy, std::max(0.0f, closeX - 8.0f - hx), 28.0f),
                       editing ? "Edit forwarding rule" : "New forwarding rule", ts::BODY_SEMI, t.text, HAlign::Left,
                       VAlign::Middle, (unsigned)TextFlags::Ellipsis);
            widgets::iconBtn(ui, "fwd:form-close", Rect(closeX, hy, 28.0f, 28.0f), Icon::X, IconBtnKind::Ghost, t,
                             16.0f);
        }

        bool confirmDelete = editing && f.confirmDelete;
        const float deleteBarH = 46.0f;
        float footerH = 1.0f + 12.0f + (confirmDelete ? deleteBarH + 8.0f : 0.0f) + 28.0f + 12.0f;
        float footerTop = dlg.b() - footerH;
        float bodyTop = bodyY + headH;
        Rect formVp(colInnerX, bodyTop, colInnerW, std::max(0.0f, footerTop - bodyTop));

        const float fx = formVp.x + 16.0f;
        const float cw = std::max(120.0f, formVp.w - 32.0f);
        const float lblH = ts::LABEL.lh, ig = 5.0f, inH = metrics::INPUT_H, colGap = 12.0f;
        const float portW = 92.0f, bindHostW = std::max(60.0f, cw - 8.0f - portW);
        bool dyn = f.kind == "dynamic";

        // ---- measure ----
        float nameErrH = f.errors.name.empty() ? 0.0f : wrapH(g, f.errors.name, ts::SMALL, cw);
        float bindHostErrH = f.errors.bindHost.empty() ? 0.0f : wrapH(g, f.errors.bindHost, ts::SMALL, bindHostW);
        float bindPortErrH = f.errors.bindPort.empty() ? 0.0f : wrapH(g, f.errors.bindPort, ts::SMALL, portW);
        float targetHostErrH = f.errors.targetHost.empty() ? 0.0f : wrapH(g, f.errors.targetHost, ts::SMALL, bindHostW);
        float targetPortErrH = f.errors.targetPort.empty() ? 0.0f : wrapH(g, f.errors.targetPort, ts::SMALL, portW);
        float hostErrH = f.errors.host.empty() ? 0.0f : wrapH(g, f.errors.host, ts::SMALL, cw - 8.0f - 14.0f);
        float nameBlockH = lblH + ig + inH + (!f.errors.name.empty() ? ig + nameErrH : 0.0f);
        float kindBlockH = lblH + ig + 30.0f;
        float bindRowH = lblH + ig + inH +
                         std::max(!f.errors.bindHost.empty() ? ig + bindHostErrH : 0.0f,
                                  !f.errors.bindPort.empty() ? ig + bindPortErrH : 0.0f);
        const std::string dynBody = "Dynamic forwarding listens on the bind address and routes traffic through the "
                                    "host. No target host is needed.";
        float dynNoteH = dyn ? widgets::noteHeight(g, cw, "SOCKS5 proxy", dynBody, t) : 0.0f;
        float targetRowH = dyn ? 0.0f
                               : lblH + ig + inH +
                                     std::max(!f.errors.targetHost.empty() ? ig + targetHostErrH : 0.0f,
                                              !f.errors.targetPort.empty() ? ig + targetPortErrH : 0.0f);
        const float hRowH = 27.0f, hGap = 2.0f, hPad = 4.0f, hostMaxH = 132.0f;
        bool noHosts = app.data.hosts.empty();
        float rowsH =
            noHosts ? hRowH : (float)app.data.hosts.size() * hRowH + (float)(app.data.hosts.size() - 1) * hGap;
        float hostErrBlockH = hostErrH > 0.0f ? hGap + hostErrH + 5.0f : 0.0f;
        float hostContentH = hPad + rowsH + hostErrBlockH + hPad;
        float hostBoxH = std::min(hostMaxH, hostContentH);
        float hostBlockH = lblH + ig + hostBoxH;
        const std::string autoHelp = "Start this tunnel when the host session connects.";
        float switchH = 14.0f + ts::BODY_MEDIUM.lh + 2.0f + wrapH(g, autoHelp, ts::SMALL, cw - 20.0f - 34.0f - 12.0f);
        float formContentH = 14.0f + nameBlockH + colGap + kindBlockH + colGap + bindRowH + colGap +
                             (dyn ? dynNoteH : targetRowH) + colGap + hostBlockH + colGap + switchH + colGap + 2.0f +
                             14.0f;

        float off = ui.scrollBegin("fwd-form-scroll", formVp, formContentH);
        float y = formVp.y - off + 14.0f;

        // Name
        g.drawText(Rect(fx, y, cw, lblH), "Name", ts::LABEL, !f.errors.name.empty() ? t.danger_text : t.text_soft,
                   HAlign::Left, VAlign::Middle);
        y += lblH + ig;
        widgets::textField(ui, "fwd:name", Rect(fx, y, cw, inH), f.name, "e.g. Grafana dashboard", t, false,
                           !f.errors.name.empty());
        y += inH;
        if (!f.errors.name.empty()) {
            y += ig;
            g.drawText(Rect(fx, y, cw, nameErrH + 1.0f), f.errors.name, ts::SMALL, t.danger_text, HAlign::Left,
                       VAlign::Top, (unsigned)TextFlags::Wrap);
            y += nameErrH;
        }
        y += colGap;

        // Forward type
        g.drawText(Rect(fx, y, cw, lblH), "Forward type", ts::LABEL, t.text_soft, HAlign::Left, VAlign::Middle);
        y += lblH + ig;
        widgets::segmented(ui, "fwd:kind", fx, y, 306.0f, {"Local -L", "Remote -R", "Dynamic -D"}, kindIndex(f.kind),
                           t);
        y += 30.0f + colGap;

        // Bind address + port
        {
            float px2 = fx + bindHostW + 8.0f;
            g.drawText(Rect(fx, y, bindHostW, lblH), "Bind address", ts::LABEL,
                       !f.errors.bindHost.empty() ? t.danger_text : t.text_soft, HAlign::Left, VAlign::Middle,
                       (unsigned)TextFlags::Ellipsis);
            g.drawText(Rect(px2, y, portW, lblH), "Port", ts::LABEL,
                       !f.errors.bindPort.empty() ? t.danger_text : t.text_soft, HAlign::Left, VAlign::Middle);
            y += lblH + ig;
            widgets::textField(ui, "fwd:bind-host", Rect(fx, y, bindHostW, inH), f.bindHost, "127.0.0.1", t, false,
                               !f.errors.bindHost.empty());
            widgets::textField(ui, "fwd:bind-port", Rect(px2, y, portW, inH), f.bindPort, "8080", t, true,
                               !f.errors.bindPort.empty());
            y += inH;
            float e1 = !f.errors.bindHost.empty() ? ig + bindHostErrH : 0.0f;
            float e2 = !f.errors.bindPort.empty() ? ig + bindPortErrH : 0.0f;
            if (e1 > 0.0f)
                g.drawText(Rect(fx, y + ig, bindHostW, bindHostErrH + 1.0f), f.errors.bindHost, ts::SMALL,
                           t.danger_text, HAlign::Left, VAlign::Top, (unsigned)TextFlags::Wrap);
            if (e2 > 0.0f)
                g.drawText(Rect(px2, y + ig, portW, bindPortErrH + 1.0f), f.errors.bindPort, ts::SMALL, t.danger_text,
                           HAlign::Left, VAlign::Top, (unsigned)TextFlags::Wrap);
            y += std::max(e1, e2);
        }
        y += colGap;

        // Target row or dynamic SOCKS note
        if (dyn) {
            widgets::note(ui, fx, y, cw, NoteTone::Info, Icon::Globe, "SOCKS5 proxy", dynBody, t);
            y += dynNoteH;
        } else {
            float px2 = fx + bindHostW + 8.0f;
            g.drawText(Rect(fx, y, bindHostW, lblH), "Target host", ts::LABEL,
                       !f.errors.targetHost.empty() ? t.danger_text : t.text_soft, HAlign::Left, VAlign::Middle,
                       (unsigned)TextFlags::Ellipsis);
            g.drawText(Rect(px2, y, portW, lblH), "Port", ts::LABEL,
                       !f.errors.targetPort.empty() ? t.danger_text : t.text_soft, HAlign::Left, VAlign::Middle);
            y += lblH + ig;
            widgets::textField(ui, "fwd:target-host", Rect(fx, y, bindHostW, inH), f.targetHost, "localhost", t, false,
                               !f.errors.targetHost.empty());
            widgets::textField(ui, "fwd:target-port", Rect(px2, y, portW, inH), f.targetPort, "80", t, true,
                               !f.errors.targetPort.empty());
            y += inH;
            float e1 = !f.errors.targetHost.empty() ? ig + targetHostErrH : 0.0f;
            float e2 = !f.errors.targetPort.empty() ? ig + targetPortErrH : 0.0f;
            if (e1 > 0.0f)
                g.drawText(Rect(fx, y + ig, bindHostW, targetHostErrH + 1.0f), f.errors.targetHost, ts::SMALL,
                           t.danger_text, HAlign::Left, VAlign::Top, (unsigned)TextFlags::Wrap);
            if (e2 > 0.0f)
                g.drawText(Rect(px2, y + ig, portW, targetPortErrH + 1.0f), f.errors.targetPort, ts::SMALL,
                           t.danger_text, HAlign::Left, VAlign::Top, (unsigned)TextFlags::Wrap);
            y += std::max(e1, e2);
        }
        y += colGap;

        // Via host
        g.drawText(Rect(fx, y, cw, lblH), "Via host", ts::LABEL, !f.errors.host.empty() ? t.danger_text : t.text_soft,
                   HAlign::Left, VAlign::Middle);
        y += lblH + ig;
        {
            Rect box(fx, y, cw, hostBoxH);
            g.fillRound(box, metrics::R_MD, t.input_bg);
            g.strokeRound(box, metrics::R_MD, !f.errors.host.empty() ? t.danger : t.hairline, 1.0f);
            float hoff = ui.scrollBegin("fwd-host-list", box, std::max(hostContentH, box.h));
            float ry = box.y + hPad - hoff;
            if (noHosts) {
                g.drawText(Rect(box.x + hPad + 7.0f, ry, box.w - hPad * 2.0f - 14.0f, hRowH),
                           "No hosts yet \xE2\x80\x94 add a host first.", ts::SMALL, t.muted, HAlign::Left,
                           VAlign::Middle, (unsigned)TextFlags::Ellipsis);
                ry += hRowH + hGap;
            } else {
                for (size_t i = 0; i < app.data.hosts.size(); ++i) {
                    const Host& host = app.data.hosts[i];
                    Rect row(box.x + hPad, ry, box.w - hPad * 2.0f, hRowH);
                    if (row.b() > box.y && row.y < box.b()) {
                        bool selected = f.hostId && *f.hostId == host.id;
                        std::string rid = "fwd:host:" + std::to_string(i);
                        bool hover = ui.isHot(rid), press = ui.isActive(rid);
                        Color fill = Color::transparent();
                        if (selected)
                            fill = press ? t.press : hover ? t.accent.withA(0.18f) : t.accent_soft;
                        else
                            fill = press ? t.press : hover ? t.hover : Color::transparent();
                        if (fill.a > 0)
                            g.fillRound(row, metrics::R_XS, fill);
                        float ix = row.x + 7.0f, iw = row.w - 14.0f;
                        widgets::radioDot(g, ix, row.y + (hRowH - 14.0f) * 0.5f, selected, t, 14.0f);
                        std::string target = hostTarget(host.hostname, host.port, host.username);
                        float tw = std::min(g.textWidth(target, ts::MONO_MICRO), 140.0f);
                        float tx2 = ix + iw - tw;
                        float lx = ix + 14.0f + 8.0f;
                        float lw = std::max(0.0f, tx2 - 8.0f - lx);
                        g.drawText(Rect(lx, row.y, lw, hRowH), host.label, ts::SMALL_MEDIUM, t.text, HAlign::Left,
                                   VAlign::Middle, (unsigned)TextFlags::Ellipsis);
                        g.drawText(Rect(tx2, row.y, tw, hRowH), target, ts::MONO_MICRO, t.muted, HAlign::Left,
                                   VAlign::Middle, (unsigned)TextFlags::Ellipsis);
                        hitClipped(ui, rid, row, box);
                    }
                    ry += hRowH + hGap;
                }
            }
            if (!f.errors.host.empty()) {
                g.drawText(Rect(box.x + hPad + 7.0f, ry, box.w - hPad * 2.0f - 14.0f, hostErrH + 1.0f), f.errors.host,
                           ts::SMALL, t.danger_text, HAlign::Left, VAlign::Top, (unsigned)TextFlags::Wrap);
            }
            ui.scrollEnd();
        }
        y += hostBoxH + colGap;

        // Auto-start
        widgets::switchRow(ui, "fwd:auto-form", fx, y, cw, "Auto-start", autoHelp, f.autoStart, true, t);
        y += switchH + colGap;
        y += 2.0f;
        (void)y;
        ui.scrollEnd();

        // ---- footer ----
        g.fillRect(Rect(formX, footerTop, formW, 1.0f), t.hairline_soft);
        float fy = footerTop + 1.0f + 12.0f;
        float px = colInnerX + 16.0f, pr = formX + formW - 16.0f;
        if (confirmDelete) {
            Rect bar(px, fy, pr - px, deleteBarH);
            g.fillRound(bar, metrics::R_SM, t.danger_soft);
            g.strokeRound(bar, metrics::R_SM, t.danger.withA(0.36f), 1.0f);
            float delW = widgets::btnWidth(ui, "Delete", true, false);
            float canW = widgets::btnWidth(ui, "Cancel", true, false);
            float by2 = fy + 9.0f;
            float dx2 = pr - 9.0f - delW, cx2 = dx2 - 6.0f - canW;
            float tx = px + 9.0f, tw = std::max(0.0f, cx2 - 6.0f - tx);
            g.drawText(Rect(tx, by2, tw, 28.0f), "Delete this rule?", ts::SMALL_MEDIUM, t.danger_text, HAlign::Left,
                       VAlign::Middle, (unsigned)TextFlags::Ellipsis);
            widgets::btn(ui, "fwd:delete-cancel", Rect(cx2, by2, canW, 28.0f), "Cancel", BtnKind::Ghost, t, true);
            widgets::btn(ui, "fwd:delete-confirm", Rect(dx2, by2, delW, 28.0f), "Delete", BtnKind::Danger, t, true);
            fy += deleteBarH + 8.0f;
        }
        if (editing && !confirmDelete) {
            float delW = widgets::btnWidth(ui, "Delete", true, true);
            widgets::btn(ui, "fwd:delete-ask", Rect(px, fy, delW, 28.0f), "Delete", BtnKind::SoftDanger, t, true, true,
                         Icon::Trash, 14.0f);
        }
        const char* saveLabel = editing ? "Save rule" : "Add rule";
        float saveW = widgets::btnWidth(ui, saveLabel, true, true);
        float canW = widgets::btnWidth(ui, "Cancel", true, false);
        float sx2 = pr - saveW, cx3 = sx2 - 6.0f - canW;
        widgets::btn(ui, "fwd:save", Rect(sx2, fy, saveW, 28.0f), saveLabel, BtnKind::Primary, t, true, true,
                     Icon::Check, 14.0f);
        widgets::btn(ui, "fwd:form-close", Rect(cx3, fy, canW, 28.0f), "Cancel", BtnKind::Ghost, t, true);
    }

    g.strokeRound(dlg, metrics::R_XL, t.overlay_border, 1.0f);
}

}  // namespace

// ============================ Entry points ============================

void paintForwarding(App& app, Ui& ui, const Palette& t, float w, float h) {
    paintForwardingImpl(app, ui, t, w, h);
}

bool cmdForwarding(App& app, const std::string& id) {
    ForwardState& f = app.fwd;
    if (id == "fwd:dialog")
        return true;

    if (id == "fwd:new" || id == "fwd:new-empty") {
        f = ForwardState{};
        f.formOpen = true;
        if (!app.data.hosts.empty())
            f.hostId = app.data.hosts.front().id;
        return true;
    }
    if (id.rfind("fwd:edit:", 0) == 0) {
        std::string fid = id.substr(std::string("fwd:edit:").size());
        int idx = app.fwdIndex(fid);
        if (idx >= 0) {
            const PortForward fw = app.data.forwards[(size_t)idx];
            f = ForwardState{};
            f.formOpen = true;
            f.editingId = fid;
            f.name = fw.name;
            f.kind = kindFromIndex(kindIndex(fw.kind));
            f.bindHost = fw.bind_host;
            f.bindPort = std::to_string(fw.bind_port);
            f.targetHost = fw.target_host.value_or("");
            f.targetPort = fw.target_port ? std::to_string(*fw.target_port) : std::string();
            f.hostId = fw.host_id;
            f.autoStart = fw.auto_start;
        }
        return true;
    }
    if (id == "fwd:form-close" || id == "fwd:cancel") {
        f.formOpen = false;
        f.editingId.reset();
        f.confirmDelete = false;
        f.errors = FwdErrors{};
        return true;
    }
    if (id == "fwd:delete-ask") {
        if (f.editingId)
            f.confirmDelete = true;
        return true;
    }
    if (id == "fwd:delete-cancel") {
        f.confirmDelete = false;
        return true;
    }
    if (id == "fwd:delete-confirm") {
        if (f.editingId) {
            int idx = app.fwdIndex(*f.editingId);
            if (idx >= 0) {
                std::string rid = app.data.forwards[(size_t)idx].id;
                app.data.forwards.erase(app.data.forwards.begin() + idx);
                app.fwdRunning.erase(rid);
                f.formOpen = false;
                f.editingId.reset();
                f.confirmDelete = false;
                f.errors = FwdErrors{};
                app.addToast(ToastKind::Success, "Forward rule deleted");
            }
        }
        return true;
    }
    if (id == "fwd:save" || id.rfind("submit:fwd:", 0) == 0) {
        if (f.formOpen)
            fwdSave(app);
        return true;
    }
    if (id.rfind("fwd:kind:", 0) == 0) {
        int idx = 0;
        try {
            idx = std::stoi(id.substr(std::string("fwd:kind:").size()));
        } catch (...) {
            idx = 0;
        }
        f.kind = kindFromIndex(std::clamp(idx, 0, 2));
        f.errors.targetHost.clear();
        f.errors.targetPort.clear();
        return true;
    }
    if (id.rfind("fwd:host:", 0) == 0) {
        int idx = -1;
        try {
            idx = std::stoi(id.substr(std::string("fwd:host:").size()));
        } catch (...) {
            idx = -1;
        }
        if (idx >= 0 && idx < (int)app.data.hosts.size()) {
            f.hostId = app.data.hosts[(size_t)idx].id;
            f.errors.host.clear();
        }
        return true;
    }
    if (id == "fwd:auto-form") {
        f.autoStart = !f.autoStart;
        return true;
    }
    if (id.rfind("fwd:auto:", 0) == 0) {
        std::string fid = id.substr(std::string("fwd:auto:").size());
        int idx = app.fwdIndex(fid);
        if (idx >= 0)
            app.data.forwards[(size_t)idx].auto_start = !app.data.forwards[(size_t)idx].auto_start;
        return true;
    }
    if (id.rfind("fwd:start:", 0) == 0) {
        std::string fid = id.substr(std::string("fwd:start:").size());
        int idx = app.fwdIndex(fid);
        if (idx < 0)
            return true;
        const PortForward fw = app.data.forwards[(size_t)idx];
        std::string route = app.forwardRoute(fw);
        if (app.fwdRunning.count(fid)) {
            app.fwdRunning.erase(fid);
            app.addToast(ToastKind::Info, "Forward stopped: " + route);
        } else {
            app.fwdRunning.insert(fid);
            app.addToast(ToastKind::Success, "Forward started: " + route);
        }
        return true;
    }
    return false;
}
