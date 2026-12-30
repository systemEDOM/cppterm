#include "app/live.h"
#include "app/app.h"
#include "platform/platform.h"
#include "core/key_import.h"
#include "core/text_util.h"
#include <QCoreApplication>
#include <QtCore/qnamespace.h>
#include <sodium.h>
#include <filesystem>
#include <fstream>
#include <thread>
#include <chrono>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <algorithm>

namespace fs = std::filesystem;
namespace json = cppterm::json;
using cppterm::lowerAscii;
using cppterm::trim;

namespace {

std::string currentExePathUtf8();

std::string clipReadText() {
    return platform::clipboardRead();
}
void clipWriteText(const std::string& s) {
    platform::clipboardWrite(s);
}
std::string homeDir() {
    return platform::homeDir();
}
std::string pathUtf8(const fs::path& p) {
    auto u = p.u8string();
    return std::string((const char*)u.data(), u.size());
}
std::vector<std::string> splitOn(const std::string& s, char sep) {
    std::vector<std::string> out;
    std::string cur;
    for (char c : s) {
        if (c == sep) {
            if (!cur.empty())
                out.push_back(cur);
            cur.clear();
        } else
            cur.push_back(c);
    }
    if (!cur.empty())
        out.push_back(cur);
    return out;
}
std::vector<std::string> remoteSegs(const std::string& abs) {
    std::vector<std::string> out;
    for (auto& p : splitOn(abs, '/'))
        if (!p.empty() && p != ".")
            out.push_back(p);
    return out;
}
std::string remoteAbs(const std::vector<std::string>& segs) {
    if (segs.empty())
        return "/";
    std::string p = "/";
    for (size_t i = 0; i < segs.size(); ++i) {
        if (i)
            p += "/";
        p += segs[i];
    }
    return p;
}
#ifdef _WIN32
constexpr char kLocalSep = '\\';
constexpr const char* kLocalRoot = "C:\\";
#else
constexpr char kLocalSep = '/';
constexpr const char* kLocalRoot = "/";
#endif
std::string localAbs(const std::vector<std::string>& segs) {
    // kLocalRoot already ends with its separator on both platforms ("C:\\" / "/").
    std::string p = kLocalRoot;
    for (size_t i = 0; i < segs.size(); ++i) {
        if (i)
            p += kLocalSep;
        p += segs[i];
    }
    return p;
}
std::string localJoin(const std::string& dir, const std::string& name) {
    if (dir.empty())
        return name;
    if (dir.back() == kLocalSep || dir.back() == '/') {
        // On POSIX kLocalSep is '/', so "//" collapses naturally; on Windows a trailing
        // separator also means no extra one is required.
        return dir + name;
    }
    return dir + kLocalSep + name;
}
std::vector<std::string> localSegsFromAbs(const std::string& abs) {
    std::vector<std::string> out;
    std::string s = abs;
#ifdef _WIN32
    if (s.size() >= 2 && s[1] == ':')
        s = s.substr(2);
#endif
    for (char& c : s)
        if (c == '\\')
            c = '/';
    for (auto& p : splitOn(s, '/'))
        if (!p.empty() && p != ".")
            out.push_back(p);
    return out;
}
std::string key(const std::vector<std::string>& segs, const std::string& sep) {
    std::string out;
    for (size_t i = 0; i < segs.size(); ++i) {
        if (i)
            out += sep;
        out += segs[i];
    }
    return out;
}

std::string formatFileTime(fs::file_time_type ft) {
    auto sctp = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
        ft - fs::file_time_type::clock::now() + std::chrono::system_clock::now());
    std::time_t t = std::chrono::system_clock::to_time_t(sctp);
    return formatDate((int64_t)t * 1000LL);
}

std::vector<FileEntry> enumerateLocal(const std::vector<std::string>& segs) {
    std::vector<FileEntry> out;
    std::error_code ec;
    fs::path dir = fs::u8path(localAbs(segs));
    if (!fs::exists(dir, ec) || !fs::is_directory(dir, ec))
        return out;
    for (auto it = fs::directory_iterator(dir, fs::directory_options::skip_permission_denied, ec);
         !ec && it != fs::directory_iterator(); it.increment(ec)) {
        const auto& e = it->path();
        std::string name = pathUtf8(e.filename());
        if (name.size() > 5 && name.compare(name.size() - 5, 5, ".part") == 0)
            continue;
        FileEntry fe;
        fe.name = name;
        std::error_code e2;
        bool isDir = it->is_directory(e2);
        fe.kind = isDir ? FileKind::Dir : kindForName(name);
        fe.size = isDir ? 0 : (uint64_t)it->file_size(e2);
        auto ft = it->last_write_time(e2);
        fe.modified = e2 ? "" : formatFileTime(ft);
        out.push_back(std::move(fe));
    }
    std::sort(out.begin(), out.end(), [](const FileEntry& a, const FileEntry& b) {
        if ((a.kind == FileKind::Dir) != (b.kind == FileKind::Dir))
            return a.kind == FileKind::Dir;
        return lowerAscii(a.name) < lowerAscii(b.name);
    });
    return out;
}

void syncSystemTheme(App& app) {
    app.systemDark = platform::systemPrefersDark();
}

QJsonObject settingsToJson(const SettingsState& s) {
    QJsonObject j;
    const char* theme = s.theme == ThemePref::Dark ? "dark" : s.theme == ThemePref::Light ? "light" : "system";
    j.insert("theme", json::str(theme));
    j.insert("terminal_font_family", json::str("JetBrains Mono"));
    j.insert("terminal_font_size", static_cast<double>(s.termPx));
    j.insert("scrollback_lines", json::integer(s.scrollback));
    j.insert("auto_lock_minutes", json::integer(s.autoLockMin));
    j.insert("lock_disconnects_sessions", s.lockDisconnects);
    j.insert("confirm_snippet_run", s.confirmSnippetRun);
    j.insert("start_sftp_at_home", s.startSftpAtHome);
    j.insert("restore_workspace", s.restoreWorkspace);
    j.insert("check_updates_on_startup", s.checkUpdatesOnStartup);
    j.insert("auto_download_updates", s.autoDownloadUpdates);
    return j;
}
void jsonToSettings(const QJsonObject& j, SettingsState& s) {
    std::string th = json::strOr(j, "theme", "system");
    if (th == "dark")
        s.theme = ThemePref::Dark;
    else if (th == "light")
        s.theme = ThemePref::Light;
    else
        s.theme = ThemePref::System;
    double px = json::doubleOr(j, "terminal_font_size", 13.5);
    if (!std::isfinite(px))
        px = 13.5;
    s.termPx = (float)std::clamp(px, 10.0, 28.0);
    int64_t sb = json::intOr(j, "scrollback_lines", 10000);
    s.scrollback = (int)std::clamp<int64_t>(sb, 1000, 100000);
    // Options: 10, 30 or 0 = Always (never auto-lock). Map legacy 5/15/60 values.
    int64_t al = json::intOr(j, "auto_lock_minutes", 10);
    s.autoLockMin = al <= 0 ? 0 : (al <= 15 ? 10 : 30);
    s.lockDisconnects = json::boolOr(j, "lock_disconnects_sessions", s.lockDisconnects);
    s.confirmSnippetRun = json::boolOr(j, "confirm_snippet_run", s.confirmSnippetRun);
    s.startSftpAtHome = json::boolOr(j, "start_sftp_at_home", s.startSftpAtHome);
    s.restoreWorkspace = json::boolOr(j, "restore_workspace", s.restoreWorkspace);
    s.checkUpdatesOnStartup = json::boolOr(j, "check_updates_on_startup", s.checkUpdatesOnStartup);
    s.autoDownloadUpdates = json::boolOr(j, "auto_download_updates", s.autoDownloadUpdates);
}

void reloadData(App& app, LiveBackend& b) {
    std::string err;
    DemoData d;
    if (b.vault.loadAll(d, &err)) {
        app.data = d;
        b.persisted = d;
    }
}

// Rebuild the settings persisted snapshot string from app settings.
std::string settingsSnapshot(const SettingsState& s) {
    return json::dumpString(settingsToJson(s));
}

QJsonObject workspaceToJson(const App& app) {
    QJsonObject j;
    j.insert("version", 1);
    QJsonArray tabs;
    int activeIdx = -1, secondaryIdx = -1;
    for (auto& t : app.tabs) {
        if (!t.live || !t.profile.host_id)
            continue;
        int idx = static_cast<int>(tabs.size());
        if (app.activeTab && t.id == *app.activeTab)
            activeIdx = idx;
        if (app.splitTab && t.id == *app.splitTab)
            secondaryIdx = idx;
        QJsonObject e;
        e.insert("host_id", json::qs(*t.profile.host_id));
        if (t.profile.identity_id)
            e.insert("identity_id", json::qs(*t.profile.identity_id));
        e.insert("kind", QStringLiteral("terminal"));
        tabs.append(e);
    }
    j.insert("tabs", tabs);
    j.insert("active", activeIdx >= 0 ? QJsonValue(activeIdx) : QJsonValue(QJsonValue::Null));
    bool split = app.splitTab.has_value() && secondaryIdx >= 0;
    j.insert("secondary", split && secondaryIdx >= 0 ? QJsonValue(secondaryIdx) : QJsonValue(QJsonValue::Null));
    j.insert("split", split);
    return j;
}

Tab makeLiveTab(int id, const Host& host, const HostIdentity& identity, ConnStatus status) {
    Tab t;
    t.id = id;
    t.live = true;
    t.status = status;
    t.profile = SessionProfile::make(host.id, host.label, host.hostname, host.port, identity.username, identity.id);
    t.liveCols = 120;
    t.liveRows = 34;
    return t;
}

}  // namespace

// ============================ LiveBackend core ============================

LivePane* LiveBackend::paneForTab(int tabId) {
    auto it = panes.find(tabId);
    return it == panes.end() ? nullptr : &it->second;
}

VtSnapshot LiveBackend::snapshotForTab(int tabId) {
    auto it = panes.find(tabId);
    if (it == panes.end() || !it->second.vt)
        return VtSnapshot{};
    return it->second.vt->snapshot();
}

bool LiveBackend::drainUI(App& app) {
    std::deque<std::function<void(App&)>> tasks;
    {
        std::lock_guard<std::mutex> lk(uiMutex);
        tasks.swap(uiTasks);
    }
    bool any = !tasks.empty();
    for (auto& fn : tasks)
        fn(app);
    return any;
}

bool LiveBackend::buildAuth(const Host& host, const HostIdentity& identity, cppterm::SshAuth& auth, std::string& err) {
    auth = cppterm::SshAuth{};
    auth.username = identity.username;
    std::string who = host.label + " (" + identity.username + ")";
    if (identity.auth_method == "password") {
        auth.kind = cppterm::SshAuthKind::Password;
        if (identity.password_sealed.empty()) {
            err = "No saved password for " + who + ".";
            return false;
        }
        if (!vault.openSecretString("hosts", identity.id, "password", identity.password_sealed, auth.password)) {
            err = "Couldn't decrypt the saved password for " + who + ".";
            return false;
        }
        return true;
    }
    if (identity.auth_method == "key") {
        auth.kind = cppterm::SshAuthKind::Key;
        if (!identity.key_id) {
            err = "No SSH key is assigned to " + who + ".";
            return false;
        }
        const SshKey* k = nullptr;
        for (auto& kk : persisted.keys)
            if (kk.id == *identity.key_id)
                k = &kk;
        if (!k) {
            err = "The SSH key for " + who + " is missing.";
            return false;
        }
        if (!vault.openSecretString("ssh_keys", k->id, "private_key", k->private_key_sealed, auth.privateKeyOpenSsh)) {
            err = "Couldn't decrypt the SSH key for " + who + ".";
            return false;
        }
        auth.publicKeyOpenSsh = k->public_key;
        if (k->has_passphrase && !k->passphrase_sealed.empty()) {
            std::string pp;
            if (vault.openSecretString("ssh_keys", k->id, "passphrase", k->passphrase_sealed, pp))
                auth.keyPassphrase = pp;
            if (!pp.empty())
                sodium_memzero(pp.data(), pp.size());
        }
        return true;
    }
    auth.kind = cppterm::SshAuthKind::Agent;
    return true;
}

void LiveBackend::attachPane(App& app, int tabId, const std::shared_ptr<cppterm::SshSession>& ssh, int cols, int rows) {
    auto* tab = app.tabById(tabId);
    if (!tab) {
        ssh->close();
        return;
    }
    auto& pane = panes[tabId];
    pane.tabId = tabId;
    pane.hostId = tab->profile.host_id.value_or("");
    pane.ssh = ssh;
    pane.cols = cols;
    pane.rows = rows;
    pane.vt = std::make_unique<VtTerminal>(cols, rows, app.settings.scrollback);
    pane.attached = true;
    pane.connectedAt = app.now;
    tab->status = ConnStatus::Connected;
    tab->error.clear();
    tab->live = true;
    tab->liveCols = cols;
    tab->liveRows = rows;
    app.focusedTerminal = tabId;
}

void LiveBackend::closePane(int tabId) {
    auto it = panes.find(tabId);
    if (it != panes.end()) {
        if (it->second.ssh)
            it->second.ssh->close();
        panes.erase(it);
    }
    if (pendingPromptTabId == tabId) {
        pendingPromptTabId = -1;
        pendingPromptHostId.clear();
        pendingPromptIdentityId.clear();
        pendingSsh.reset();
    }
}

void LiveBackend::closeAllPanes() {
    for (auto& kv : forwarders)
        if (kv.second)
            kv.second->stop();
    forwarders.clear();
    for (auto& kv : panes)
        if (kv.second.ssh)
            kv.second.ssh->close();
    panes.clear();
    if (pendingSsh)
        pendingSsh->close();
    pendingSsh.reset();
    pendingPromptTabId = -1;
    pendingPromptHostId.clear();
    pendingPromptIdentityId.clear();
    closeSftp();
}

void LiveBackend::connectHostAsync(App& app, const Host& host, const HostIdentity& identity, int tabId, bool isSplit) {
    cppterm::SshAuth auth;
    std::string err;
    if (!buildAuth(host, identity, auth, err)) {
        if (auto* tb = app.tabById(tabId)) {
            tb->status = ConnStatus::Failed;
            tb->error = err;
        }
        app.addToast(ToastKind::Danger, "Couldn't connect to " + host.label + ": " + err);
        return;
    }
    std::vector<KnownHost> known = app.data.known_hosts;
    auto ssh = std::make_shared<cppterm::SshSession>();
    LiveBackend* self = this;
    std::string hostId = host.id;
    std::string identityId = identity.id;
    std::string identityUsername = identity.username;
    std::thread([self, ssh, host, identityId, identityUsername, auth = std::move(auth), known, tabId,
                 hostId]() mutable {
        std::string e;
        auto res = ssh->connect(host.hostname, host.port, known, 12000, e);
        if (res == cppterm::SshSession::ConnectResult::Failed) {
            if (!auth.password.empty())
                sodium_memzero(auth.password.data(), auth.password.size());
            if (!auth.privateKeyOpenSsh.empty())
                sodium_memzero(auth.privateKeyOpenSsh.data(), auth.privateKeyOpenSsh.size());
            self->postUI([tabId, e, label = host.label](App& a) {
                if (auto* tb = a.tabById(tabId)) {
                    tb->status = ConnStatus::Failed;
                    tb->error = e;
                }
                a.addToast(ToastKind::Danger, "Couldn't connect to " + label + ": " + e);
            });
            return;
        }
        if (res == cppterm::SshSession::ConnectResult::Mismatch) {
            if (!auth.password.empty())
                sodium_memzero(auth.password.data(), auth.password.size());
            if (!auth.privateKeyOpenSsh.empty())
                sodium_memzero(auth.privateKeyOpenSsh.data(), auth.privateKeyOpenSsh.size());
            self->postUI([tabId, label = host.label](App& a) {
                if (auto* tb = a.tabById(tabId)) {
                    tb->status = ConnStatus::Failed;
                    tb->error = "Host key mismatch — connection blocked. Open Known hosts to verify and replace the "
                                "trusted key.";
                }
                a.addToast(ToastKind::Danger, "Host key mismatch — connection blocked for " + label + ".");
            });
            return;
        }
        if (res == cppterm::SshSession::ConnectResult::UnknownHostKey) {
            auto info = ssh->presentedKey();
            self->postUI([self, tabId, hostId, host, identityId, identityUsername, ssh, auth, info](App& a) {
                if (!a.tabById(tabId))
                    return;
                if (a.overlay != Overlay::None) {
                    if (auto* tb = a.tabById(tabId)) {
                        tb->status = ConnStatus::Failed;
                        tb->error = "Host key was not trusted.";
                    }
                    return;
                }
                self->pendingPromptTabId = tabId;
                self->pendingPromptHostId = hostId;
                self->pendingPromptIdentityId = identityId;
                self->pendingSsh = ssh;
                self->pendingAuth = auth;
                self->pendingKeyInfo = info;
                a.hostKey = HostKeyState{};
                a.hostKey.active = true;
                a.hostKey.hostId = hostId;
                a.hostKey.hostLabel = host.label;
                a.hostKey.target = hostTargetFull(host.hostname, host.port, identityUsername);
                a.hostKey.keyType = info.key_type;
                a.hostKey.fingerprint = info.fingerprint;
                a.hostKey.mismatch = false;
                if (auto* tb = a.tabById(tabId))
                    tb->status = ConnStatus::WaitingHostKey;
                a.overlay = Overlay::HostKey;
            });
            return;
        }
        // Host key verified: authenticate and open shell.
        if (!ssh->authenticate(auth, e)) {
            if (!auth.password.empty())
                sodium_memzero(auth.password.data(), auth.password.size());
            if (!auth.privateKeyOpenSsh.empty())
                sodium_memzero(auth.privateKeyOpenSsh.data(), auth.privateKeyOpenSsh.size());
            self->postUI([tabId, e, label = host.label](App& a) {
                if (auto* tb = a.tabById(tabId)) {
                    tb->status = ConnStatus::Failed;
                    tb->error = e;
                }
                a.addToast(ToastKind::Danger, "Couldn't connect to " + label + ": " + e);
            });
            return;
        }
        if (!auth.password.empty())
            sodium_memzero(auth.password.data(), auth.password.size());
        if (!auth.privateKeyOpenSsh.empty())
            sodium_memzero(auth.privateKeyOpenSsh.data(), auth.privateKeyOpenSsh.size());
        if (!ssh->startShell(120, 34, e)) {
            self->postUI([tabId, e, label = host.label](App& a) {
                if (auto* tb = a.tabById(tabId)) {
                    tb->status = ConnStatus::Failed;
                    tb->error = e;
                }
                a.addToast(ToastKind::Danger, "Couldn't start a shell on " + label + ": " + e);
            });
            return;
        }
        self->postUI([self, tabId, ssh](App& a) { self->attachPane(a, tabId, ssh, 120, 34); });
    }).detach();
}

void LiveBackend::loadSettingsIntoApp(App& app) {
    std::string raw;
    if (vault.getSetting("app.settings.v1", raw)) {
        QJsonObject stored;
        if (json::decodeSettingsRow(raw, stored))
            jsonToSettings(stored, app.settings);
    }
    updaterSettingsSnapshot = settingsSnapshot(app.settings);
}

void LiveBackend::saveSettingsFromApp(App& app) {
    std::string snap = settingsSnapshot(app.settings);
    if (snap == updaterSettingsSnapshot)
        return;
    if (vault.saveSettingsJson(settingsToJson(app.settings)))
        updaterSettingsSnapshot = snap;
    else
        app.addToast(ToastKind::Danger, "Couldn't save settings: " + vault.lastError);
}

void LiveBackend::restoreWorkspace(App& app) {
    app.tabs.clear();
    app.nextTabId = 1;
    app.activeTab.reset();
    app.splitTab.reset();
    app.focusedTerminal.reset();
    app.focusPane = 0;
    if (!app.settings.restoreWorkspace) {
        editorWorkspaceSnapshot = json::dumpString(workspaceToJson(app));
        return;
    }
    const QJsonObject ws = cppterm::loadWorkspaceLayout(paths);
    const QJsonArray tabs = ws.value("tabs").toArray();
    std::vector<int> added;
    std::vector<int> origToAdded(tabs.size(), -1);
    for (int ti = 0; ti < tabs.size(); ++ti) {
        const QJsonValue& te = tabs.at(ti);
        if (!te.isObject())
            continue;
        const QJsonObject to = te.toObject();
        const std::string hostId = json::strOr(to, "host_id");
        const std::string identityId = json::strOr(to, "identity_id");
        const Host* h = hostId.empty() ? nullptr : app.data.hostById(hostId);
        const HostIdentity* ident = nullptr;
        if (h) {
            if (!identityId.empty())
                ident = h->identityById(identityId);
            if (!ident)
                ident = h->defaultIdentity();
        } else if (!hostId.empty()) {
            // Migrated/merged workspaces may have stored an identity id in host_id.
            for (const auto& hh : app.data.hosts) {
                if (const HostIdentity* found = hh.identityById(hostId)) {
                    h = &hh;
                    ident = found;
                    break;
                }
            }
        }
        if (!h || !ident)
            continue;
        // Dedupe by host + username (keep first).
        const std::string wantedKey = hostIdentityNaturalKey(h->id, ident->username);
        bool duplicate = false;
        for (const auto& existing : app.tabs) {
            if (existing.profile.host_id && *existing.profile.host_id == h->id &&
                hostIdentityNaturalKey(*existing.profile.host_id, existing.profile.username) == wantedKey) {
                duplicate = true;
                break;
            }
        }
        if (duplicate)
            continue;
        int id = app.nextTabId++;
        Tab t = makeLiveTab(id, *h, *ident, ConnStatus::Disconnected);
        t.liveCols = 120;
        t.liveRows = 34;
        app.tabs.push_back(std::move(t));
        origToAdded[(size_t)ti] = (int)added.size();
        added.push_back(id);
    }
    if (!added.empty()) {
        int ai = -1, si = -1;
        const QJsonValue activeVal = ws.value("active");
        if (activeVal.isDouble())
            ai = static_cast<int>(activeVal.toInteger());
        const QJsonValue secondaryVal = ws.value("secondary");
        if (secondaryVal.isDouble())
            si = static_cast<int>(secondaryVal.toInteger());
        bool split = json::boolOr(ws, "split", false);
        auto mapAdded = [&](int orig) -> int {
            if (orig < 0 || orig >= (int)origToAdded.size())
                return -1;
            return origToAdded[(size_t)orig];
        };
        const int aidx = mapAdded(ai);
        const int sidx = mapAdded(si);
        if (aidx >= 0 && aidx < (int)added.size())
            app.activeTab = added[(size_t)aidx];
        if (split && sidx >= 0 && sidx < (int)added.size())
            app.splitTab = added[(size_t)sidx];
        if (app.activeTab && app.splitTab && *app.activeTab == *app.splitTab)
            app.splitTab.reset();
        if (!app.activeTab)
            app.activeTab = added[0];
        app.focusedTerminal = app.activeTab;
    }
    editorWorkspaceSnapshot = json::dumpString(workspaceToJson(app));
}

void LiveBackend::persistWorkspace(App& app) {
    const std::string snap = json::dumpString(workspaceToJson(app));
    if (snap == editorWorkspaceSnapshot)
        return;
    if (cppterm::saveWorkspaceLayout(paths, workspaceToJson(app)))
        editorWorkspaceSnapshot = snap;
    else
        app.addToast(ToastKind::Danger, "Couldn't save the workspace.");
}

void LiveBackend::afterEnterUnlocked(App& app) {
    loadSettingsIntoApp(app);
    reloadData(app, *this);
    keychainAvailable = vault.meta().keychain_enabled;
    app.mode = AppMode::Unlocked;
    app.overlay = Overlay::None;
    app.view = MainView::Terminal;
    app.sidebarCollapsed = false;
    app.filesDock = false;
    app.lastActivityAt = app.now;
    restoreWorkspace(app);
    editorWorkspaceSnapshot = json::dumpString(workspaceToJson(app));
    if (updaterEnabled) {
        cppterm::updater::confirmHealthy(currentExePathUtf8(), CURRENT_VERSION, paths.updaterStateFile);
        if (app.updater.phase != "Ready" && app.settings.checkUpdatesOnStartup)
            startUpdaterCheck(app, true);
    }
}

void LiveBackend::enterLocked(App& app, bool explicitLock, const std::string& error) {
    app.cancelDrag();
    closeAllPanes();
    if (explicitLock)
        vault.explicitLock();
    else
        vault.autoLock();
    keychainAvailable = vault.meta().keychain_enabled;
    app.mode = AppMode::Locked;
    app.lastActivityAt = 0.0;
    app.overlay = Overlay::None;
    app.locked = LockedState{};
    app.locked.error = error;
    app.tabMenu = TabMenuState{};
    app.keyImportScan.reset();
    app.tabs.clear();
    app.activeTab.reset();
    app.splitTab.reset();
    app.focusedTerminal.reset();
    app.focusPane = 0;
    app.filesDock = false;
    app.view = MainView::Terminal;
    app.sftp.drag.reset();
    app.onboarding = OnboardingState{};
    app.hostForm = HostForm{};
    app.keychain = KeychainState{};
    app.snippet = SnippetState{};
    app.fwd = ForwardState{};
    app.ie = ImportExportState{};
    // Updater: drop transient work on lock, keep a Ready/Available result for the next unlock.
    ++updaterEpoch;
    updaterRunning = false;
    if (app.updater.phase == "Checking" || app.updater.phase == "Downloading") {
        app.updater.phase = "Idle";
        app.updater.message.clear();
        app.updater.detail.clear();
    }
    if (app.updater.phase != "Available")
        updaterCandidate.reset();
    app.updater.restartConfirm = false;
    app.updater.pendingSessions = 0;
}

bool LiveBackend::tick(App& app) {
    // Idle auto-lock: 10/30 minutes; 0 = Always (never auto-lock while the app is open).
    if (app.mode == AppMode::Unlocked && app.settings.autoLockMin > 0) {
        if (app.lastActivityAt <= 0.0)
            app.lastActivityAt = app.now;
        const double idleLimit = app.settings.autoLockMin * 60.0;
        if (app.now - app.lastActivityAt >= idleLimit) {
            enterLocked(app, false, "");
            app.addToast(ToastKind::Info, "Vault locked after inactivity");
            return true;
        }
    }
    bool changed = drainUI(app);
    // If a TOFU prompt disappeared without going through hostkey:cancel (Esc/scrim), fail the pending tab cleanly.
    if (pendingPromptTabId >= 0 && app.overlay != Overlay::HostKey) {
        if (pendingSsh)
            pendingSsh->close();
        pendingSsh.reset();
        if (auto* tb = app.tabById(pendingPromptTabId)) {
            if (tb->status == ConnStatus::WaitingHostKey || tb->status == ConnStatus::Connecting) {
                tb->status = ConnStatus::Failed;
                tb->error = "Host key was not trusted.";
            }
        }
        pendingPromptTabId = -1;
        pendingPromptHostId.clear();
        pendingPromptIdentityId.clear();
        app.hostKey.active = false;
        changed = true;
    }
    for (auto& kv : panes) {
        LivePane& pane = kv.second;
        if (!pane.attached || !pane.ssh || !pane.vt)
            continue;
        std::string out;
        if (pane.ssh->takeOutput(out)) {
            pane.vt->feed(out.data(), out.size());
            std::string rep = pane.vt->takeReplies();
            if (!rep.empty())
                pane.ssh->sendInput(rep);
            changed = true;
        }
        Tab* tb = app.tabById(pane.tabId);
        if (!tb)
            continue;
        if (pane.ssh->isClosed() && tb->status == ConnStatus::Connected) {
            tb->status = ConnStatus::Disconnected;
            std::string ie = pane.ssh->takeIoError();
            tb->error = ie.empty() ? "Connection closed." : ie;
            app.addToast(ToastKind::Info, "Connection closed.");
            changed = true;
        }
        if (tb->status == ConnStatus::Connected) {
            pane.cols = tb->liveCols;
            pane.rows = tb->liveRows;
        }
    }
    return changed;
}

// ============================ SFTP helpers ============================

void LiveBackend::closeSftp() {
    if (sftpSsh) {
        sftpSsh->close();
        sftpSsh.reset();
    }
    sftpHostId.clear();
    sftpIdentityId.clear();
    sftpRemoteCwd.clear();
    sftpLocalCwd.clear();
}

void LiveBackend::refreshLocalDir(const std::string& absPath) {
    // caller updates app.sftp.localPath; this helper is not used directly.
    (void)absPath;
}

void LiveBackend::refreshRemoteDir(const std::string& remotePath) {
    (void)remotePath;
}

bool LiveBackend::ensureSftp(App& app, std::string* errOut) {
    Tab* ft = app.focusedTab();
    if (!ft)
        ft = app.activeTabPtr();
    if (!ft) {
        if (errOut)
            *errOut = "Open a host session before browsing files.";
        return false;
    }
    Host* host = ft->profile.host_id ? app.hostById(*ft->profile.host_id) : nullptr;
    if (!host) {
        if (errOut)
            *errOut = "Open a host session before browsing files.";
        return false;
    }
    const HostIdentity* ident = nullptr;
    if (ft->profile.identity_id)
        ident = host->identityById(*ft->profile.identity_id);
    if (!ident)
        ident = host->identityByUsername(ft->profile.username);
    if (!ident)
        ident = host->defaultIdentity();
    if (!ident) {
        if (errOut)
            *errOut = "This host has no saved user.";
        return false;
    }
    if (sftpSsh && sftpHostId == host->id && sftpIdentityId == ident->id)
        return true;
    closeSftp();
    cppterm::SshAuth auth;
    std::string err;
    if (!buildAuth(*host, *ident, auth, err)) {
        if (errOut)
            *errOut = err;
        return false;
    }
    auto ssh = std::make_shared<cppterm::SshSession>();
    auto res = ssh->connect(host->hostname, host->port, app.data.known_hosts, 12000, err);
    if (res != cppterm::SshSession::ConnectResult::Ok) {
        if (!auth.password.empty())
            sodium_memzero(auth.password.data(), auth.password.size());
        if (!auth.privateKeyOpenSsh.empty())
            sodium_memzero(auth.privateKeyOpenSsh.data(), auth.privateKeyOpenSsh.size());
        if (errOut)
            *errOut = res == cppterm::SshSession::ConnectResult::Mismatch ? "Host key mismatch." : err;
        return false;
    }
    bool authOk = ssh->authenticate(auth, err);
    if (!auth.password.empty())
        sodium_memzero(auth.password.data(), auth.password.size());
    if (!auth.privateKeyOpenSsh.empty())
        sodium_memzero(auth.privateKeyOpenSsh.data(), auth.privateKeyOpenSsh.size());
    if (!authOk) {
        if (errOut)
            *errOut = err;
        return false;
    }
    if (!ssh->sftpInit(err)) {
        ssh->close();
        if (errOut)
            *errOut = err;
        return false;
    }
    sftpSsh = ssh;
    sftpHostId = host->id;
    sftpIdentityId = ident->id;
    std::string home = ".";
    std::string herr;
    std::string remoteHome = "/";
    if (ssh->sftpHome(remoteHome, herr)) { /* ok */
    } else
        remoteHome = "/";
    sftpRemoteCwd = app.settings.startSftpAtHome ? remoteHome : "/";
    sftpLocalCwd = homeDir();
    // Build demo-like SFTP UI state.
    app.sftp = SftpState::blank();
    app.sftp.connected = true;
    app.sftp.activeSide = Side::Local;
    app.sftp.localPath = localSegsFromAbs(sftpLocalCwd);
    app.sftp.remotePath = remoteSegs(sftpRemoteCwd);
    std::string lk = "/" + key(app.sftp.localPath, "/");
    app.sftp.localDirs[lk] = enumerateLocal(app.sftp.localPath);
    std::string rk = "/" + key(app.sftp.remotePath, "/");
    std::vector<FileEntry> remoteEntries;
    if (ssh->sftpList(remoteAbs(app.sftp.remotePath), remoteEntries, err))
        app.sftp.remoteDirs[rk] = remoteEntries;
    else {
        app.sftp.error = err;
        app.addToast(ToastKind::Danger, "Couldn't list remote folder: " + err);
    }
    (void)home;
    return true;
}

// ============================ App live entry points ============================

void App::liveBoot() {
    live = true;
    now = 0.0;
    lastActivityAt = 0.0;
    backend = std::make_unique<LiveBackend>();
    backend->paths = cppterm::AppPaths::discover();
    overlay = Overlay::None;
    view = MainView::Terminal;
    sidebarCollapsed = false;
    sidebarFilter = SidebarFilter{};
    filesDock = false;
    sidebarWidth = metrics::SIDEBAR_W;
    filesDockWidth = 0.0f;
    shellDrag = ShellDrag::None;
    sftpPaneAreaValid[0] = sftpPaneAreaValid[1] = false;
    sftpRows[0].clear();
    sftpRows[1].clear();
    tabs.clear();
    activeTab.reset();
    splitTab.reset();
    focusedTerminal.reset();
    focusPane = 0;
    nextTabId = 1;
    data = DemoData{};
    hostKey = HostKeyState{};
    hostForm = HostForm{};
    onboarding = OnboardingState{};
    locked = LockedState{};
    palette = PaletteState{};
    tabMenu = TabMenuState{};
    keyImportScan.reset();
    sftp = SftpState::blank();
    fwdRunning.clear();
    toasts.clear();
    updater = LiveUpdaterUi{};
    settings = SettingsState{};
    settings.theme = ThemePref::System;
    settings.termPx = 13.5f;
    syncSystemTheme(*this);
    backend->updaterSettingsSnapshot.clear();
    backend->editorWorkspaceSnapshot.clear();
    if (!cppterm::Vault::exists(backend->paths.vaultDb)) {
        mode = AppMode::Onboarding;
        backend->keychainAvailable = false;
        return;
    }
    std::string err;
    if (!backend->vault.open(backend->paths.vaultDb, &err)) {
        mode = AppMode::Locked;
        locked = LockedState{};
        locked.error = "CppTerm couldn't open the local vault: " + err;
        backend->keychainAvailable = false;
        return;
    }
    mode = AppMode::Locked;
    locked = LockedState{};
    backend->keychainAvailable = backend->vault.meta().keychain_enabled;
    if (backend->keychainAvailable) {
        std::string unlockErr;
        if (backend->vault.unlockWithKeychain(&unlockErr)) {
            locked = LockedState{};
            backend->afterEnterUnlocked(*this);
        }
    }
}

void App::liveTick() {
    if (!backend)
        return;
    backend->tick(*this);
}

void App::liveLock() {
    if (!backend)
        return;
    backend->enterLocked(*this, true);
}

void App::liveUnlockWithDevice() {
    if (!backend)
        return;
    std::string err;
    if (!backend->vault.unlockWithKeychain(&err)) {
#ifdef _WIN32
        locked.error = "Windows couldn't unlock the vault. Enter your master password.";
#else
        locked.error = "The saved device key couldn't unlock the vault. Enter your master password.";
#endif
        return;
    }
    locked = LockedState{};
    backend->afterEnterUnlocked(*this);
    addToast(ToastKind::Success, "Vault unlocked");
}

void App::setRememberDevice(bool enabled) {
    if (!live || !backend || mode != AppMode::Unlocked)
        return;
    if (enabled == backend->keychainAvailable)
        return;
    std::string err;
    if (enabled) {
        if (!backend->vault.rememberKeychain(&err)) {
            addToast(ToastKind::Danger, "Couldn't remember this device: " + err);
            return;
        }
        backend->keychainAvailable = true;
        addToast(ToastKind::Success, "This device will unlock without your master password");
    } else {
        if (!backend->vault.forgetKeychain(&err)) {
            addToast(ToastKind::Danger, "Couldn't forget this device: " + err);
            return;
        }
        backend->keychainAvailable = false;
        addToast(ToastKind::Info, "This device is no longer remembered");
    }
}

void App::liveCreateVault() {
    if (!backend)
        return;
    onboarding.pwError.clear();
    onboarding.confirmError.clear();
    size_t chars = 0;
    for (unsigned char c : onboarding.password)
        if ((c & 0xC0) != 0x80)
            ++chars;
    if (chars < 10)
        onboarding.pwError = "Use at least 10 characters for your master password.";
    if (onboarding.password != onboarding.confirm)
        onboarding.confirmError = "Passwords don't match.";
    if (!onboarding.pwError.empty() || !onboarding.confirmError.empty())
        return;
    std::string err;
    if (!backend->vault.create(backend->paths.vaultDb, onboarding.password, &err)) {
        onboarding.pwError = "Couldn't create the vault: " + err;
        return;
    }
    if (onboarding.remember) {
        std::string kerr;
        if (!backend->vault.enableKeychain(onboarding.password, &kerr)) {
#ifdef _WIN32
            addToast(ToastKind::Info, "Vault created, but Windows unlock couldn't be enabled: " + kerr);
#else
            addToast(ToastKind::Info, "Vault created, but device unlock couldn't be enabled: " + kerr);
#endif
        }
    }
    onboarding = OnboardingState{};
    // Persist live default settings.
    backend->updaterSettingsSnapshot.clear();
    backend->afterEnterUnlocked(*this);
    backend->saveSettingsFromApp(*this);
    backend->persistWorkspace(*this);
    addToast(ToastKind::Success, "Local vault created — welcome to CppTerm");
}

bool App::liveDispatch(const std::string& id) {
    if (!backend)
        return false;
    if (id == "locked-unlock") {
        if (locked.password.empty()) {
            locked.error = "Enter your master password.";
            return true;
        }
        std::string err;
        if (!backend->vault.unlock(locked.password, &err)) {
            locked.error = "That password doesn't match this vault. Check it and try again.";
            locked.password.clear();
            return true;
        }
        locked = LockedState{};
        backend->afterEnterUnlocked(*this);
        addToast(ToastKind::Success, "Vault unlocked");
        return true;
    }
    if (mode != AppMode::Unlocked)
        return false;
    return backend->handleLiveCommand(*this, id);
}

void App::livePaint(Ui&) {}
void App::liveSelectHost(const std::string&) {}
void App::liveOpenFilesDock() {}
void App::liveCloseSftp() {
    if (backend)
        backend->closeSftp();
}

// ============================ Live command handling ============================

namespace {

bool sameHostPublic(const Host& a, const Host& b) {
    if (a.label != b.label || a.hostname != b.hostname || a.port != b.port || a.group_id != b.group_id ||
        a.tags != b.tags || a.favorite != b.favorite || a.notes != b.notes)
        return false;
    if (a.identities.size() != b.identities.size())
        return false;
    for (size_t i = 0; i < a.identities.size(); ++i) {
        const HostIdentity& x = a.identities[i];
        const HostIdentity& y = b.identities[i];
        if (x.id != y.id || x.host_id != y.host_id || x.username != y.username || x.auth_method != y.auth_method ||
            x.key_id != y.key_id || x.is_default != y.is_default)
            return false;
    }
    return true;
}

void liveConnectHost(App& app, LiveBackend& b, const std::string& hostId, const std::string& identityId = "",
                     bool forceReconnect = false);
void liveReconnectTab(App& app, LiveBackend& b, int tabId);
bool sameSnippet(const Snippet& a, const Snippet& b) {
    return a.name == b.name && a.command == b.command && a.description == b.description;
}
bool sameKnown(const KnownHost& a, const KnownHost& b) {
    return a.hostname == b.hostname && a.port == b.port && a.key_type == b.key_type &&
           a.fingerprint_sha256 == b.fingerprint_sha256 && a.public_key == b.public_key;
}
bool sameFwd(const PortForward& a, const PortForward& b) {
    return a.host_id == b.host_id && a.name == b.name && a.kind == b.kind && a.bind_host == b.bind_host &&
           a.bind_port == b.bind_port && a.target_host == b.target_host && a.target_port == b.target_port &&
           a.auto_start == b.auto_start;
}

std::vector<std::string> parseTagList(const std::string& tagsCsv) {
    std::vector<std::string> out;
    std::string cur;
    auto flush = [&]() {
        std::string t = trim(cur);
        cur.clear();
        if (t.empty())
            return;
        if (t[0] == '#')
            t = trim(t.substr(1));
        if (t.empty())
            return;
        for (auto& c : t)
            c = (char)std::tolower((unsigned char)c);
        if (t.size() > 48)
            t.resize(48);
        if (std::find(out.begin(), out.end(), t) == out.end())
            out.push_back(t);
    };
    for (char c : tagsCsv) {
        if (c == ',')
            flush();
        else if ((unsigned char)c >= 0x20)
            cur.push_back(c);
    }
    flush();
    std::sort(out.begin(), out.end());
    return out;
}

std::string tagsJoin(const std::vector<std::string>& tags) {
    std::string out;
    for (size_t i = 0; i < tags.size(); ++i) {
        if (i)
            out += ", ";
        out += tags[i];
    }
    return out;
}

struct SftpTransferItem {
    int transferId = 0;
    std::string name;
    uint64_t totalSize = 0;
    std::string localPath;   // upload source
    std::string remoteDir;   // upload destination with trailing '/'
    std::string remotePath;  // download source
    std::string localDir;    // download destination
    std::string destPath;
    std::string destLabel;
    FileEntry entry;
    std::shared_ptr<std::atomic<bool>> cancel;
};

struct SftpTransferResult {
    int transferId = 0;
    std::string name;
    bool ok = false;
    bool cancelled = false;
    std::string error;
    uint64_t total = 0;
    double speed = 0.0;
};

struct SftpRemoteListing {
    bool attempted = false;
    bool ok = false;
    std::vector<FileEntry> entries;
    std::string err;
};

void wipeSshAuth(cppterm::SshAuth& auth) {
    if (!auth.password.empty()) {
        sodium_memzero(auth.password.data(), auth.password.size());
        auth.password.clear();
    }
    if (!auth.privateKeyOpenSsh.empty()) {
        sodium_memzero(auth.privateKeyOpenSsh.data(), auth.privateKeyOpenSsh.size());
        auth.privateKeyOpenSsh.clear();
    }
    if (auth.keyPassphrase && !auth.keyPassphrase->empty()) {
        sodium_memzero(auth.keyPassphrase->data(), auth.keyPassphrase->size());
        auth.keyPassphrase->clear();
    }
}

void finishLiveSftpJob(App& a, LiveBackend& b, TransferDir dir, const std::string& hostId,
                       const std::string& capturedRemoteKey, const SftpRemoteListing& listing,
                       const std::vector<SftpTransferResult>& results) {
    int okCount = 0, failCount = 0;
    std::string singleName, firstError;
    for (const auto& res : results) {
        Transfer* row = nullptr;
        for (auto& tr : a.sftp.transfers)
            if (tr.id == res.transferId) {
                row = &tr;
                break;
            }
        if (!row)
            continue;
        if (res.cancelled || row->status == TransferStatus::Cancelled) {
            if (row->status == TransferStatus::Active)
                row->status = TransferStatus::Cancelled;
            continue;
        }
        if (row->status != TransferStatus::Active)
            continue;
        row->total = res.total > 0 ? res.total : row->total;
        row->done = res.ok ? (double)row->total : 0.0;
        row->speed = res.speed;
        row->status = res.ok ? TransferStatus::Done : TransferStatus::Failed;
        row->error = res.ok ? "" : res.error;
        if (res.ok) {
            ++okCount;
            singleName = res.name.empty() ? row->name : res.name;
        } else {
            ++failCount;
            if (firstError.empty())
                firstError = res.error.empty() ? "Transfer failed" : res.error;
        }
    }
    for (const auto& res : results)
        b.sftpTransferCancels.erase(res.transferId);
    if (b.sftpHostId == hostId) {
        if (dir == TransferDir::Upload && listing.attempted) {
            if ("/" + key(a.sftp.remotePath, "/") == capturedRemoteKey) {
                if (listing.ok) {
                    a.sftp.remoteDirs[capturedRemoteKey] = listing.entries;
                    a.sftp.error.clear();
                } else {
                    a.sftp.error = listing.err;
                    a.sftp.remoteDirs[capturedRemoteKey] = {};
                }
            }
        } else if (dir == TransferDir::Download) {
            const std::string lk = "/" + key(a.sftp.localPath, "/");
            a.sftp.localDirs[lk] = enumerateLocal(a.sftp.localPath);
        }
    }
    const bool upload = dir == TransferDir::Upload;
    const int considered = okCount + failCount;
    if (considered == 1) {
        if (okCount == 1)
            a.addToast(ToastKind::Success, std::string(upload ? "Uploaded “" : "Downloaded “") + singleName + "”");
        else
            a.addToast(ToastKind::Danger, std::string(upload ? "Upload failed: " : "Download failed: ") + firstError);
    } else if (considered > 1) {
        if (failCount == 0)
            a.addToast(ToastKind::Success,
                       std::string(upload ? "Uploaded " : "Downloaded ") + std::to_string(okCount) + " files");
        else
            a.addToast(ToastKind::Danger, std::to_string(failCount) + " of " + std::to_string(considered) +
                                              (upload ? " uploads failed: " : " downloads failed: ") + firstError);
    }
}

void queueLiveSftpBatch(App& app, LiveBackend& b, TransferDir dir, std::vector<SftpTransferItem> items) {
    if (items.empty())
        return;
    auto& s = app.sftp;
    const bool upload = dir == TransferDir::Upload;
    for (auto& item : items) {
        item.transferId = s.takeId();
        item.cancel = std::make_shared<std::atomic<bool>>(false);
        b.sftpTransferCancels[item.transferId] = item.cancel;
        Transfer tr;
        tr.id = item.transferId;
        tr.name = item.name;
        tr.dir = dir;
        tr.destSide = upload ? Side::Remote : Side::Local;
        tr.destPath = item.destPath;
        tr.destLabel = item.destLabel;
        tr.entry = item.entry;
        tr.total = item.totalSize;
        tr.done = 0.0;
        tr.speed = 0.0;
        tr.status = TransferStatus::Active;
        s.transfers.push_back(std::move(tr));
    }
    if (items.size() == 1)
        app.addToast(ToastKind::Info, std::string(upload ? "Uploading “" : "Downloading “") + items[0].name + "” → " +
                                          (upload ? items[0].remoteDir : items[0].destLabel));
    else
        app.addToast(ToastKind::Info, std::string(upload ? "Uploading " : "Downloading ") +
                                          std::to_string(items.size()) + " files → " +
                                          (upload ? items[0].remoteDir : items[0].destLabel));
    auto failAll = [&](const std::string& error) {
        std::vector<SftpTransferResult> results;
        results.reserve(items.size());
        for (const auto& item : items) {
            SftpTransferResult res;
            res.transferId = item.transferId;
            res.name = item.name;
            res.total = item.totalSize;
            res.error = error;
            results.push_back(std::move(res));
        }
        SftpRemoteListing listing;
        finishLiveSftpJob(app, b, dir, b.sftpHostId, "/" + key(s.remotePath, "/"), listing, results);
    };
    Host* hostPtr = app.hostById(b.sftpHostId);
    if (!hostPtr) {
        failAll("Host is no longer available.");
        return;
    }
    const HostIdentity* identPtr = nullptr;
    if (!b.sftpIdentityId.empty())
        identPtr = hostPtr->identityById(b.sftpIdentityId);
    if (!identPtr)
        identPtr = hostPtr->defaultIdentity();
    if (!identPtr) {
        failAll("This host has no saved user.");
        return;
    }
    Host host = *hostPtr;
    HostIdentity identity = *identPtr;
    cppterm::SshAuth auth;
    std::string err;
    if (!b.buildAuth(host, identity, auth, err)) {
        wipeSshAuth(auth);
        failAll(err.empty() ? "Could not build SSH credentials." : err);
        return;
    }
    std::vector<KnownHost> known = app.data.known_hosts;
    const std::string hostId = host.id;
    const std::string remoteKey = "/" + key(s.remotePath, "/");
    const std::string remoteAbsPath = remoteAbs(s.remotePath);
    auto ssh = std::make_shared<cppterm::SshSession>();
    LiveBackend* self = &b;
    std::thread([self, ssh, host, hostId, known, auth = std::move(auth), items = std::move(items), dir, upload,
                 remoteKey, remoteAbsPath]() mutable {
        SftpRemoteListing listing;
        std::vector<SftpTransferResult> results;
        results.reserve(items.size());
        auto finish = [&](std::vector<SftpTransferResult> out) {
            ssh->close();
            self->postUI([self, dir, hostId, remoteKey, listing, out = std::move(out)](App& a) {
                finishLiveSftpJob(a, *self, dir, hostId, remoteKey, listing, out);
            });
        };
        auto failAll = [&](const std::string& error) {
            results.clear();
            results.reserve(items.size());
            for (const auto& item : items) {
                SftpTransferResult res;
                res.transferId = item.transferId;
                res.name = item.name;
                res.total = item.totalSize;
                res.error = error;
                results.push_back(std::move(res));
            }
            finish(std::move(results));
        };
        std::string err;
        auto conn = ssh->connect(host.hostname, host.port, known, 12000, err);
        if (conn != cppterm::SshSession::ConnectResult::Ok) {
            wipeSshAuth(auth);
            std::string failErr = err;
            if (failErr.empty()) {
                if (conn == cppterm::SshSession::ConnectResult::Mismatch)
                    failErr = "Host key mismatch";
                else if (conn == cppterm::SshSession::ConnectResult::UnknownHostKey)
                    failErr = "Unknown host key";
                else
                    failErr = "Connection failed";
            }
            failAll(failErr);
            return;
        }
        bool authOk = ssh->authenticate(auth, err);
        wipeSshAuth(auth);
        if (!authOk) {
            failAll(err.empty() ? "Authentication failed" : err);
            return;
        }
        if (!ssh->sftpInit(err)) {
            failAll(err.empty() ? "Could not start the SFTP subsystem" : err);
            return;
        }
        for (const auto& item : items) {
            SftpTransferResult res;
            res.transferId = item.transferId;
            res.name = item.name;
            res.total = item.totalSize;
            const std::atomic<bool>* cancel = item.cancel ? item.cancel.get() : nullptr;
            auto started = std::chrono::steady_clock::now();
            auto lastPost = started;
            uint64_t observedTotal = item.totalSize;
            auto progress = [&](uint64_t done, uint64_t total) {
                if (total > 0)
                    observedTotal = total;
                auto now = std::chrono::steady_clock::now();
                if (now - lastPost < std::chrono::milliseconds(50))
                    return;
                lastPost = now;
                double secs = std::chrono::duration<double>(now - started).count();
                double speed = secs > 1e-4 ? (double)done / secs : 0.0;
                self->postUI([id = item.transferId, done, total, speed](App& a) {
                    for (auto& tr : a.sftp.transfers) {
                        if (tr.id != id)
                            continue;
                        if (tr.status == TransferStatus::Active) {
                            tr.done = (double)done;
                            tr.total = total;
                            tr.speed = speed;
                        }
                        break;
                    }
                });
            };
            bool ok = false;
            bool cancelled = cancel && cancel->load();
            std::string transferErr;
            if (cancelled) {
                transferErr = "Cancelled";
            } else if (upload) {
                const std::string finalPath = item.remoteDir + item.name;
                const std::string partPath = finalPath + ".part";
                ok = ssh->sftpUpload(item.localPath, partPath, progress, transferErr, cancel);
                if (ok && cancel && cancel->load()) {
                    std::string cleanupErr;
                    ssh->sftpUnlink(partPath, cleanupErr);
                    ok = false;
                    cancelled = true;
                    transferErr = "Cancelled";
                }
                if (ok) {
                    if (!ssh->sftpRename(partPath, finalPath, transferErr)) {
                        ok = false;
                        std::string cleanupErr;
                        ssh->sftpUnlink(partPath, cleanupErr);
                    }
                } else {
                    std::string cleanupErr;
                    ssh->sftpUnlink(partPath, cleanupErr);
                    if (cancel && cancel->load())
                        cancelled = true;
                    if (cancelled && transferErr.empty())
                        transferErr = "Cancelled";
                }
            } else {
                const std::string partPath = localJoin(item.localDir, item.name + ".part");
                const std::string finalPath = localJoin(item.localDir, item.name);
                ok = ssh->sftpDownload(item.remotePath, partPath, progress, transferErr, cancel);
                if (ok && cancel && cancel->load()) {
                    std::error_code ec;
                    fs::remove(fs::u8path(partPath), ec);
                    ok = false;
                    cancelled = true;
                    transferErr = "Cancelled";
                }
                if (ok) {
                    std::error_code ec;
                    fs::remove(fs::u8path(finalPath), ec);
                    fs::rename(fs::u8path(partPath), fs::u8path(finalPath), ec);
                    if (ec) {
                        ok = false;
                        transferErr = "Couldn't finalize downloaded file: " + ec.message();
                        fs::remove(fs::u8path(partPath), ec);
                    }
                } else {
                    std::error_code ec;
                    fs::remove(fs::u8path(partPath), ec);
                    if (cancel && cancel->load())
                        cancelled = true;
                    if (cancelled && transferErr.empty())
                        transferErr = "Cancelled";
                }
            }
            double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
            res.ok = ok;
            res.cancelled = cancelled && !ok;
            res.error =
                ok ? "" : (transferErr.empty() ? (res.cancelled ? "Cancelled" : "Transfer failed") : transferErr);
            res.total = observedTotal;
            res.speed = ok && secs > 1e-4 ? (double)observedTotal / secs : 0.0;
            results.push_back(std::move(res));
        }
        if (upload && !items.empty()) {
            listing.attempted = true;
            listing.err.clear();
            listing.ok = ssh->sftpList(remoteAbsPath, listing.entries, listing.err);
            if (!listing.ok && listing.err.empty())
                listing.err = "Couldn't list remote folder";
        }
        finish(std::move(results));
    }).detach();
}

void refreshLiveSftpViews(App& app, LiveBackend& b) {
    if (!b.sftpSsh)
        return;
    auto& s = app.sftp;
    std::string lk = "/" + key(s.localPath, "/");
    s.localDirs[lk] = enumerateLocal(s.localPath);
    std::string rk = "/" + key(s.remotePath, "/");
    std::vector<FileEntry> rem;
    std::string err;
    if (b.sftpSsh->sftpList(remoteAbs(s.remotePath), rem, err)) {
        s.remoteDirs[rk] = rem;
        s.error.clear();
    } else {
        s.error = err;
        s.remoteDirs[rk] = {};
    }
}

void syncForwards(App& app, LiveBackend& b) {
    for (auto it = b.forwarders.begin(); it != b.forwarders.end();) {
        if (!app.fwdRunning.count(it->first)) {
            it->second->stop();
            it = b.forwarders.erase(it);
        } else
            ++it;
    }
    std::vector<std::string> wanted(app.fwdRunning.begin(), app.fwdRunning.end());
    for (auto& id : wanted) {
        if (b.forwarders.count(id))
            continue;
        int idx = app.fwdIndex(id);
        if (idx < 0) {
            app.fwdRunning.erase(id);
            continue;
        }
        PortForward& f = app.data.forwards[idx];
        if (f.kind != "local") {
            app.fwdRunning.erase(id);
            app.addToast(ToastKind::Info, "Only local (-L) forwarding is available in this build.");
            continue;
        }
        Host* host = app.hostById(f.host_id);
        if (!host) {
            app.fwdRunning.erase(id);
            continue;
        }
        const HostIdentity* ident = host->defaultIdentity();
        if (!ident) {
            app.fwdRunning.erase(id);
            app.addToast(ToastKind::Info, "Add an SSH user to " + host->label + " first to start this forward.");
            continue;
        }
        Tab* tab = app.terminalTabForIdentity(host->id, ident->username);
        if (!tab || tab->status != ConnStatus::Connected) {
            app.fwdRunning.erase(id);
            app.addToast(ToastKind::Info, "Connect to " + host->label + " first to start this forward.");
            continue;
        }
        cppterm::SshAuth auth;
        std::string err;
        if (!b.buildAuth(*host, *ident, auth, err)) {
            app.fwdRunning.erase(id);
            app.addToast(ToastKind::Danger, "Couldn't start " + f.name + ": " + err);
            continue;
        }
        auto fw = std::make_unique<cppterm::LocalForwarder>();
        if (!fw->start(f.bind_host, f.bind_port, host->hostname, host->port, app.data.known_hosts, auth,
                       f.target_host.value_or("localhost"), f.target_port.value_or(0), err)) {
            app.fwdRunning.erase(id);
            app.addToast(ToastKind::Danger, "Couldn't start " + f.name + ": " + err);
            continue;
        }
        if (!auth.password.empty())
            sodium_memzero(auth.password.data(), auth.password.size());
        if (!auth.privateKeyOpenSsh.empty())
            sodium_memzero(auth.privateKeyOpenSsh.data(), auth.privateKeyOpenSsh.size());
        b.forwarders[id] = std::move(fw);
    }
}

void startPendingShell(LiveBackend& b, App& app, std::shared_ptr<cppterm::SshSession> ssh, cppterm::SshAuth auth,
                       int tabId, const Host& host) {
    LiveBackend* self = &b;
    std::thread([self, ssh, auth, tabId, host]() mutable {
        std::string e;
        if (!ssh->authenticate(auth, e)) {
            if (!auth.password.empty())
                sodium_memzero(auth.password.data(), auth.password.size());
            if (!auth.privateKeyOpenSsh.empty())
                sodium_memzero(auth.privateKeyOpenSsh.data(), auth.privateKeyOpenSsh.size());
            self->postUI([tabId, e, label = host.label](App& a) {
                if (auto* tb = a.tabById(tabId)) {
                    tb->status = ConnStatus::Failed;
                    tb->error = e;
                }
                a.addToast(ToastKind::Danger, "Couldn't connect to " + label + ": " + e);
            });
            return;
        }
        if (!auth.password.empty())
            sodium_memzero(auth.password.data(), auth.password.size());
        if (!auth.privateKeyOpenSsh.empty())
            sodium_memzero(auth.privateKeyOpenSsh.data(), auth.privateKeyOpenSsh.size());
        if (!ssh->startShell(120, 34, e)) {
            self->postUI([tabId, e, label = host.label](App& a) {
                if (auto* tb = a.tabById(tabId)) {
                    tb->status = ConnStatus::Failed;
                    tb->error = e;
                }
                a.addToast(ToastKind::Danger, "Couldn't start a shell on " + label + ": " + e);
            });
            return;
        }
        self->postUI([self, tabId, ssh](App& a) { self->attachPane(a, tabId, ssh, 120, 34); });
    }).detach();
    (void)app;
}

QJsonObject buildExportData(App& app, LiveBackend& b, bool& ok, std::string& err) {
    ok = false;
    QJsonObject data;
    const QJsonValue null = QJsonValue::Null;
    // groups sorted by sort_order, name_key
    std::vector<const Group*> groups;
    for (auto& g : app.data.groups)
        groups.push_back(&g);
    std::sort(groups.begin(), groups.end(), [](const Group* a, const Group* b) {
        return a->sort_order != b->sort_order ? a->sort_order < b->sort_order
                                              : lowerAscii(a->name) < lowerAscii(b->name);
    });
    QJsonArray jg;
    for (auto* g : groups) {
        QJsonObject o;
        o.insert("name", json::str(g->name));
        o.insert("sort_order", json::integer(g->sort_order));
        jg.append(o);
    }
    data.insert("groups", jg);
    // hosts by natural key
    std::vector<const Host*> hosts;
    for (auto& h : app.data.hosts)
        hosts.push_back(&h);
    std::sort(hosts.begin(), hosts.end(), [](const Host* a, const Host* b) {
        return hostNaturalKey(a->hostname, a->port) < hostNaturalKey(b->hostname, b->port);
    });
    auto keyFingerprintFor = [&](const HostIdentity& ident) -> QJsonValue {
        if (ident.auth_method == "key" && ident.key_id) {
            const SshKey* k = nullptr;
            for (auto& kk : app.data.keys)
                if (kk.id == *ident.key_id)
                    k = &kk;
            return k ? json::str(k->fingerprint_sha256) : null;
        }
        return null;
    };
    QJsonArray jh;
    for (auto* h : hosts) {
        // Ensure there is at least a default identity to describe (defensive for legacy/empty hosts).
        std::vector<HostIdentity> fallbackIdentities;
        const std::vector<HostIdentity>* idents = &h->identities;
        if (h->identities.empty()) {
            HostIdentity synth;
            synth.host_id = h->id;
            synth.auth_method = "password";
            synth.is_default = true;
            fallbackIdentities.push_back(std::move(synth));
            idents = &fallbackIdentities;
        }
        const HostIdentity* def = h->defaultIdentity();
        if (!def && !idents->empty())
            def = &idents->front();
        if (!def)
            continue;
        QJsonObject o;
        o.insert("label", json::str(h->label));
        o.insert("hostname", json::str(h->hostname));
        o.insert("port", json::integer(h->port));
        o.insert("username", json::str(def->username));
        o.insert("auth_method", json::str(def->auth_method));
        o.insert("key_fingerprint", keyFingerprintFor(*def));
        std::string gname = app.data.groupName(h->group_id);
        o.insert("group", gname.empty() ? null : json::str(gname));
        QJsonArray tags;
        for (auto& t : h->tags)
            tags.append(json::qs(t));
        o.insert("tags", tags);
        o.insert("favorite", h->favorite);
        o.insert("notes", json::str(h->notes));
        auto insertPassword = [&](QJsonObject& target, const HostIdentity& ident) -> bool {
            if (ident.auth_method != "password" || ident.password_sealed.empty())
                return true;
            std::string pw;
            if (!b.vault.openSecretString("hosts", ident.id, "password", ident.password_sealed, pw)) {
                err = "Couldn't decrypt a host password for export.";
                return false;
            }
            target.insert("password", json::str(pw));
            if (!pw.empty())
                sodium_memzero(pw.data(), pw.size());
            return true;
        };
        if (!insertPassword(o, *def))
            return data;
        QJsonArray jidents;
        for (const auto& ident : *idents) {
            QJsonObject io;
            io.insert("username", json::str(ident.username));
            io.insert("auth_method", json::str(ident.auth_method));
            io.insert("key_fingerprint", keyFingerprintFor(ident));
            if (!insertPassword(io, ident))
                return data;
            io.insert("is_default", &ident == def);
            jidents.append(io);
        }
        o.insert("identities", jidents);
        jh.append(o);
    }
    data.insert("hosts", jh);
    // keys by fingerprint
    std::vector<const SshKey*> keys;
    for (auto& k : app.data.keys)
        keys.push_back(&k);
    std::sort(keys.begin(), keys.end(),
              [](const SshKey* a, const SshKey* b) { return a->fingerprint_sha256 < b->fingerprint_sha256; });
    QJsonArray jk;
    for (auto* k : keys) {
        std::string priv;
        if (!b.vault.openSecretString("ssh_keys", k->id, "private_key", k->private_key_sealed, priv)) {
            err = "Couldn't decrypt an SSH key for export.";
            return data;
        }
        QJsonObject o;
        o.insert("name", json::str(k->name));
        o.insert("key_type", json::str(k->key_type));
        o.insert("fingerprint_sha256", json::str(k->fingerprint_sha256));
        o.insert("public_key", json::str(k->public_key));
        o.insert("private_key_openssh", json::str(priv));
        if (!priv.empty())
            sodium_memzero(priv.data(), priv.size());
        if (k->has_passphrase) {
            std::string pp;
            if (b.vault.openSecretString("ssh_keys", k->id, "passphrase", k->passphrase_sealed, pp)) {
                o.insert("passphrase", json::str(pp));
                if (!pp.empty())
                    sodium_memzero(pp.data(), pp.size());
            }
        }
        jk.append(o);
    }
    data.insert("ssh_keys", jk);
    // known hosts natural key
    std::vector<const KnownHost*> khs;
    for (auto& k : app.data.known_hosts)
        khs.push_back(&k);
    std::sort(khs.begin(), khs.end(), [](const KnownHost* a, const KnownHost* b) {
        return normalizeHostname(a->hostname) + "|" + std::to_string(a->port) + "|" + a->key_type <
               normalizeHostname(b->hostname) + "|" + std::to_string(b->port) + "|" + b->key_type;
    });
    QJsonArray jkh;
    for (auto* k : khs) {
        QJsonObject o;
        o.insert("hostname", json::str(k->hostname));
        o.insert("port", json::integer(k->port));
        o.insert("key_type", json::str(k->key_type));
        o.insert("public_key", json::str(k->public_key));
        o.insert("fingerprint_sha256", json::str(k->fingerprint_sha256));
        jkh.append(o);
    }
    data.insert("known_hosts", jkh);
    // snippets
    std::vector<const Snippet*> sns;
    for (auto& s : app.data.snippets)
        sns.push_back(&s);
    std::sort(sns.begin(), sns.end(),
              [](const Snippet* a, const Snippet* b) { return lowerAscii(a->name) < lowerAscii(b->name); });
    QJsonArray jsn;
    for (auto* s : sns) {
        QJsonObject o;
        o.insert("name", json::str(s->name));
        o.insert("command", json::str(s->command));
        o.insert("description", json::str(s->description));
        jsn.append(o);
    }
    data.insert("snippets", jsn);
    // forwards
    std::vector<const PortForward*> fwds;
    for (auto& f : app.data.forwards)
        fwds.push_back(&f);
    std::sort(fwds.begin(), fwds.end(), [&](const PortForward* a, const PortForward* b) {
        auto ha = app.hostById(a->host_id);
        auto hb = app.hostById(b->host_id);
        std::string ka = ha ? hostNaturalKey(ha->hostname, ha->port) : "";
        std::string kb = hb ? hostNaturalKey(hb->hostname, hb->port) : "";
        std::string sa = ka + "|" + a->kind + "|" + lowerAscii(a->bind_host) + "|" + std::to_string(a->bind_port);
        std::string sb = kb + "|" + b->kind + "|" + lowerAscii(b->bind_host) + "|" + std::to_string(b->bind_port);
        return sa < sb;
    });
    QJsonArray jf;
    for (auto* f : fwds) {
        auto* h = app.hostById(f->host_id);
        if (!h)
            continue;
        QJsonObject host;
        host.insert("hostname", json::str(h->hostname));
        host.insert("port", json::integer(h->port));
        const HostIdentity* hdef = h->defaultIdentity();
        host.insert("username", json::str(hdef ? hdef->username : ""));
        QJsonObject o;
        o.insert("host", host);
        o.insert("name", json::str(f->name));
        o.insert("kind", json::str(f->kind));
        o.insert("bind_host", json::str(f->bind_host));
        o.insert("bind_port", json::integer(f->bind_port));
        o.insert("target_host", f->target_host ? json::str(*f->target_host) : null);
        o.insert("target_port", f->target_port ? json::integer(*f->target_port) : null);
        o.insert("auto_start", f->auto_start);
        jf.append(o);
    }
    data.insert("port_forwards", jf);
    ok = true;
    return data;
}

void liveDoExport(App& app, LiveBackend& b) {
    auto& ie = app.ie;
    ie.exportErrors = IeErrors{};
    bool bad = false;
    std::string name = trim(ie.exportName);
    if (name.empty()) {
        ie.exportErrors.name = "Name the export file.";
        bad = true;
    } else if (name.size() < 9 || name.compare(name.size() - 8, 8, ".cppterm") != 0) {
        ie.exportErrors.name = "Export files end in .cppterm.";
        bad = true;
    }
    if (ie.exportPlain) {
        if (!ie.exportAck) {
            ie.exportErrors.ack = "Confirm that you understand the file will be readable.";
            bad = true;
        }
    } else {
        size_t chars = 0;
        for (unsigned char c : ie.exportPw)
            if ((c & 0xC0) != 0x80)
                ++chars;
        if (chars < 10) {
            ie.exportErrors.pw = "Use at least 10 characters for the export password.";
            bad = true;
        }
        if (ie.exportPw != ie.exportPw2) {
            ie.exportErrors.confirm = "Passwords don't match.";
            bad = true;
        }
    }
    if (bad) {
        app.addToast(ToastKind::Info, "Check the highlighted export fields");
        return;
    }
    bool ok = false;
    std::string err;
    QJsonObject data = buildExportData(app, b, ok, err);
    if (!ok) {
        app.addToast(ToastKind::Danger, "Export failed: " + err);
        return;
    }
    QJsonObject env;
    env.insert("format", json::str("rustyterm-export"));
    env.insert("version", 1);
    if (ie.exportPlain) {
        env.insert("encrypted", false);
        env.insert("data", data);
    } else {
        uint8_t salt[16], nonce[24], key[32];
        cppterm::randomBytes(salt, 16);
        cppterm::randomBytes(nonce, 24);
        if (!cppterm::deriveKeyArgon2id(ie.exportPw, salt, 16, 65536, 3, 1, key)) {
            app.addToast(ToastKind::Danger, "Export failed: key derivation failed.");
            return;
        }
        const std::string saltB64 = QByteArray(reinterpret_cast<const char*>(salt), 16).toBase64().toStdString();
        const std::string nonceB64 = QByteArray(reinterpret_cast<const char*>(nonce), 24).toBase64().toStdString();
        std::string aad = "rustyterm-export|1|argon2id|65536|3|1|" + saltB64 + "|xchacha20poly1305|" + nonceB64;
        std::string dataJson = json::dumpString(data);
        std::vector<uint8_t> ct =
            cppterm::aeadEncrypt(key, nonce, aad, (const uint8_t*)dataJson.data(), dataJson.size());
        sodium_memzero(key, 32);
        env.insert("encrypted", true);
        QJsonObject kdf;
        kdf.insert("algorithm", json::str("argon2id"));
        kdf.insert("memory_kib", 65536);
        kdf.insert("iterations", 3);
        kdf.insert("parallelism", 1);
        kdf.insert("salt", json::str(saltB64));
        env.insert("kdf", kdf);
        QJsonObject cipher;
        cipher.insert("algorithm", json::str("xchacha20poly1305"));
        env.insert("cipher", cipher);
        env.insert("nonce", json::str(nonceB64));
        const std::string ctB64 =
            QByteArray(reinterpret_cast<const char*>(ct.data()), static_cast<qsizetype>(ct.size()))
                .toBase64()
                .toStdString();
        env.insert("ciphertext", json::str(ctB64));
    }
    // Destination: native save dialog in GUI builds, deterministic Documents/CppTerm in headless tests.
    std::string outPath;
    if (app.nativeDialogs) {
        outPath = platform::chooseSaveFile("Save CppTerm export", name,
                                           {{"CppTerm export", "*.cppterm"}, {"All files", "*.*"}});
        if (outPath.empty()) {
            app.addToast(ToastKind::Info, "Export cancelled");
            return;
        }
        if (outPath.size() < 8 || outPath.compare(outPath.size() - 8, 8, ".cppterm") != 0)
            outPath += ".cppterm";
    } else {
        std::string dir = platform::documentsDir() + platform::pathSeparator() + "CppTerm";
        std::error_code ec;
        fs::create_directories(fs::u8path(dir), ec);
        outPath = dir + platform::pathSeparator() + name;
    }
    std::string text = json::dumpString(env);
    std::ofstream f(outPath, std::ios::binary | std::ios::trunc);
    if (!f) {
        app.addToast(ToastKind::Danger, "Export failed: couldn't write " + outPath);
        return;
    }
    f.write(text.data(), (std::streamsize)text.size());
    f.close();
    if (!f) {
        app.addToast(ToastKind::Danger, "Export failed: couldn't write " + outPath);
        return;
    }
    ie.exportPath = outPath;
    ie.exportDone = true;
    app.addToast(ToastKind::Success, ie.exportPlain ? "Plain-text export ready" : "Encrypted export ready");
    if (!ie.exportPw.empty())
        sodium_memzero(ie.exportPw.data(), ie.exportPw.size());
    if (!ie.exportPw2.empty())
        sodium_memzero(ie.exportPw2.data(), ie.exportPw2.size());
    ie.exportPw.clear();
    ie.exportPw2.clear();
}

void liveSaveHost(App& app, LiveBackend& b, bool saveAndConnect) {
    auto& f = app.hostForm;
    f.errors = HostErrors{};
    f.actionError.clear();
    for (auto& d : f.identities) {
        d.usernameError.clear();
        d.keyError.clear();
    }
    if (trim(f.label).empty())
        f.errors.label = "Give this host a label.";
    else if (f.label.size() > 200)
        f.errors.label = "Keep the label under 200 characters.";
    std::string hostname = trim(f.hostname);
    if (hostname.empty())
        f.errors.hostname = "Enter a hostname or IP address.";
    else {
        bool badc = false;
        for (unsigned char c : hostname)
            if (std::isspace(c) || std::strchr("/\\@?#", (char)c))
                badc = true;
        if (badc)
            f.errors.hostname = "Hostnames can't contain spaces or / \\ @ ? #.";
    }
    int port = 0;
    bool portOk = true;
    try {
        port = std::stoi(trim(f.port));
    } catch (...) {
        portOk = false;
    }
    if (!portOk || port < 1 || port > 65535)
        f.errors.port = "Use a port between 1 and 65535.";

    if (f.identities.empty()) {
        f.actionError = "Add at least one SSH user for this host.";
        return;
    }

    bool identBad = false;
    int firstBad = -1;
    std::vector<std::string> seenUsers;
    for (size_t i = 0; i < f.identities.size(); ++i) {
        HostIdentityDraft& d = f.identities[i];
        std::string uname = trim(d.username);
        if (uname.empty()) {
            d.usernameError = "Enter the SSH username.";
        } else {
            std::string key = lowerAscii(uname);
            if (std::find(seenUsers.begin(), seenUsers.end(), key) != seenUsers.end())
                d.usernameError = "Each user can appear only once on this host.";
            else
                seenUsers.push_back(key);
        }
        if (d.auth != "password" && d.auth != "key" && d.auth != "agent") {
            if (d.keyError.empty())
                d.keyError = "Choose how to sign in with this user.";
        } else if (d.auth == "key") {
            if (!d.keyId || app.keyIndex(*d.keyId) < 0)
                d.keyError = "Choose a key, or generate one in the keychain.";
        }
        if (!d.usernameError.empty() || !d.keyError.empty()) {
            identBad = true;
            if (firstBad < 0)
                firstBad = (int)i;
        }
    }
    if (f.errors.any() || identBad) {
        if (firstBad >= 0)
            f.selectedIdentity = firstBad;
        return;
    }

    std::string label = trim(f.label);
    std::string nat = hostNaturalKey(hostname, port);
    for (auto& h : app.data.hosts) {
        if (f.editing && h.id == *f.editing)
            continue;
        if (hostNaturalKey(h.hostname, h.port) == nat) {
            f.actionError = "A host with " + hostname + ":" + std::to_string(port) + " already exists (" + h.label +
                            "). Edit that host to add another user.";
            return;
        }
    }

    Host h;
    const Host* old = nullptr;
    int64_t nowMs = nowMillis();
    if (f.editing) {
        Host* oldPtr = app.hostById(*f.editing);
        if (!oldPtr) {
            f.actionError = "That host no longer exists.";
            return;
        }
        old = oldPtr;
        h = *oldPtr;
        h.updated_at = nowMs;
    } else {
        h.id = newUuid();
        h.created_at = h.updated_at = nowMs;
    }
    h.label = label;
    h.hostname = hostname;
    h.port = port;
    if (f.groupId && app.data.groupById(*f.groupId))
        h.group_id = *f.groupId;
    else
        h.group_id.reset();
    h.tags = parseTagList(f.tags);
    h.favorite = f.favorite;
    h.notes = f.notes;

    std::vector<HostIdentity> newIdents;
    newIdents.reserve(f.identities.size());
    std::map<std::string, std::string> newPws;
    for (auto& d : f.identities) {
        HostIdentity ident;
        ident.id = d.id.empty() ? newUuid() : d.id;
        const HostIdentity* prev = old ? old->identityById(ident.id) : nullptr;
        ident.host_id = h.id;
        ident.username = trim(d.username);
        ident.auth_method = d.auth;
        ident.key_id = d.auth == "key" ? d.keyId : std::nullopt;
        ident.created_at = prev ? prev->created_at : nowMs;
        ident.updated_at = nowMs;
        ident.is_default = d.isDefault;
        if (d.auth == "password") {
            if (!d.password.empty())
                newPws[ident.id] = d.password;
            else if (prev)
                ident.password_sealed = prev->password_sealed;
        }
        newIdents.push_back(std::move(ident));
    }
    // Normalize exactly one default identity.
    int defaultCount = 0;
    int defaultIdx = -1;
    for (size_t i = 0; i < newIdents.size(); ++i) {
        if (newIdents[i].is_default) {
            ++defaultCount;
            if (defaultIdx < 0)
                defaultIdx = (int)i;
        }
    }
    if (defaultCount == 0) {
        int pick = 0;
        if (old) {
            if (const HostIdentity* oldDef = old->defaultIdentity()) {
                for (size_t i = 0; i < newIdents.size(); ++i)
                    if (newIdents[i].id == oldDef->id) {
                        pick = (int)i;
                        break;
                    }
            }
        }
        newIdents[(size_t)pick].is_default = true;
    } else if (defaultCount > 1) {
        for (size_t i = 0; i < newIdents.size(); ++i)
            if ((int)i != defaultIdx)
                newIdents[i].is_default = false;
    }
    h.identities = std::move(newIdents);

    int selIdx = f.selectedIdentity;
    if (selIdx < 0 || selIdx >= (int)h.identities.size())
        selIdx = 0;
    std::string connectIdentityId = h.identities[(size_t)selIdx].id;
    std::string hostId = h.id;

    std::string err;
    bool saved = b.vault.saveHost(h, newPws, &err);
    for (auto& kv : newPws)
        if (!kv.second.empty())
            sodium_memzero(kv.second.data(), kv.second.size());
    newPws.clear();
    if (!saved) {
        f.actionError = "Couldn't save the host: " + (err.empty() ? std::string("unknown error") : err);
        return;
    }
    // Drop plaintext identity passwords from UI state after a successful save.
    for (auto& d : f.identities)
        if (!d.password.empty()) {
            sodium_memzero(d.password.data(), d.password.size());
            d.password.clear();
        }
    reloadData(app, b);
    app.closeOverlay();
    app.addToast(ToastKind::Success, "Host saved");

    // Update tabs already bound to this host; close tabs whose identity was removed.
    if (const Host* savedHost = app.hostById(hostId)) {
        std::vector<int> toClose;
        for (auto& t : app.tabs) {
            if (!t.profile.host_id || *t.profile.host_id != hostId)
                continue;
            const HostIdentity* ident = nullptr;
            if (t.profile.identity_id)
                ident = savedHost->identityById(*t.profile.identity_id);
            if (!ident)
                ident = savedHost->identityByUsername(t.profile.username);
            if (!ident) {
                toClose.push_back(t.id);
                continue;
            }
            t.profile.label = savedHost->label;
            t.profile.hostname = savedHost->hostname;
            t.profile.port = savedHost->port;
            t.profile.username = ident->username;
            t.profile.identity_id = ident->id;
            t.profile.home = ident->username == "root" ? "/root" : "/home/" + ident->username;
        }
        for (int tid : toClose)
            app.closeTab(tid, true);
    }

    if (saveAndConnect) {
        if (const Host* saved = app.hostById(hostId)) {
            std::string identId = connectIdentityId;
            if (identId.empty() || !saved->identityById(identId)) {
                const HostIdentity* def = saved->defaultIdentity();
                identId = def ? def->id : "";
            }
            if (!identId.empty())
                liveConnectHost(app, b, hostId, identId, false);
        }
    }
}

void liveDeleteHost(App& app, LiveBackend& b) {
    if (!app.hostForm.editing)
        return;
    std::string id = *app.hostForm.editing;
    // Close any tabs bound to this host.
    std::vector<int> bound;
    for (auto& t : app.tabs)
        if (t.profile.host_id && *t.profile.host_id == id)
            bound.push_back(t.id);
    for (int tid : bound)
        app.closeTab(tid, true);
    std::string err;
    if (!b.vault.deleteHost(id, &err)) {
        app.hostForm.actionError = "Couldn't delete the host: " + err;
        return;
    }
    reloadData(app, b);
    app.closeOverlay();
    app.addToast(ToastKind::Success, "Host deleted");
}

void liveKeychainSubmit(App& app, LiveBackend& b) {
    auto& kc = app.keychain;
    kc.nameError.clear();
    kc.actionError.clear();

    if (kc.form == KeyForm::Import) {
        std::string path = trim(kc.importPath);
        if (path.empty()) {
            kc.actionError = "Choose a private key file, or scan your .ssh folder.";
            return;
        }
        cppterm::ImportedKeyInfo info;
        std::string err;
        if (!cppterm::readOpenSshPrivateKey(path, info, err)) {
            kc.actionError = err.empty() ? "Couldn't read that key file." : err;
            return;
        }
        auto wipeArmor = [&]() {
            if (!info.private_key_openssh.empty()) {
                sodium_memzero(info.private_key_openssh.data(), info.private_key_openssh.size());
                info.private_key_openssh.clear();
            }
        };
        if (info.encrypted && kc.passphrase.empty()) {
            kc.actionError = "Enter the passphrase for this encrypted key.";
            wipeArmor();
            return;
        }
        std::string name = trim(kc.name);
        if (name.empty()) {
            size_t slash = path.find_last_of("/\\");
            std::string file = slash == std::string::npos ? path : path.substr(slash + 1);
            size_t dot = file.rfind('.');
            name = trim((dot != std::string::npos && dot > 0) ? file.substr(0, dot) : file);
            if (name.empty())
                name = "imported-key";
            kc.name = name;
        }
        for (auto& k : app.data.keys)
            if (lowerAscii(k.name) == lowerAscii(name)) {
                kc.nameError = "A key with this name already exists.";
                wipeArmor();
                return;
            }
        for (auto& k : app.data.keys)
            if (k.fingerprint_sha256 == info.fingerprint_sha256) {
                kc.actionError = "This key is already in your keychain.";
                wipeArmor();
                return;
            }
        SshKey newKey;
        newKey.name = name;
        newKey.key_type = info.key_type;
        newKey.fingerprint_sha256 = info.fingerprint_sha256;
        newKey.public_key = info.public_key;
        newKey.has_passphrase = info.encrypted;
        std::optional<std::string> pass;
        if (info.encrypted)
            pass = kc.passphrase;
        bool saved = b.vault.saveKey(newKey, info.private_key_openssh, pass, true, &err);
        wipeArmor();
        if (pass && !pass->empty())
            sodium_memzero(pass->data(), pass->size());
        pass.reset();
        if (!saved) {
            kc.actionError = "Couldn't save the imported key: " + (err.empty() ? std::string("unknown error") : err);
            return;
        }
        std::string newId = newKey.id;
        reloadData(app, b);
        kc.selected = newId;
        kc.form = KeyForm::None;
        if (!kc.passphrase.empty())
            sodium_memzero(kc.passphrase.data(), kc.passphrase.size());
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
        app.addToast(ToastKind::Success, "Key imported");
        return;
    }

    std::string name = trim(kc.name);
    if (name.empty()) {
        kc.nameError = "Give this key a name.";
        return;
    }
    for (auto& k : app.data.keys)
        if (lowerAscii(k.name) == lowerAscii(name)) {
            kc.nameError = "A key with this name already exists.";
            return;
        }
    if (!kc.passphrase.empty()) {
        kc.actionError =
            "Passphrase-protected generated keys aren't supported in this build yet. Leave the passphrase blank.";
        return;
    }
    SshKey newKey;
    std::string armor, err;
    if (!cppterm::generateEd25519OpenSshKey(name, name + "@cppterm", newKey, armor)) {
        kc.actionError = "Couldn't generate the key.";
        return;
    }
    if (!b.vault.saveKey(newKey, armor, std::nullopt, true, &err)) {
        kc.actionError = "Couldn't save the key: " + err;
        return;
    }
    std::string newId = newKey.id;
    if (!armor.empty())
        sodium_memzero(armor.data(), armor.size());
    reloadData(app, b);
    kc.selected = newId;
    kc.form = KeyForm::None;
    kc.name.clear();
    kc.passphrase.clear();
    app.addToast(ToastKind::Success, "Key generated");
}

void liveKeychainRemove(App& app, LiveBackend& b) {
    if (!app.keychain.selected)
        return;
    std::string id = *app.keychain.selected;
    std::string label;
    for (auto& k : app.data.keys)
        if (k.id == id)
            label = k.name;
    std::vector<std::string> users;
    for (const auto& h : app.data.hosts)
        for (const auto& ident : h.identities)
            if (ident.auth_method == "key" && ident.key_id && *ident.key_id == id)
                users.push_back(h.label + " / " + ident.username);
    if (!users.empty()) {
        std::string msg = "Can't remove " + label + ". It's used by " + std::to_string(users.size()) + " host user" +
                          (users.size() == 1 ? "" : "s") + ": ";
        for (size_t i = 0; i < users.size(); ++i) {
            if (i)
                msg += ", ";
            msg += users[i];
        }
        app.addToast(ToastKind::Danger, msg);
        app.keychain.confirmRemove = false;
        return;
    }
    std::string err;
    if (!b.vault.deleteKey(id, &err)) {
        app.addToast(ToastKind::Danger, "Couldn't remove the key: " + err);
        return;
    }
    reloadData(app, b);
    app.keychain.selected = app.data.keys.empty() ? std::nullopt : std::optional<std::string>(app.data.keys.front().id);
    app.keychain.confirmRemove = false;
    app.addToast(ToastKind::Success, "Key removed");
}

void liveConnectHost(App& app, LiveBackend& b, const std::string& hostId, const std::string& identityId,
                     bool forceReconnect) {
    Host* host = app.hostById(hostId);
    if (!host)
        return;
    const HostIdentity* identity = identityId.empty() ? host->defaultIdentity() : host->identityById(identityId);
    if (!identity)
        return;
    // Same user on the same host always reuses its existing tab.
    if (Tab* existing = app.terminalTabForIdentity(host->id, identity->username)) {
        app.activateTab(existing->id, 0);
        app.overlay = Overlay::None;
        if (forceReconnect && existing->status != ConnStatus::Connected && existing->status != ConnStatus::Connecting)
            liveReconnectTab(app, b, existing->id);
        return;
    }
    int id = app.nextTabId++;
    app.tabs.push_back(makeLiveTab(id, *host, *identity, ConnStatus::Connecting));
    app.activeTab = id;
    app.focusedTerminal = id;
    app.focusPane = 0;
    app.overlay = Overlay::None;
    b.connectHostAsync(app, *host, *identity, id, false);
}

void liveReconnectTab(App& app, LiveBackend& b, int tabId) {
    Tab* tb = app.tabById(tabId);
    if (!tb)
        return;
    if (!tb->profile.host_id)
        return;
    Host* host = app.hostById(*tb->profile.host_id);
    if (!host) {
        tb->status = ConnStatus::Failed;
        tb->error = "This host was deleted.";
        return;
    }
    const HostIdentity* ident = nullptr;
    if (tb->profile.identity_id)
        ident = host->identityById(*tb->profile.identity_id);
    if (!ident)
        ident = host->identityByUsername(tb->profile.username);
    if (!ident)
        ident = host->defaultIdentity();
    if (!ident) {
        tb->status = ConnStatus::Failed;
        tb->error = "This host has no saved user.";
        return;
    }
    b.closePane(tabId);
    tb->status = ConnStatus::Connecting;
    tb->error.clear();
    tb->profile.identity_id = ident->id;
    tb->profile.username = ident->username;
    b.connectHostAsync(app, *host, *ident, tabId, false);
}

void execLiveSnippet(App& app, LiveBackend& b, bool run) {
    Tab* tb = app.focusedTerminalTab();
    if (!tb || !tb->live) {
        app.addToast(ToastKind::Info, "Connect to a host before running snippets.");
        return;
    }
    auto* pane = b.paneForTab(tb->id);
    if (!pane || !pane->ssh || !pane->vt || tb->status != ConnStatus::Connected) {
        app.addToast(ToastKind::Info, "Connect to a host before running snippets.");
        return;
    }
    std::string cmd = sanitizePaste(app.snippet.command, true);
    if (cmd.empty())
        return;
    std::string payload = pane->vt->encodePaste(cmd);
    if (run)
        payload += "\r";
    pane->ssh->sendInput(payload);
    if (!run)
        app.addToast(ToastKind::Info, "Snippet pasted — press Enter to run");
}

bool liveSftpCommand(App& app, LiveBackend& b, const std::string& id) {
    auto starts = [&](const char* p) {
        return id.rfind(p, 0) == 0;
    };
    auto& s = app.sftp;
    if (id == "sftp:back") {
        app.view = MainView::Terminal;
        app.filesDock = false;
        return true;
    }
    if (id == "sftp:dock-close") {
        app.filesDock = false;
        return true;
    }
    // External OS file drops (Explorer/Finder): upload each dropped regular file into the current
    // remote folder, or into the folder row under the pointer.
    {
        int externalFolder = -1;
        if (parseSftpExternalDropCommand(id, externalFolder)) {
            std::vector<std::string> paths;
            paths.swap(s.pendingExternalUploads);
            if (!b.sftpSsh) {
                app.addToast(ToastKind::Danger, "SFTP is not connected");
                return true;
            }
            if (paths.empty())
                return true;
            std::string rdir = remoteAbs(s.remotePath);
            if (rdir.back() != '/')
                rdir += "/";
            if (externalFolder >= 0) {
                auto* destEntries = s.remoteEntries();
                if (destEntries && externalFolder < (int)destEntries->size() &&
                    (*destEntries)[(size_t)externalFolder].kind == FileKind::Dir)
                    rdir += (*destEntries)[(size_t)externalFolder].name + "/";
            }
            std::vector<SftpTransferItem> items;
            items.reserve(paths.size());
            for (const std::string& path : paths) {
                fs::path localPath = fs::u8path(path);
                const std::string name = pathUtf8(localPath.filename());
                std::error_code ec;
                uint64_t size = fs::is_regular_file(localPath, ec) ? (uint64_t)fs::file_size(localPath, ec) : 0;
                if (ec)
                    size = 0;
                SftpTransferItem item;
                item.name = name;
                item.totalSize = size;
                item.localPath = path;
                item.remoteDir = rdir;
                item.destPath = rdir;
                item.destLabel = rdir;
                item.entry = FileEntry{name, kindForName(name), size, ""};
                items.push_back(std::move(item));
            }
            queueLiveSftpBatch(app, b, TransferDir::Upload, std::move(items));
            return true;
        }
    }
    if (!b.sftpSsh)
        return true;
    if (id == "sftp:aim-local") {
        s.activeSide = Side::Local;
        return true;
    }
    if (id == "sftp:aim-remote") {
        s.activeSide = Side::Remote;
        return true;
    }
    if (id == "sftp:refresh") {
        refreshLiveSftpViews(app, b);
        app.addToast(ToastKind::Info, "Folder refreshed");
        return true;
    }
    auto openLocalAt = [&](const std::vector<std::string>& segs) {
        s.localPath = segs;
        s.localSel.reset();
        b.sftpLocalCwd = localAbs(segs);
        refreshLiveSftpViews(app, b);
    };
    auto openRemoteAt = [&](const std::vector<std::string>& segs) {
        s.remotePath = segs;
        s.remoteSel.reset();
        b.sftpRemoteCwd = remoteAbs(segs);
        refreshLiveSftpViews(app, b);
    };
    if (starts("sftp:crumb-local:")) {
        int d = 0;
        try {
            d = std::stoi(id.substr(18));
        } catch (...) {
        }
        auto p = s.localPath;
        if (d < (int)p.size())
            p.resize(std::max(0, d));
        openLocalAt(p);
        return true;
    }
    if (starts("sftp:crumb-remote:")) {
        int d = 0;
        try {
            d = std::stoi(id.substr(19));
        } catch (...) {
        }
        auto p = s.remotePath;
        if (d < (int)p.size())
            p.resize(std::max(0, d));
        openRemoteAt(p);
        return true;
    }
    if (starts("sftp:row-local:")) {
        int i = -1;
        try {
            i = std::stoi(id.substr(15));
        } catch (...) {
        }
        auto* entries = s.localEntries();
        s.activeSide = Side::Local;
        if (!entries || i < 0 || i >= (int)entries->size())
            return true;
        const FileEntry& e = (*entries)[i];
        if (e.kind == FileKind::Dir && s.localSel && *s.localSel == e.name) {
            auto p = s.localPath;
            p.push_back(e.name);
            openLocalAt(p);
        } else
            s.localSel = e.name;
        return true;
    }
    if (starts("sftp:row-remote:")) {
        int i = -1;
        try {
            i = std::stoi(id.substr(16));
        } catch (...) {
        }
        auto* entries = s.remoteEntries();
        s.activeSide = Side::Remote;
        if (!entries || i < 0 || i >= (int)entries->size())
            return true;
        const FileEntry& e = (*entries)[i];
        if (e.kind == FileKind::Dir && s.remoteSel && *s.remoteSel == e.name) {
            auto p = s.remotePath;
            p.push_back(e.name);
            openRemoteAt(p);
        } else
            s.remoteSel = e.name;
        return true;
    }
    if (id == "sftp:new-folder") {
        s.folderOpen = true;
        s.folderEdit.clear();
        s.folderError.clear();
        s.renameOpen = false;
        return true;
    }
    if (id == "sftp:rename") {
        const auto& sel = s.activeSide == Side::Local ? s.localSel : s.remoteSel;
        if (!sel)
            return true;
        s.renameOpen = true;
        s.renameSide = s.activeSide;
        s.renameFrom = *sel;
        s.renameEdit = *sel;
        s.renameError.clear();
        s.folderOpen = false;
        return true;
    }
    if (id == "sftp:inline-cancel") {
        s.folderOpen = false;
        s.renameOpen = false;
        s.folderError.clear();
        s.renameError.clear();
        return true;
    }
    if (id == "sftp:inline-apply" || starts("submit:sftp:folder-input") || starts("submit:sftp:rename-input")) {
        std::string err;
        if (s.folderOpen) {
            std::string name = trim(s.folderEdit);
            if (name.empty()) {
                s.folderError = "Enter a folder name.";
                return true;
            }
            if (name.find('/') != std::string::npos || name.find('\\') != std::string::npos) {
                s.folderError = "Folder names can't contain slashes.";
                return true;
            }
            if (s.activeSide == Side::Remote) {
                std::string p = remoteAbs(s.remotePath);
                if (p.back() != '/')
                    p += "/";
                p += name;
                if (!b.sftpSsh->sftpMkdir(p, err)) {
                    s.folderError = err;
                    return true;
                }
            } else {
                std::error_code ec;
                if (!fs::create_directory(fs::u8path(localJoin(localAbs(s.localPath), name)), ec)) {
                    s.folderError = "Couldn't create folder: " + ec.message();
                    return true;
                }
            }
            s.folderOpen = false;
            refreshLiveSftpViews(app, b);
            app.addToast(ToastKind::Success, "Folder created");
            return true;
        }
        if (s.renameOpen) {
            std::string name = trim(s.renameEdit);
            if (name.empty()) {
                s.renameError = "Enter a new name.";
                return true;
            }
            if (name.find('/') != std::string::npos || name.find('\\') != std::string::npos) {
                s.renameError = "Names can't contain slashes.";
                return true;
            }
            if (s.renameSide == Side::Remote) {
                std::string dir = remoteAbs(s.remotePath);
                if (dir.back() != '/')
                    dir += "/";
                if (!b.sftpSsh->sftpRename(dir + s.renameFrom, dir + name, err)) {
                    s.renameError = err;
                    return true;
                }
                if (s.remoteSel && *s.remoteSel == s.renameFrom)
                    s.remoteSel = name;
            } else {
                std::string dir = localAbs(s.localPath);
                std::error_code ec;
                fs::rename(fs::u8path(localJoin(dir, s.renameFrom)), fs::u8path(localJoin(dir, name)), ec);
                if (ec) {
                    s.renameError = "Couldn't rename: " + ec.message();
                    return true;
                }
                if (s.localSel && *s.localSel == s.renameFrom)
                    s.localSel = name;
            }
            s.renameOpen = false;
            refreshLiveSftpViews(app, b);
            app.addToast(ToastKind::Success, "Renamed to " + name);
            return true;
        }
        return true;
    }
    if (id == "sftp:delete") {
        const auto& sel = s.activeSide == Side::Local ? s.localSel : s.remoteSel;
        if (!sel) {
            app.addToast(ToastKind::Info, "Select a file to delete.");
            return true;
        }
        std::string err;
        if (s.activeSide == Side::Remote) {
            std::string dir = remoteAbs(s.remotePath);
            if (dir.back() != '/')
                dir += "/";
            if (!b.sftpSsh->sftpUnlink(dir + *sel, err)) {
                app.addToast(ToastKind::Danger, "Couldn't delete: " + err);
                return true;
            }
            s.remoteSel.reset();
        } else {
            std::error_code ec;
            fs::remove(fs::u8path(localJoin(localAbs(s.localPath), *sel)), ec);
            if (ec) {
                app.addToast(ToastKind::Danger, "Couldn't delete: " + ec.message());
                return true;
            }
            s.localSel.reset();
        }
        refreshLiveSftpViews(app, b);
        app.addToast(ToastKind::Success, "Deleted “" + *sel + "”");
        return true;
    }
    // Drag & drop drops arrive as encoded ids; toolbar buttons use the pane selection instead.
    Side dropFrom = Side::Local;
    int dropSrcRow = -1, dropFolderRow = -1;
    const bool isDrop = parseSftpDropCommand(id, dropFrom, dropSrcRow, dropFolderRow);
    if (id == "sftp:upload" || (isDrop && dropFrom == Side::Local)) {
        auto* entries = s.localEntries();
        FileEntry ent;
        bool found = false;
        if (isDrop) {
            if (entries && dropSrcRow >= 0 && dropSrcRow < (int)entries->size()) {
                ent = (*entries)[(size_t)dropSrcRow];
                found = true;
            }
        } else if (entries && s.localSel) {
            for (auto& e : *entries)
                if (e.name == *s.localSel) {
                    ent = e;
                    found = true;
                    break;
                }
        }
        if (!found) {
            app.addToast(ToastKind::Info, "Select a file to upload — folder transfer isn't supported yet.");
            return true;
        }
        if (ent.kind == FileKind::Dir) {
            app.addToast(ToastKind::Info, "Folder transfer isn't supported yet.");
            return true;
        }
        std::string rdir = remoteAbs(s.remotePath);
        if (rdir.back() != '/')
            rdir += "/";
        if (isDrop && dropFolderRow >= 0) {
            // Dropped on a folder row: upload into that subfolder of the current remote directory.
            auto* destEntries = s.remoteEntries();
            if (destEntries && dropFolderRow < (int)destEntries->size() &&
                (*destEntries)[(size_t)dropFolderRow].kind == FileKind::Dir)
                rdir += (*destEntries)[(size_t)dropFolderRow].name + "/";
        }
        SftpTransferItem item;
        item.name = ent.name;
        item.totalSize = ent.size;
        item.localPath = localJoin(localAbs(s.localPath), ent.name);
        item.remoteDir = rdir;
        item.destPath = rdir;
        item.destLabel = rdir;
        item.entry = ent;
        queueLiveSftpBatch(app, b, TransferDir::Upload, {std::move(item)});
        return true;
    }
    if (id == "sftp:download" || (isDrop && dropFrom == Side::Remote)) {
        auto* entries = s.remoteEntries();
        FileEntry ent;
        bool found = false;
        if (isDrop) {
            if (entries && dropSrcRow >= 0 && dropSrcRow < (int)entries->size()) {
                ent = (*entries)[(size_t)dropSrcRow];
                found = true;
            }
        } else if (entries && s.remoteSel) {
            for (auto& e : *entries)
                if (e.name == *s.remoteSel) {
                    ent = e;
                    found = true;
                    break;
                }
        }
        if (!found) {
            app.addToast(ToastKind::Info, "Select a file to download — folder transfer isn't supported yet.");
            return true;
        }
        if (ent.kind == FileKind::Dir) {
            app.addToast(ToastKind::Info, "Folder transfer isn't supported yet.");
            return true;
        }
        std::string rdir = remoteAbs(s.remotePath);
        if (rdir.back() != '/')
            rdir += "/";
        std::string ldir = localAbs(s.localPath);
        std::string destLabel = s.localPath.empty() ? "C:" : s.localPath.back();
        if (isDrop && dropFolderRow >= 0) {
            // Dropped on a folder row: download into that subfolder of the current local directory.
            auto* destEntries = s.localEntries();
            if (destEntries && dropFolderRow < (int)destEntries->size() &&
                (*destEntries)[(size_t)dropFolderRow].kind == FileKind::Dir) {
                const std::string& folder = (*destEntries)[(size_t)dropFolderRow].name;
                ldir = localJoin(ldir, folder);
                destLabel = folder;
            }
        }
        SftpTransferItem item;
        item.name = ent.name;
        item.totalSize = ent.size;
        item.remotePath = rdir + ent.name;
        item.localDir = ldir;
        item.destPath = ldir;
        item.destLabel = destLabel;
        item.entry = ent;
        queueLiveSftpBatch(app, b, TransferDir::Download, {std::move(item)});
        return true;
    }
    if (starts("sftp:cancel:")) {
        int tid = -1;
        try {
            tid = std::stoi(id.substr(12));
        } catch (...) {
        }
        for (auto& t : s.transfers)
            if (t.id == tid && t.status == TransferStatus::Active) {
                auto it = b.sftpTransferCancels.find(tid);
                if (it != b.sftpTransferCancels.end() && it->second)
                    it->second->store(true);
                t.status = TransferStatus::Cancelled;
                app.addToast(ToastKind::Info, "Transfer cancelled: “" + t.name + "”");
                break;
            }
        return true;
    }
    if (id == "sftp:clear-done") {
        s.transfers.erase(std::remove_if(s.transfers.begin(), s.transfers.end(),
                                         [](const Transfer& t) { return t.status != TransferStatus::Active; }),
                          s.transfers.end());
        return true;
    }
    return true;
}

void syncFilesPanel(App& app, LiveBackend& b) {
    bool want = (app.view == MainView::Sftp || app.filesDock) && !app.tabs.empty();
    if (!want) {
        if (b.sftpSsh)
            b.closeSftp();
        return;
    }
    std::string err;
    if (!b.ensureSftp(app, &err)) {
        app.addToast(ToastKind::Danger, "SFTP is not connected: " + err);
        app.filesDock = false;
        app.view = MainView::Terminal;
    }
}

void syncPendingPrompt(App& app, LiveBackend& b) {
    if (b.pendingPromptTabId >= 0 && app.overlay != Overlay::HostKey) {
        if (b.pendingSsh)
            b.pendingSsh->close();
        if (auto* tb = app.tabById(b.pendingPromptTabId)) {
            if (tb->status == ConnStatus::WaitingHostKey) {
                tb->status = ConnStatus::Failed;
                tb->error = "Host key was not trusted.";
            }
        }
        b.pendingSsh.reset();
        b.pendingPromptTabId = -1;
        b.pendingPromptHostId.clear();
        b.pendingPromptIdentityId.clear();
    }
}

// ============================ Updater helpers ============================

constexpr const char* kUpdaterVerifyFailedToast = "The update couldn't be verified. Nothing was installed.";
constexpr const char* kUpdaterOfflineMessage = "Couldn't reach GitHub. Check your connection.";
constexpr const char* kUpdaterRateLimitedMessage = "GitHub's release API rate limit was reached. Try again later.";
constexpr const char* kUpdaterUnsupportedReason =
    "Automatic updates aren't available for this build. Download new releases from GitHub.";
constexpr const char* kUpdaterNotWritableReason =
    "CppTerm can't write to its install folder. Download the update from GitHub instead.";
constexpr const char* kUpdaterRestartTransfersTooltip = "Finish or cancel transfers first";

std::string currentExePathUtf8() {
    return json::us(QCoreApplication::applicationFilePath());
}

std::vector<std::string> currentProcessArgs() {
    std::vector<std::string> out;
    const QStringList args = QCoreApplication::arguments();
    for (int i = 1; i < args.size(); ++i)
        out.push_back(json::us(args.at(i)));
    return out;
}

uint64_t nowUnixSeconds() {
    using namespace std::chrono;
    const auto secs = duration_cast<seconds>(system_clock::now().time_since_epoch()).count();
    return secs > 0 ? static_cast<uint64_t>(secs) : 0;
}

bool isUpdaterVerificationError(cppterm::updater::ErrorKind kind) {
    using cppterm::updater::ErrorKind;
    return kind == ErrorKind::InvalidSignature || kind == ErrorKind::ChecksumMismatch ||
           kind == ErrorKind::InvalidChecksumFormat;
}

void postUpdaterDownloadError(LiveBackend* self, int epoch, const cppterm::updater::Candidate& c,
                              const cppterm::updater::Error& error, bool autoDownload) {
    using namespace cppterm::updater;
    if (error.kind == ErrorKind::NotWritable) {
        self->postUI([self, epoch, c](App& a) {
            if (self->updaterEpoch != epoch)
                return;
            self->updaterRunning = false;
            self->updaterCandidate.reset();
            a.updater.phase = "ManualDownload";
            a.updater.version = c.version;
            a.updater.notes = c.notes;
            a.updater.htmlUrl = c.htmlUrl;
            a.updater.message = kUpdaterNotWritableReason;
            a.updater.detail = kUpdaterNotWritableReason;
        });
        return;
    }
    if (error.kind == ErrorKind::RateLimited || error.kind == ErrorKind::Transport) {
        if (autoDownload) {
            self->postUI([self, epoch](App& a) {
                if (self->updaterEpoch != epoch)
                    return;
                self->updaterRunning = false;
                self->updaterCandidate.reset();
                a.updater.phase = "Idle";
                a.updater.message.clear();
                a.updater.detail.clear();
            });
        } else {
            const std::string msg =
                error.kind == ErrorKind::RateLimited ? kUpdaterRateLimitedMessage : kUpdaterOfflineMessage;
            self->postUI([self, epoch, msg](App& a) {
                if (self->updaterEpoch != epoch)
                    return;
                self->updaterRunning = false;
                self->updaterCandidate.reset();
                a.updater.phase = "Error";
                a.updater.message = msg;
                a.updater.detail.clear();
            });
        }
        return;
    }
    if (isUpdaterVerificationError(error.kind)) {
        self->postUI([self, epoch](App& a) {
            if (self->updaterEpoch != epoch)
                return;
            self->updaterRunning = false;
            self->updaterCandidate.reset();
            a.updater.phase = "Error";
            a.updater.message = kUpdaterVerifyFailedToast;
            a.updater.detail.clear();
            if (a.mode == AppMode::Unlocked)
                a.addToast(ToastKind::Danger, kUpdaterVerifyFailedToast);
        });
        return;
    }
    const std::string msg = error.message;
    self->postUI([self, epoch, msg](App& a) {
        if (self->updaterEpoch != epoch)
            return;
        self->updaterRunning = false;
        self->updaterCandidate.reset();
        a.updater.phase = "Error";
        a.updater.message = msg;
        a.updater.detail.clear();
    });
}

void runUpdaterDownloadWorker(LiveBackend* self, int epoch, const std::string& exe, const std::string& statePath,
                              const cppterm::updater::Candidate& candidate, bool autoDownload) {
    using namespace cppterm::updater;
    Status writable = ensureWritable(exe);
    if (!writable.ok()) {
        postUpdaterDownloadError(self, epoch, candidate, writable.error, autoDownload);
        return;
    }
    CurlTransport http("CppTerm-Updater/" + std::string(CURRENT_VERSION));
    auto bytes = downloadAndVerify(candidate, http);
    if (!bytes.ok()) {
        postUpdaterDownloadError(self, epoch, candidate, bytes.error, autoDownload);
        return;
    }
    auto version = Version::parse(candidate.version);
    if (!version.ok()) {
        postUpdaterDownloadError(self, epoch, candidate, version.error, autoDownload);
        return;
    }
    Status staged = stageUpdate(exe, version.value, sha256Hex(bytes.value), bytes.value);
    if (!staged.ok()) {
        postUpdaterDownloadError(self, epoch, candidate, staged.error, autoDownload);
        return;
    }
    UpdateState state = loadState(statePath);
    state.stagedVersion = candidate.version;
    state.failedVersion.reset();
    saveState(statePath, state);
    self->postUI([self, epoch, candidate](App& a) {
        if (self->updaterEpoch != epoch)
            return;
        self->updaterRunning = false;
        self->updaterCandidate.reset();
        a.updater.phase = "Ready";
        a.updater.version = candidate.version;
        a.updater.notes = candidate.notes;
        a.updater.htmlUrl = candidate.htmlUrl;
        a.updater.message.clear();
        a.updater.detail.clear();
        a.updater.stripDismissed = false;
    });
}

void openUpdaterRelease(App& app) {
    const std::string url =
        app.updater.htmlUrl.empty() ? std::string(cppterm::updater::kFallbackReleaseUrl) : app.updater.htmlUrl;
    if (!cppterm::updater::isAllowedReleaseUrl(url)) {
        app.addToast(ToastKind::Danger, "That link isn't a CppTerm release page, so it wasn't opened.");
        return;
    }
    if (!platform::openUrl(url))
        app.addToast(ToastKind::Danger, "Couldn't open the release page in your browser.");
}

void requestUpdaterRestart(App& app) {
    if (app.updater.phase != "Ready" || !app.backend)
        return;
    const std::string blocked = updaterRestartBlockedReason(app);
    if (!blocked.empty()) {
        app.addToast(ToastKind::Info, blocked);
        return;
    }
    const int sessions = updaterSessionCount(app);
    if (sessions > 0) {
        app.updater.restartConfirm = true;
        app.updater.pendingSessions = sessions;
        return;
    }
    app.backend->beginUpdaterRestart(app);
}

}  // namespace

bool LiveBackend::handleLiveCommand(App& app, const std::string& id) {
    auto starts = [&](const char* p) {
        return id.rfind(p, 0) == 0;
    };
    auto ends = [&](const char* s) {
        size_t n = std::strlen(s);
        return id.size() >= n && id.compare(id.size() - n, n, s) == 0;
    };

    // ---- Updater (Settings -> Updates, restart strip, confirmation dialog) ----
    if (id == "settings-check-updates") {
        app.settings.checkUpdatesOnStartup = !app.settings.checkUpdatesOnStartup;
        return true;
    }
    if (id == "settings-auto-download") {
        app.settings.autoDownloadUpdates = !app.settings.autoDownloadUpdates;
        return true;
    }
    if (id == "settings-update-now") {
        startUpdaterCheck(app, false);
        return true;
    }
    if (id == "settings-update-download") {
        startUpdaterDownload(app);
        return true;
    }
    if (id == "update:later") {
        app.updater.stripDismissed = true;
        return true;
    }
    if (id == "update:notes" || id == "settings-update-notes" || id == "settings-update-github") {
        openUpdaterRelease(app);
        return true;
    }
    if (id == "update:restart" || id == "settings-update-restart") {
        requestUpdaterRestart(app);
        return true;
    }
    if (id == "update-confirm-cancel") {
        app.updater.restartConfirm = false;
        app.updater.pendingSessions = 0;
        return true;
    }
    if (id == "update-confirm-restart") {
        app.updater.restartConfirm = false;
        if (app.updater.phase == "Ready")
            beginUpdaterRestart(app);
        return true;
    }

    // ---- Host-key prompt (TOFU) ----
    if (id == "hostkey:cancel") {
        if (pendingSsh)
            pendingSsh->close();
        pendingSsh.reset();
        if (auto* tb = app.tabById(pendingPromptTabId)) {
            tb->status = ConnStatus::Failed;
            tb->error = "Host key was not trusted.";
        }
        pendingPromptTabId = -1;
        pendingPromptHostId.clear();
        pendingPromptIdentityId.clear();
        app.hostKey.active = false;
        app.closeOverlay();
        app.addToast(ToastKind::Info, "Host key was not trusted");
        return true;
    }
    if (id == "hostkey:trust") {
        if (!pendingSsh)
            return true;
        Host* h = app.hostById(pendingPromptHostId);
        if (!h)
            return true;
        KnownHost kh;
        kh.id = newUuid();
        kh.hostname = h->hostname;
        kh.port = h->port;
        kh.key_type = pendingKeyInfo.key_type;
        kh.public_key = pendingKeyInfo.public_key;
        kh.fingerprint_sha256 = pendingKeyInfo.fingerprint;
        kh.added_at = nowMillis();
        std::string err;
        if (!vault.addKnownHost(kh, &err)) {
            app.addToast(ToastKind::Danger, "Couldn't save the trusted key: " + err);
            return true;
        }
        app.data.known_hosts.push_back(kh);
        persisted.known_hosts.push_back(kh);
        auto ssh = pendingSsh;
        auto auth = pendingAuth;
        int tabId = pendingPromptTabId;
        Host hostCopy = *h;
        pendingSsh.reset();
        pendingPromptTabId = -1;
        pendingPromptHostId.clear();
        pendingPromptIdentityId.clear();
        app.hostKey.active = false;
        app.closeOverlay();
        if (auto* tb = app.tabById(tabId)) {
            tb->status = ConnStatus::Connecting;
            tb->error.clear();
        }
        startPendingShell(*this, app, ssh, std::move(auth), tabId, hostCopy);
        app.addToast(ToastKind::Success, "Trusted host key — connecting");
        return true;
    }
    if (id == "hostkey:replace") {
        if (!app.hostKey.ack)
            return false;
        std::string lookupHostId = pendingPromptHostId.empty() ? app.hostKey.hostId.value_or("") : pendingPromptHostId;
        Host* h = app.hostById(lookupHostId);
        if (!h)
            return false;
        std::string hostId = h->id;
        std::string identityId = pendingPromptIdentityId;
        std::string err;
        bool updated = false;
        for (auto& kh : app.data.known_hosts) {
            if (kh.port == h->port && normalizeHostname(kh.hostname) == normalizeHostname(h->hostname) &&
                kh.key_type == app.hostKey.keyType) {
                kh.fingerprint_sha256 = app.hostKey.fingerprint;
                kh.public_key = synthPublicKey(kh.key_type, kh.fingerprint_sha256, kh.hostname);
                kh.added_at = nowMillis();
                if (!vault.updateKnownHost(kh, &err)) {
                    app.addToast(ToastKind::Danger, "Couldn't replace the trusted key: " + err);
                    return true;
                }
                persisted = app.data;
                updated = true;
                break;
            }
        }
        if (pendingSsh)
            pendingSsh->close();
        pendingSsh.reset();
        pendingPromptTabId = -1;
        pendingPromptHostId.clear();
        pendingPromptIdentityId.clear();
        app.hostKey.active = false;
        app.closeOverlay();
        if (updated)
            app.addToast(ToastKind::Success, "Trusted key replaced — connecting");
        liveConnectHost(app, *this, hostId, identityId, true);
        return true;
    }

    // ---- Host editor persistence ----
    if (id == "host-editor:save" || id == "host-editor:save-connect" ||
        (starts("submit:host-editor:") && id != "submit:host-editor:new-group")) {
        liveSaveHost(app, *this, id == "host-editor:save-connect");
        return true;
    }
    if (id == "host-editor:delete-confirm") {
        liveDeleteHost(app, *this);
        return true;
    }

    // ---- Keychain persistence ----
    if (id == "keychain:submit-form" || id == "submit:keychain:name" || id == "submit:keychain:passphrase") {
        liveKeychainSubmit(app, *this);
        return true;
    }
    if (id == "keychain:remove-confirm") {
        liveKeychainRemove(app, *this);
        return true;
    }

    // ---- Connect / reconnect ----
    if (starts("host-identity:")) {
        std::string rest = id.substr(14);
        size_t colon = rest.find(':');
        if (colon != std::string::npos)
            liveConnectHost(app, *this, rest.substr(0, colon), rest.substr(colon + 1));
        return true;
    }
    if (starts("host-row:")) {
        liveConnectHost(app, *this, id.substr(9));
        return true;
    }
    if (starts("empty-fav:")) {
        liveConnectHost(app, *this, id.substr(10));
        return true;
    }
    if (starts("live-reconnect:")) {
        int tid = -1;
        try {
            tid = std::stoi(id.substr(15));
        } catch (...) {
        }
        if (tid >= 0)
            liveReconnectTab(app, *this, tid);
        return true;
    }
    if (id == "live-known-hosts") {
        app.openKnownHosts("tool-known-hosts");
        return true;
    }
    if (starts("quick-connect:")) {
        std::string input = trim(id.substr(14));
        size_t at = input.find('@');
        std::string user = at == std::string::npos ? "" : input.substr(0, at);
        std::string hp = at == std::string::npos ? input : input.substr(at + 1);
        int port = 22;
        size_t colon = hp.rfind(':');
        if (colon != std::string::npos) {
            try {
                port = std::stoi(hp.substr(colon + 1));
            } catch (...) {
                port = 22;
            }
            hp = hp.substr(0, colon);
        }
        if (user.empty()) {
            std::string hd = homeDir();
            size_t sl = hd.find_last_of("/\\");
            user = sl == std::string::npos ? hd : hd.substr(sl + 1);
        }
        // Match by server (hostname + port), not username: one host can hold many users.
        const std::string natural = hostNaturalKey(hp, port);
        Host* existing = nullptr;
        for (auto& h : app.data.hosts)
            if (hostNaturalKey(h.hostname, h.port) == natural) {
                existing = &h;
                break;
            }
        if (existing) {
            if (const HostIdentity* ident = existing->identityByUsername(user)) {
                liveConnectHost(app, *this, existing->id, ident->id);
                return true;
            }
            // Add a new user identity to the existing host.
            Host updated = *existing;
            HostIdentity ni;
            ni.id = newUuid();
            ni.host_id = updated.id;
            ni.username = user;
            ni.auth_method = "password";
            ni.is_default = false;
            ni.created_at = ni.updated_at = nowMillis();
            updated.identities.push_back(ni);
            std::string err;
            if (!vault.saveHost(updated, {}, &err)) {
                app.addToast(ToastKind::Danger, "Couldn't save the host: " + err);
                return true;
            }
            std::string hostId = updated.id;
            std::string newIdentId = ni.id;
            reloadData(app, *this);
            app.addToast(ToastKind::Info, "Saved " + user + "@" + hp + " - set a password or key in the host editor");
            app.openHostEditor(hostId, "search-trigger");
            if (Host* sh = app.hostById(hostId)) {
                for (size_t i = 0; i < sh->identities.size(); ++i)
                    if (sh->identities[i].id == newIdentId) {
                        app.hostForm.selectedIdentity = (int)i;
                        break;
                    }
            }
            return true;
        }
        // Save a host without a password so the user can edit it.
        Host h;
        h.id = newUuid();
        h.label = hp;
        h.hostname = hp;
        h.port = port;
        int64_t stamp = nowMillis();
        h.created_at = h.updated_at = stamp;
        HostIdentity ident;
        ident.id = newUuid();
        ident.host_id = h.id;
        ident.username = user;
        ident.auth_method = "password";
        ident.is_default = true;
        ident.created_at = ident.updated_at = stamp;
        h.identities.push_back(ident);
        std::string err;
        if (!vault.saveHost(h, {}, &err)) {
            app.addToast(ToastKind::Danger, "Couldn't save the host: " + err);
            return true;
        }
        std::string hostId = h.id;
        reloadData(app, *this);
        app.addToast(ToastKind::Info, "Saved " + user + "@" + hp + " - set a password or key in the host editor");
        app.openHostEditor(hostId, "search-trigger");
        app.hostForm.selectedIdentity = 0;
        return true;
    }

    // ---- Files/SFTP ----
    if (starts("sftp:")) {
        return liveSftpCommand(app, *this, id);
    }

    // ---- Snippets ----
    if (id == "snippet:paste") {
        execLiveSnippet(app, *this, false);
        return true;
    }
    if (id == "snippet:run") {
        Tab* tb = app.focusedTerminalTab();
        auto* pane = tb ? paneForTab(tb->id) : nullptr;
        if (!tb || !pane || !pane->ssh || tb->status != ConnStatus::Connected) {
            app.addToast(ToastKind::Info, "Connect to a host before running snippets.");
            return true;
        }
        if (app.settings.confirmSnippetRun) {
            app.snippet.runConfirm = true;
            return true;
        }
        execLiveSnippet(app, *this, true);
        return true;
    }
    if (id == "snippet:run-confirm") {
        app.snippet.runConfirm = false;
        execLiveSnippet(app, *this, true);
        return true;
    }
    if (id == "snippet:run-cancel") {
        app.snippet.runConfirm = false;
        return true;
    }

    // ---- Import / export ----
    if (id == "ie:export-submit" || starts("submit:ie:export-")) {
        liveDoExport(app, *this);
        return true;
    }
    if (id == "ie:import-preview" || id == "ie:import-confirm" || id == "submit:ie:import-pw") {
        app.ie.importError = "Importing export files isn't available in this build yet.";
        return true;
    }

    // ---- Settings guard ----
    if (id == "settings:reset") {
        app.addToast(ToastKind::Info, "Reset demo data is only available in demo mode");
        return true;
    }

    return false;
}

bool LiveBackend::persistAfterDispatch(App& app) {
    if (!vault.isUnlocked())
        return false;
    if (app.mode != AppMode::Unlocked)
        return false;
    syncPendingPrompt(app, *this);
    bool dataChanged = false;
    std::string err;

    // Groups (new inline groups only).
    for (auto& g : app.data.groups) {
        bool exists = false;
        for (auto& pg : persisted.groups)
            if (pg.id == g.id || lowerAscii(pg.name) == lowerAscii(g.name)) {
                exists = true;
                break;
            }
        if (!exists) {
            Group out;
            if (vault.createGroup(g.name, out, &err)) {
                g.id = out.id;
                g.sort_order = out.sort_order;
                g.created_at = out.created_at;
                g.updated_at = out.updated_at;
                dataChanged = true;
            }
        }
    }
    // Known hosts.
    for (auto& kh : app.data.known_hosts) {
        const KnownHost* old = nullptr;
        for (auto& pk : persisted.known_hosts)
            if (pk.id == kh.id) {
                old = &pk;
                break;
            }
        if (!old) {
            if (kh.id.empty())
                kh.id = newUuid();
            if (kh.added_at == 0)
                kh.added_at = nowMillis();
            if (vault.addKnownHost(kh, &err))
                dataChanged = true;
        } else if (!sameKnown(kh, *old)) {
            if (vault.updateKnownHost(kh, &err))
                dataChanged = true;
        }
    }
    for (auto& pk : persisted.known_hosts) {
        bool exists = false;
        for (auto& kh : app.data.known_hosts)
            if (kh.id == pk.id) {
                exists = true;
                break;
            }
        if (!exists && vault.deleteKnownHost(pk.id, &err))
            dataChanged = true;
    }
    // Snippets.
    for (auto& sn : app.data.snippets) {
        const Snippet* old = nullptr;
        for (auto& ps : persisted.snippets)
            if (ps.id == sn.id) {
                old = &ps;
                break;
            }
        if (!old) {
            if (sn.id.empty())
                sn.id = newUuid();
            if (vault.saveSnippet(sn, true, &err))
                dataChanged = true;
        } else if (!sameSnippet(sn, *old)) {
            if (vault.saveSnippet(sn, false, &err))
                dataChanged = true;
        }
    }
    for (auto& ps : persisted.snippets) {
        bool exists = false;
        for (auto& sn : app.data.snippets)
            if (sn.id == ps.id) {
                exists = true;
                break;
            }
        if (!exists && vault.deleteSnippet(ps.id, &err))
            dataChanged = true;
    }
    // Forwards.
    for (auto& f : app.data.forwards) {
        const PortForward* old = nullptr;
        for (auto& pf : persisted.forwards)
            if (pf.id == f.id) {
                old = &pf;
                break;
            }
        if (!old) {
            if (f.id.empty())
                f.id = newUuid();
            if (vault.saveForward(f, true, &err))
                dataChanged = true;
        } else if (!sameFwd(f, *old)) {
            if (vault.saveForward(f, false, &err))
                dataChanged = true;
        }
    }
    for (auto& pf : persisted.forwards) {
        bool exists = false;
        for (auto& f : app.data.forwards)
            if (f.id == pf.id) {
                exists = true;
                break;
            }
        if (!exists && vault.deleteForward(pf.id, &err))
            dataChanged = true;
    }
    // Hosts (public fields; password and identity edits go through liveSaveHost / quick connect).
    for (auto& h : app.data.hosts) {
        const Host* old = nullptr;
        for (auto& ph : persisted.hosts)
            if (ph.id == h.id) {
                old = &ph;
                break;
            }
        if (!old) {
            if (h.id.empty())
                h.id = newUuid();
            if (vault.saveHost(h, {}, &err))
                dataChanged = true;
        } else if (!sameHostPublic(h, *old)) {
            if (vault.saveHost(h, {}, &err))
                dataChanged = true;
        }
    }
    for (auto& ph : persisted.hosts) {
        bool exists = false;
        for (auto& h : app.data.hosts)
            if (h.id == ph.id) {
                exists = true;
                break;
            }
        if (!exists && vault.deleteHost(ph.id, &err))
            dataChanged = true;
    }
    if (dataChanged)
        reloadData(app, *this);

    saveSettingsFromApp(app);
    syncFilesPanel(app, *this);
    syncForwards(app, *this);
    persistWorkspace(app);
    return dataChanged;
}

// ============================ Keyboard / text input ============================

bool App::liveOnKey(int key, bool ctrl, bool shift, bool alt) {
    if (overlay != Overlay::None)
        return false;
    Tab* tab = focusedTerminalTab();
    if (!tab || !tab->live || !backend)
        return false;
    auto* pane = backend->paneForTab(tab->id);
    if (!pane || !pane->ssh || !pane->vt)
        return false;
    if (tab->status != ConnStatus::Connected)
        return false;
    VtTerminal& vt = *pane->vt;
    bool command = ctrl && !alt;

    if (command && key == 'C') {
        if (shift) {
            clipWriteText(vt.visibleText());
            addToast(ToastKind::Success, "Terminal buffer copied");
        } else
            pane->ssh->sendInput("\x03");
        return true;
    }
    if (command && key == 'V') {
        std::string clip = clipReadText();
        if (clip.empty()) {
            addToast(ToastKind::Info, "Clipboard is empty");
            return true;
        }
        pane->ssh->sendInput(vt.encodePaste(clip));
        return true;
    }
    if (key == Qt::Key_PageUp) {
        vt.scrollPage(1);
        return true;
    }
    if (key == Qt::Key_PageDown) {
        vt.scrollPage(-1);
        return true;
    }

    int mods = (shift ? 1 : 0) | (alt ? 2 : 0) | (ctrl ? 4 : 0);
    auto send = [&](VtKey k, int m = 0, uint32_t cp = 0) {
        pane->ssh->sendInput(vt.encodeKey(k, m, cp));
        return true;
    };
    switch (key) {
        case Qt::Key_Return:
            return send(VtKey::Enter, (ctrl ? 4 : 0) | (alt ? 2 : 0));
        case Qt::Key_Tab:
            return send(VtKey::Tab, shift ? 1 : 0);
        case Qt::Key_Backspace:
            return send(VtKey::Backspace, mods);
        case Qt::Key_Escape:
            return send(VtKey::Escape, (ctrl ? 4 : 0) | (alt ? 2 : 0));
        case Qt::Key_Up:
            return send(VtKey::Up, mods);
        case Qt::Key_Down:
            return send(VtKey::Down, mods);
        case Qt::Key_Left:
            return send(VtKey::Left, mods);
        case Qt::Key_Right:
            return send(VtKey::Right, mods);
        case Qt::Key_Home:
            return send(VtKey::Home, mods);
        case Qt::Key_End:
            return send(VtKey::End, mods);
        case Qt::Key_Insert:
            return send(VtKey::Insert, mods);
        case Qt::Key_Delete:
            return send(VtKey::Delete, mods);
        case Qt::Key_F1:
        case Qt::Key_F2:
        case Qt::Key_F3:
        case Qt::Key_F4:
        case Qt::Key_F5:
        case Qt::Key_F6:
        case Qt::Key_F7:
        case Qt::Key_F8:
        case Qt::Key_F9:
        case Qt::Key_F10:
        case Qt::Key_F11:
        case Qt::Key_F12:
            return send((VtKey)((int)VtKey::F1 + (key - Qt::Key_F1)), mods);
        default:
            break;
    }
    if (ctrl || alt) {
        if (key >= 'A' && key <= 'Z')
            return send(VtKey::Char, mods, (uint32_t)(key - 'A' + 'a'));
        if (key >= '0' && key <= '9')
            return send(VtKey::Char, mods, (uint32_t)key);
        if (key == Qt::Key_QuoteLeft)
            return send(VtKey::Char, mods, (uint32_t)'@');
        if (key == Qt::Key_BracketLeft)
            return send(VtKey::Char, mods, (uint32_t)'[');
        if (key == Qt::Key_BracketRight)
            return send(VtKey::Char, mods, (uint32_t)']');
        if (key == Qt::Key_Backslash)
            return send(VtKey::Char, mods, (uint32_t)'\\');
        if (key == Qt::Key_Apostrophe)
            return send(VtKey::Char, mods, (uint32_t)'\'');
        return false;
    }
    return false;
}

void App::liveSendText(const std::string& utf8) {
    if (!live || !backend || overlay != Overlay::None || mode != AppMode::Unlocked)
        return;
    Tab* tab = focusedTerminalTab();
    if (!tab || !tab->live || tab->status != ConnStatus::Connected)
        return;
    auto* pane = backend->paneForTab(tab->id);
    if (pane && pane->ssh)
        pane->ssh->sendInput(utf8);
}

bool App::liveOnText(const std::string& utf8) {
    if (!live || !backend || overlay != Overlay::None || mode != AppMode::Unlocked)
        return false;
    Tab* tab = focusedTerminalTab();
    if (!tab || !tab->live || tab->status != ConnStatus::Connected)
        return false;
    auto* pane = backend->paneForTab(tab->id);
    if (!pane || !pane->ssh)
        return false;
    pane->ssh->sendInput(utf8);
    return true;
}

// ============================ Live paint extras ============================

void paintUpdateStrip(App& app, Ui& ui, const Palette& t, float w, Rect r) {
    Gfx& g = *ui.g;
    g.fillRect(r, t.raised);
    g.fillRect(Rect(r.x, r.y, r.w, 1.0f), t.accent_line);
    drawIcon(g, Icon::Download, Rect(r.x + 12.0f, r.y + 9.0f, 14.0f, 14.0f), t.accent_text);
    std::string title = "Update v" + app.updater.version + " ready";
    g.drawText(Rect(r.x + 34.0f, r.y, 240.0f, r.h), title, ts::SMALL_MEDIUM, t.text, HAlign::Left, VAlign::Middle);
    float x = r.r() - 12.0f;
    const bool canRestart = updaterRestartBlockedReason(app).empty();
    float bw = widgets::btnWidth(ui, "Restart now", true, true);
    widgets::btn(ui, "update:restart", Rect(x - bw, r.y + 3.0f, bw, 26.0f), "Restart now", BtnKind::Primary, t, true,
                 canRestart, Icon::Refresh, 14.0f);
    x -= bw + 4.0f;
    float lw = widgets::btnWidth(ui, "Later", true, false);
    widgets::btn(ui, "update:later", Rect(x - lw, r.y + 3.0f, lw, 26.0f), "Later", BtnKind::Ghost, t, true, true);
    x -= lw + 4.0f;
    float rw = widgets::btnWidth(ui, "Release notes", true, false);
    widgets::btn(ui, "update:notes", Rect(x - rw, r.y + 3.0f, rw, 26.0f), "Release notes", BtnKind::Ghost, t, true,
                 true);
    (void)w;
}

void paintUpdateRestartConfirm(App& app, Ui& ui, const Palette& t, float w, float h) {
    if (!app.live || app.mode != AppMode::Unlocked || !app.updater.restartConfirm)
        return;
    Gfx& g = *ui.g;
    widgets::scrim(g, Rect(0, 0, w, h), t);
    ui.hit("update-confirm-cancel", Rect(0, 0, w, h));

    const int sessions = std::max(0, app.updater.pendingSessions);
    const std::string subtitle = "Update v" + app.updater.version;
    const std::string body = "CppTerm v" + app.updater.version + " is verified and ready. Restarting installs it now.";
    const std::string sessionsLine = "Restart to finish updating? This closes " + std::to_string(sessions) +
                                     (sessions == 1 ? " session." : " sessions.");
    const float pad = 24.0f;
    const float dw = std::min(470.0f, w - 32.0f);
    const float innerW = dw - pad * 2.0f;
    const float bodyH = g.measureText(body, ts::BODY, innerW, (unsigned)TextFlags::Wrap).height;
    const float sessionsH = g.measureText(sessionsLine, ts::SMALL, innerW, (unsigned)TextFlags::Wrap).height;
    const float btnH = 32.0f;
    const float dlgH = pad + ts::H1.lh + 4.0f + ts::SMALL.lh + 14.0f + bodyH + 8.0f + sessionsH + 18.0f + btnH + pad;
    Rect dlg((w - dw) * 0.5f, (h - dlgH) * 0.5f, dw, dlgH);
    widgets::dialogBox(g, dlg, t);
    ui.hit("update-confirm-dialog", dlg);
    const float x = dlg.x + pad;
    float y = dlg.y + pad;
    g.drawText(Rect(x, y, innerW - 34.0f, ts::H1.lh), "Restart to finish updating?", ts::H1, t.text, HAlign::Left,
               VAlign::Middle, (unsigned)TextFlags::Ellipsis);
    widgets::iconBtn(ui, "update-confirm-cancel", Rect(dlg.r() - 16.0f - 30.0f, dlg.y + 12.0f, 30.0f, 30.0f), Icon::X,
                     IconBtnKind::Ghost, t, 16.0f);
    y += ts::H1.lh + 4.0f;
    g.drawText(Rect(x, y, innerW, ts::SMALL.lh), subtitle, ts::SMALL, t.muted, HAlign::Left, VAlign::Middle);
    y += ts::SMALL.lh + 14.0f;
    g.drawText(Rect(x, y, innerW, bodyH + 1.0f), body, ts::BODY, t.text, HAlign::Left, VAlign::Top,
               (unsigned)TextFlags::Wrap);
    y += bodyH + 8.0f;
    g.drawText(Rect(x, y, innerW, sessionsH + 1.0f), sessionsLine, ts::SMALL, t.muted, HAlign::Left, VAlign::Top,
               (unsigned)TextFlags::Wrap);
    y += sessionsH + 18.0f;
    const float restartW = widgets::btnWidth(ui, "Restart now", true, true);
    const float cancelW = widgets::btnWidth(ui, "Cancel", true, false);
    widgets::btn(ui, "update-confirm-restart", Rect(dlg.r() - pad - restartW, y, restartW, btnH), "Restart now",
                 BtnKind::Primary, t, true, true, Icon::Refresh, 14.0f);
    widgets::btn(ui, "update-confirm-cancel", Rect(dlg.r() - pad - restartW - 8.0f - cancelW, y, cancelW, btnH),
                 "Cancel", BtnKind::Ghost, t, true, true);
}

int updaterSessionCount(const App& app) {
    int n = 0;
    for (const auto& t : app.tabs) {
        if (t.status == ConnStatus::Connected || t.status == ConnStatus::Connecting ||
            t.status == ConnStatus::WaitingHostKey)
            ++n;
    }
    return n;
}

std::string updaterRestartBlockedReason(const App& app) {
    for (const auto& t : app.sftp.transfers) {
        if (t.status == TransferStatus::Active)
            return kUpdaterRestartTransfersTooltip;
    }
    if (app.backend && app.backend->updaterRunning)
        return "Wait for the current operation to finish";
    return {};
}

// ============================ Updater orchestration ============================

void LiveBackend::startUpdaterCheck(App& app, bool autoCheck) {
    using namespace cppterm::updater;
    if (!updaterEnabled || !vault.isUnlocked() || app.mode != AppMode::Unlocked || updaterRunning)
        return;
    if (app.updater.phase == "Checking" || app.updater.phase == "Downloading" || app.updater.phase == "Ready")
        return;
    const int epoch = updaterEpoch;
    const std::string beforePhase = app.updater.phase;
    const std::string exe = currentExePathUtf8();
    const std::string statePath = paths.updaterStateFile;
    const std::string currentVersion = CURRENT_VERSION;
    const bool autoDownload = app.settings.autoDownloadUpdates;
    const uint64_t now = nowUnixSeconds();
    updaterRunning = true;
    app.updater.phase = "Checking";
    LiveBackend* self = this;
    std::thread([self, epoch, beforePhase, exe, statePath, currentVersion, autoCheck, autoDownload, now]() {
        using namespace cppterm::updater;
        UpdateState state = loadState(statePath);
        if (autoCheck && !checkDue(state, now)) {
            self->postUI([self, epoch, beforePhase](App& a) {
                if (self->updaterEpoch != epoch)
                    return;
                self->updaterRunning = false;
                a.updater.phase = beforePhase.empty() ? "Idle" : beforePhase;
            });
            return;
        }
        CurlTransport http("CppTerm-Updater/" + currentVersion);
        auto res = checkForUpdate(currentVersion, http);
        const bool completedApi = res.ok() || res.error.kind == ErrorKind::InvalidRelease ||
                                  res.error.kind == ErrorKind::AssetNotFound ||
                                  res.error.kind == ErrorKind::InvalidUrl || res.error.kind == ErrorKind::TooLarge;
        if (completedApi) {
            recordChecked(state, now);
            saveState(statePath, state);
        }
        if (res.ok()) {
            if (!res.value.candidate) {
                self->postUI([self, epoch](App& a) {
                    if (self->updaterEpoch != epoch)
                        return;
                    self->updaterRunning = false;
                    self->updaterCandidate.reset();
                    a.updater.phase = "UpToDate";
                    a.updater.version.clear();
                    a.updater.notes.clear();
                    a.updater.htmlUrl.clear();
                    a.updater.message.clear();
                    a.updater.detail.clear();
                });
                return;
            }
            const Candidate candidate = *res.value.candidate;
            if (!autoDownload) {
                self->postUI([self, epoch, candidate](App& a) {
                    if (self->updaterEpoch != epoch)
                        return;
                    self->updaterRunning = false;
                    self->updaterCandidate = candidate;
                    a.updater.phase = "Available";
                    a.updater.version = candidate.version;
                    a.updater.notes = candidate.notes;
                    a.updater.htmlUrl = candidate.htmlUrl;
                    a.updater.message.clear();
                    a.updater.detail.clear();
                });
                return;
            }
            self->postUI([self, epoch, candidate](App& a) {
                if (self->updaterEpoch != epoch)
                    return;
                self->updaterCandidate.reset();
                a.updater.phase = "Downloading";
                a.updater.version = candidate.version;
                a.updater.notes = candidate.notes;
                a.updater.htmlUrl = candidate.htmlUrl;
                a.updater.message.clear();
                a.updater.detail.clear();
                a.updater.stripDismissed = false;
            });
            runUpdaterDownloadWorker(self, epoch, exe, statePath, candidate, true);
            return;
        }
        const Error error = res.error;
        if (error.kind == ErrorKind::RateLimited || error.kind == ErrorKind::Transport) {
            if (autoCheck) {
                self->postUI([self, epoch](App& a) {
                    if (self->updaterEpoch != epoch)
                        return;
                    self->updaterRunning = false;
                    self->updaterCandidate.reset();
                    a.updater.phase = "Idle";
                    a.updater.message.clear();
                    a.updater.detail.clear();
                });
            } else {
                const std::string msg =
                    error.kind == ErrorKind::RateLimited ? kUpdaterRateLimitedMessage : kUpdaterOfflineMessage;
                self->postUI([self, epoch, msg](App& a) {
                    if (self->updaterEpoch != epoch)
                        return;
                    self->updaterRunning = false;
                    self->updaterCandidate.reset();
                    a.updater.phase = "Error";
                    a.updater.message = msg;
                    a.updater.detail.clear();
                });
            }
            return;
        }
        if (error.kind == ErrorKind::UnsupportedPlatform) {
            self->postUI([self, epoch](App& a) {
                if (self->updaterEpoch != epoch)
                    return;
                self->updaterRunning = false;
                self->updaterCandidate.reset();
                a.updater.phase = "ManualDownload";
                a.updater.version.clear();
                a.updater.notes.clear();
                a.updater.htmlUrl = kFallbackReleaseUrl;
                a.updater.message = kUpdaterUnsupportedReason;
                a.updater.detail = kUpdaterUnsupportedReason;
            });
            return;
        }
        if (isUpdaterVerificationError(error.kind)) {
            self->postUI([self, epoch](App& a) {
                if (self->updaterEpoch != epoch)
                    return;
                self->updaterRunning = false;
                self->updaterCandidate.reset();
                a.updater.phase = "Error";
                a.updater.message = kUpdaterVerifyFailedToast;
                a.updater.detail.clear();
                if (a.mode == AppMode::Unlocked)
                    a.addToast(ToastKind::Danger, kUpdaterVerifyFailedToast);
            });
            return;
        }
        const std::string msg = error.message;
        self->postUI([self, epoch, msg](App& a) {
            if (self->updaterEpoch != epoch)
                return;
            self->updaterRunning = false;
            self->updaterCandidate.reset();
            a.updater.phase = "Error";
            a.updater.message = msg;
            a.updater.detail.clear();
        });
    }).detach();
}

void LiveBackend::startUpdaterDownload(App& app) {
    using namespace cppterm::updater;
    if (!updaterEnabled || app.mode != AppMode::Unlocked)
        return;
    if (updaterRunning || app.updater.phase == "Checking" || app.updater.phase == "Downloading") {
        app.addToast(ToastKind::Info, "Another update operation is still running. Try again in a moment.");
        return;
    }
    if (app.updater.phase != "Available" || !updaterCandidate) {
        app.addToast(ToastKind::Info, "Check for updates again before downloading it.");
        return;
    }
    const Candidate candidate = *updaterCandidate;
    updaterCandidate.reset();
    updaterRunning = true;
    const int epoch = updaterEpoch;
    app.updater.phase = "Downloading";
    app.updater.version = candidate.version;
    app.updater.notes = candidate.notes;
    app.updater.htmlUrl = candidate.htmlUrl;
    app.updater.message.clear();
    app.updater.detail.clear();
    app.updater.stripDismissed = false;
    const std::string exe = currentExePathUtf8();
    const std::string statePath = paths.updaterStateFile;
    LiveBackend* self = this;
    std::thread([self, epoch, exe, statePath, candidate]() {
        runUpdaterDownloadWorker(self, epoch, exe, statePath, candidate, false);
    }).detach();
}

void LiveBackend::beginUpdaterRestart(App& app) {
    using namespace cppterm::updater;
    if (app.updater.phase != "Ready" || updaterRunning)
        return;
    app.updater.restartConfirm = false;
    app.updater.pendingSessions = 0;
    updaterRunning = true;
    const std::string exe = currentExePathUtf8();
    const std::string statePath = paths.updaterStateFile;
    const std::vector<std::string> args = currentProcessArgs();
    enterLocked(app, false, "");
    auto applied = applyStaged(exe, CURRENT_VERSION);
    if (applied.ok() && applied.value.kind == ApplyKind::Applied) {
        UpdateState state = loadState(statePath);
        state.stagedVersion.reset();
        state.failedVersion.reset();
        state.appliedVersion = applied.value.version;
        state.pendingVersion = applied.value.version;
        state.pendingLaunches = 0;
        saveState(statePath, state);
        Status restarted = restartInto(exe, args);
        if (restarted.ok()) {
            app.quitRequested = true;
            return;
        }
        const bool rolledBack = rollbackUnconfirmed(exe, statePath);
        const std::string error = restarted.error.message;
        std::string msg;
        if (rolledBack) {
            msg = "The update couldn't restart CppTerm (" + error +
                  "), so it was rolled back. CppTerm is still on the previous version.";
        } else if (isRegularFile(oldPath(exe))) {
            msg = "The update couldn't restart CppTerm (" + error + "), and the previous version is still at `" +
                  oldPath(exe) + "` and must be copied back over `" + exe + "` to restore CppTerm.";
        } else {
            msg = "The update was installed, but CppTerm couldn't restart itself (" + error +
                  "). Close and reopen CppTerm to finish.";
        }
        updaterRunning = false;
        app.updater.phase = "Error";
        app.updater.message = msg;
        app.updater.detail.clear();
        app.locked.error = msg;
        app.addToast(ToastKind::Danger, msg);
        return;
    }
    UpdateState state = loadState(statePath);
    if (state.stagedVersion)
        state.failedVersion = state.stagedVersion;
    saveState(statePath, state);
    std::string reason;
    if (applied.ok()) {
        reason = applied.value.kind == ApplyKind::Rejected ? applied.value.reason : "no staged update was found";
    } else {
        reason = applied.error.message;
    }
    const std::string msg = "The update couldn't be installed: " + reason;
    updaterRunning = false;
    app.updater.phase = "Error";
    app.updater.message = msg;
    app.updater.detail.clear();
    app.locked.error = msg;
    app.addToast(ToastKind::Danger, msg);
}
