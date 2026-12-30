#include "app/app.h"
#include "app/live.h"
#include "core/text_util.h"
#include <algorithm>
#include <chrono>
#include <cstring>
#include <sodium.h>

// ------------------------- SftpState helpers -------------------------
std::string SftpState::joinPath(const std::vector<std::string>& parts, const std::string& sep) {
    std::string out;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i)
            out += sep;
        out += parts[i];
    }
    return out;
}

SftpState SftpState::blank() {
    return SftpState{};
}

SftpState SftpState::demo() {
    SftpState s;
    s.localPath = {"Users", "you", "Downloads"};
    s.remotePath = {"home", "deploy"};
    s.localDirs = ::localDirs();
    s.remoteDirs = ::remoteDirs();
    s.localSel = "prod-backup-2026-12-20.tar.gz";
    s.remoteSel = "deploy.sh";
    s.activeSide = Side::Remote;
    s.connected = true;
    int id1 = s.takeId();
    s.transfers.push_back(Transfer{id1, "cppterm-release-notes.md", TransferDir::Upload, Side::Remote, "/home/deploy",
                                   "/home/deploy",
                                   FileEntry{"cppterm-release-notes.md", FileKind::Markdown, 6246, "25 Dec 2026"}, 6246,
                                   6246.0, 2082.0, TransferStatus::Done, ""});
    int id2 = s.takeId();
    s.transfers.push_back(Transfer{id2, "backup-2026-12-24.tar.gz", TransferDir::Download, Side::Local,
                                   "/Users/you/Downloads", "Downloads",
                                   FileEntry{"backup-2026-12-24.tar.gz", FileKind::Archive, 212336640, "25 Dec 2026"},
                                   212336640, 131648716.8, 6200000.0, TransferStatus::Active, ""});
    return s;
}

const std::vector<FileEntry>* SftpState::localEntries() const {
    std::string key = "/" + joinPath(localPath, "/");
    auto it = localDirs.find(key);
    return it == localDirs.end() ? nullptr : &it->second;
}
const std::vector<FileEntry>* SftpState::remoteEntries() const {
    std::string key = "/" + joinPath(remotePath, "/");
    auto it = remoteDirs.find(key);
    return it == remoteDirs.end() ? nullptr : &it->second;
}

// ------------------------- App lifecycle -------------------------
App::App() = default;
App::~App() = default;

void App::initDemo() {
    live = false;
    backend.reset();
    now = 0.0;
    mode = AppMode::Unlocked;
    overlay = Overlay::None;
    view = MainView::Terminal;
    sidebarCollapsed = false;
    sidebarFilter = SidebarFilter{};
    filesDock = false;
    systemDark = true;
    data = DemoData::seed();
    settings = SettingsState{};
    onboarding = OnboardingState{};
    locked = LockedState{};
    hostForm = HostForm{};
    keychain = KeychainState{};
    knownState = KnownState{};
    hostKey = HostKeyState{};
    snippet = SnippetState{};
    fwd = ForwardState{};
    ie = ImportExportState{};
    palette = PaletteState{};
    tabMenu = TabMenuState{};
    keyImportScan.reset();
    sftp = SftpState::blank();
    updater = LiveUpdaterUi{};
    security = LiveSecurityUi{};
    tabs.clear();
    nextTabId = 1;
    activeTab.reset();
    splitTab.reset();
    focusPane = 0;
    focusedTerminal.reset();
    toasts.clear();
    nextToastId = 1;
    overlayReturn = "search-trigger";
    openMenu.clear();
    expandedHosts.clear();
    fwdRunning.clear();
    fwdRunning = {"f-grafana", "f-staging", "f-socks"};
    sidebarWidth = metrics::SIDEBAR_W;
    filesDockWidth = 0.0f;
    shellDrag = ShellDrag::None;
    sftpPaneAreaValid[0] = sftpPaneAreaValid[1] = false;
    sftpRows[0].clear();
    sftpRows[1].clear();
    if (const Host* h = data.hostByLabel("prod-web-01")) {
        connectHostDemo(*h, true, false, 0.0);
    }
}

void App::applyScene(const std::string& scene) {
    initDemo();
    if (scene == "onboarding") {
        mode = AppMode::Onboarding;
        overlay = Overlay::None;
        onboarding = OnboardingState{};
    } else if (scene == "onboarding-errors") {
        mode = AppMode::Onboarding;
        overlay = Overlay::None;
        onboarding = OnboardingState{};
        onboarding.password = "short";
        onboarding.confirm = "shorter";
        onboarding.pwError = "Use at least 10 characters for your master password.";
        onboarding.confirmError = "Passwords don't match.";
    } else if (scene == "locked") {
        mode = AppMode::Locked;
        overlay = Overlay::None;
        locked = LockedState{};
    } else if (scene == "locked-error") {
        mode = AppMode::Locked;
        overlay = Overlay::None;
        locked = LockedState{};
        locked.password = "wrong-guess";
        locked.error = "That password doesn't match this vault. Check it and try again.";
    } else if (scene == "empty-session") {
        tabs.clear();
        activeTab.reset();
        splitTab.reset();
        focusPane = 0;
        focusedTerminal.reset();
        view = MainView::Terminal;
    } else if (scene == "empty-hosts") {
        tabs.clear();
        activeTab.reset();
        splitTab.reset();
        focusPane = 0;
        focusedTerminal.reset();
        data.hosts.clear();
        data.forwards.clear();
        data.known_hosts.clear();
        fwdRunning.clear();
        sidebarFilter = SidebarFilter{};
    } else if (scene == "split") {
        if (const Host* h = data.hostByLabel("prod-db-primary")) {
            int first = activeTab.value_or(-1);
            Tab& second = connectHostDemo(*h, true, true, 0.0);
            activeTab = first;
            splitTab = second.id;
            focusPane = 1;
            focusedTerminal = second.id;
            view = MainView::Terminal;
        }
    } else if (scene == "sftp") {
        view = MainView::Sftp;
        sftp = SftpState::demo();
        filesDock = false;
    } else if (scene == "sftp-empty") {
        view = MainView::Sftp;
        sftp = SftpState::demo();
        filesDock = false;
        sftp.activeSide = Side::Remote;
        sftp.remotePath = {"home", "deploy", "tmp"};
        sftp.remoteSel.reset();
    } else if (scene == "host-editor") {
        const Host* h = data.hostByLabel("prod-web-01");
        openHostEditor(h ? std::optional<std::string>(h->id) : std::nullopt, "new-host");
    } else if (scene == "host-editor-new") {
        openHostEditor(std::nullopt, "new-host");
    } else if (scene == "host-editor-errors") {
        openHostEditor(std::nullopt, "new-host");
        hostForm.errors = HostErrors{"Give this host a label.", "Enter a hostname or IP address.", ""};
        if (hostForm.identities.empty())
            hostForm.identities.push_back(HostIdentityDraft{});
        hostForm.selectedIdentity = std::clamp(hostForm.selectedIdentity, 0, (int)hostForm.identities.size() - 1);
        hostForm.identities[(size_t)hostForm.selectedIdentity].usernameError = "Enter the SSH username.";
    } else if (scene == "keychain") {
        openKeychain("tool-keys");
    } else if (scene == "keychain-generate") {
        openKeychain("tool-keys");
        keychain.form = KeyForm::Generate;
        keychain.name = "release-signing";
    } else if (scene == "keychain-import") {
        openKeychain("tool-keys");
        keychain.form = KeyForm::Import;
        keychain.name = "work-laptop";
    } else if (scene == "known-host") {
        openKnownHosts("tool-known-hosts");
    } else if (scene == "known-host-confirm") {
        openKnownHosts("tool-known-hosts");
        if (!data.known_hosts.empty())
            knownState.del = data.known_hosts.front().id;
    } else if (scene == "host-key") {
        if (const Host* h = data.hostByLabel("metrics-01")) {
            auto pk = data.presentedKey(h->label, h->hostname, h->port);
            hostKey = HostKeyState{};
            hostKey.active = true;
            hostKey.hostId = h->id;
            hostKey.hostLabel = h->label;
            const HostIdentity* ident = h->defaultIdentity();
            hostKey.target = hostTargetFull(h->hostname, h->port, ident ? ident->username : "");
            hostKey.keyType = pk.key_type;
            hostKey.fingerprint = pk.fingerprint;
            hostKey.mismatch = false;
            overlay = Overlay::HostKey;
        }
    } else if (scene == "host-key-mismatch") {
        if (const Host* h = data.hostByLabel("ci-runner-03")) {
            auto pk = data.presentedKey(h->label, h->hostname, h->port);
            const KnownHost* kh = data.knownFor(h->hostname, h->port);
            hostKey = HostKeyState{};
            hostKey.active = true;
            hostKey.hostId = h->id;
            hostKey.hostLabel = h->label;
            const HostIdentity* ident = h->defaultIdentity();
            hostKey.target = hostTargetFull(h->hostname, h->port, ident ? ident->username : "");
            hostKey.keyType = pk.key_type;
            hostKey.fingerprint = pk.fingerprint;
            hostKey.mismatch = true;
            if (kh) {
                hostKey.trustedFp = kh->fingerprint_sha256;
                hostKey.trustedType = kh->key_type;
            }
            overlay = Overlay::HostKey;
        }
    } else if (scene == "snippets") {
        openSnippets(data.snippets.empty() ? std::nullopt : std::optional<std::string>(data.snippets.front().id),
                     "tool-snippets");
    } else if (scene == "forwarding") {
        openForwarding("tool-forwards");
        fwd.formOpen = false;
    } else if (scene == "forwarding-new") {
        openForwarding("tool-forwards");
        fwd.formOpen = true;
        fwd.editingId.reset();
        if (!data.hosts.empty())
            fwd.hostId = data.hosts.front().id;
        fwd.name = "Prometheus";
        fwd.bindPort = "9090";
        fwd.targetHost = "10.24.30.5";
        fwd.targetPort = "9090";
    } else if (scene == "import") {
        openImportExport(IeTab::Export, "tool-transfer");
    } else if (scene == "import-file") {
        openImportExport(IeTab::Import, "tool-transfer");
    } else if (scene == "import-preview") {
        openImportExport(IeTab::Import, "tool-transfer");
        ie.importPw = "demo";
        ie.importStage = ImportStage::Preview;
        ie.importConflictKeep = false;
        ie.importError.clear();
        ie.importDone.reset();
    } else if (scene == "import-done") {
        openImportExport(IeTab::Import, "tool-transfer");
        ie.importPw = "demo";
        ie.importStage = ImportStage::Preview;
        ie.importConflictKeep = true;
        ImportReport r;
        r.hostsAdded = 3;
        r.hostsReplaced = 1;
        r.keysAdded = 2;
        r.knownAdded = 2;
        r.knownConflictSkipped = true;
        r.snippetsAdded = 1;
        r.snippetsReplaced = 1;
        r.forwardsAdded = 1;
        r.skipped = 4;
        ie.importDone = r;
    } else if (scene == "export-ready") {
        openImportExport(IeTab::Export, "tool-transfer");
        ie.exportPw = "correct-horse-battery";
        ie.exportPw2 = "correct-horse-battery";
        ie.exportDone = true;
    } else if (scene == "export-plain") {
        openImportExport(IeTab::Export, "tool-transfer");
        ie.exportPlain = true;
        ie.exportAck = false;
    } else if (scene == "settings") {
        settings.theme = ThemePref::System;
        openSettings("tool-settings");
    } else if (scene == "palette") {
        openPalette("search-trigger");
    } else if (scene == "palette-connect") {
        openPalette("search-trigger");
        palette.query = "deploy@10.24.8.11";
        palette.selected = 0;
    } else if (scene == "light") {
        settings.theme = ThemePref::Light;
    }
}

// ------------------------- helpers -------------------------
bool App::resolvedDark() const {
    switch (settings.theme) {
        case ThemePref::Dark:
            return true;
        case ThemePref::Light:
            return false;
        case ThemePref::System:
            return systemDark;
    }
    return true;
}

Host* App::hostById(const std::string& id) {
    return data.hostById(id);
}
const Host* App::hostById(const std::string& id) const {
    return data.hostById(id);
}
Host* App::hostByLabel(const std::string& label) {
    for (auto& h : data.hosts)
        if (h.label == label)
            return &h;
    return nullptr;
}
const Host* App::hostByLabel(const std::string& label) const {
    for (auto& h : data.hosts)
        if (h.label == label)
            return &h;
    return nullptr;
}
int App::hostIndex(const std::string& id) const {
    for (size_t i = 0; i < data.hosts.size(); ++i)
        if (data.hosts[i].id == id)
            return (int)i;
    return -1;
}
int App::keyIndex(const std::string& id) const {
    for (size_t i = 0; i < data.keys.size(); ++i)
        if (data.keys[i].id == id)
            return (int)i;
    return -1;
}
int App::knownIndex(const std::string& id) const {
    for (size_t i = 0; i < data.known_hosts.size(); ++i)
        if (data.known_hosts[i].id == id)
            return (int)i;
    return -1;
}
int App::snippetIndex(const std::string& id) const {
    for (size_t i = 0; i < data.snippets.size(); ++i)
        if (data.snippets[i].id == id)
            return (int)i;
    return -1;
}
int App::fwdIndex(const std::string& id) const {
    for (size_t i = 0; i < data.forwards.size(); ++i)
        if (data.forwards[i].id == id)
            return (int)i;
    return -1;
}
std::string App::hostLabel(const std::optional<std::string>& id) const {
    if (!id)
        return "";
    auto* h = data.hostById(*id);
    return h ? h->label : "";
}

Tab* App::tabById(int id) {
    for (auto& t : tabs)
        if (t.id == id)
            return &t;
    return nullptr;
}
const Tab* App::tabById(int id) const {
    for (auto& t : tabs)
        if (t.id == id)
            return &t;
    return nullptr;
}
Tab* App::activeTabPtr() {
    return activeTab ? tabById(*activeTab) : nullptr;
}
const Tab* App::activeTabPtr() const {
    return activeTab ? tabById(*activeTab) : nullptr;
}
Tab* App::splitTabPtr() {
    return splitTab ? tabById(*splitTab) : nullptr;
}
Tab* App::focusedTab() {
    if (focusPane == 1) {
        if (auto* s = splitTabPtr())
            return s;
    }
    return activeTabPtr();
}
Tab* App::focusedTerminalTab() {
    if (focusedTerminal) {
        if (auto* t = tabById(*focusedTerminal))
            return t;
    }
    return focusedTab();
}
Tab* App::terminalTabForIdentity(const std::string& hostId, const std::string& username) {
    std::string want = cppterm::lowerAscii(cppterm::trim(username));
    for (auto& t : tabs) {
        if (!t.profile.host_id || *t.profile.host_id != hostId)
            continue;
        if (cppterm::lowerAscii(cppterm::trim(t.profile.username)) == want)
            return &t;
    }
    return nullptr;
}
int App::rttFor(const Tab& tab) const {
    int sum = 0;
    for (unsigned char c : tab.profile.label)
        sum += c;
    return 11 + sum % 14;
}
int App::fwdActiveCount() const {
    int n = 0;
    for (auto& f : data.forwards)
        if (fwdRunning.count(f.id))
            ++n;
    return n;
}
std::string App::forwardRoute(const PortForward& f) const {
    std::string left = f.bind_host + ":" + std::to_string(f.bind_port);
    if (f.kind == "dynamic")
        return left + "  →  SOCKS5";
    return left + "  →  " + (f.target_host ? *f.target_host : "") + ":" + std::to_string(f.target_port.value_or(0));
}
std::string App::forwardKindLabel(const std::string& kind) {
    if (kind == "local")
        return "Local (-L)";
    if (kind == "remote")
        return "Remote (-R)";
    return "Dynamic (-D)";
}

// ------------------------- auth -------------------------
std::pair<int, std::string> App::passwordStrength() const {
    const std::string& pw = mode == AppMode::Onboarding ? onboarding.password : locked.password;
    if (pw.empty())
        return {0, "Use at least 10 characters"};
    size_t len = 0;
    for (unsigned char c : pw)
        if ((c & 0xC0) != 0x80)
            ++len;
    if (len < 10)
        return {0, "Too short"};
    if (len < 12)
        return {1, "Fair"};
    bool lower = false, upper = false, digit = false, other = false;
    for (unsigned char c : pw) {
        if (std::isdigit(c))
            digit = true;
        else if (std::islower(c))
            lower = true;
        else if (std::isupper(c))
            upper = true;
        else
            other = true;
    }
    int classes = (lower ? 1 : 0) + (upper ? 1 : 0) + (digit ? 1 : 0) + (other ? 1 : 0);
    if (classes >= 3)
        return {3, "Strong"};
    return {2, "Good"};
}

std::string App::busyLabel() const {
    if (live) {
        if (backend)
            return "";  // live jobs add their own labels in live.cpp
    }
    return "";
}
bool App::canUnlockWithDevice() const {
    return live && backend && backend->keychainAvailable;
}

void App::submitOnboarding() {
    if (live) {
        liveCreateVault();
        return;
    }
    bool bad = false;
    onboarding.pwError.clear();
    onboarding.confirmError.clear();
    size_t n = 0;
    for (unsigned char c : onboarding.password)
        if ((c & 0xC0) != 0x80)
            ++n;
    if (n < 10) {
        onboarding.pwError = "Use at least 10 characters for your master password.";
        bad = true;
    }
    if (onboarding.password != onboarding.confirm) {
        onboarding.confirmError = "Passwords don't match.";
        bad = true;
    }
    if (bad)
        return;
    onboarding = OnboardingState{};
    enterUnlocked();
    addToast(ToastKind::Success, "Local vault created — welcome to CppTerm");
}

void App::submitUnlock() {
    if (live) {
        if (backend)
            liveDispatch("locked-unlock");
        return;
    }
    if (locked.password.empty()) {
        locked.error = "Enter your master password.";
        return;
    }
    if (locked.password != DEMO_PASSWORD) {
        locked.error = "That password doesn't match this vault. Check it and try again.";
        return;
    }
    locked = LockedState{};
    enterUnlocked();
}

void App::enterUnlocked() {
    if (live) {
        if (backend)
            liveDispatch("locked-unlock");
        return;
    }
    mode = AppMode::Unlocked;
    overlay = Overlay::None;
    view = MainView::Terminal;
    if (tabs.empty()) {
        if (const Host* h = data.hostByLabel("prod-web-01"))
            connectHostDemo(*h, true);
    }
}

void App::lockVault() {
    cancelDrag();
    if (live) {
        liveLock();
        return;
    }
    overlay = Overlay::None;
    mode = AppMode::Locked;
    locked = LockedState{};
    onboarding = OnboardingState{};
    if (settings.lockDisconnects) {
        tabs.clear();
        activeTab.reset();
        splitTab.reset();
        focusedTerminal.reset();
        focusPane = 0;
        view = MainView::Terminal;
        filesDock = false;
    }
}

// ------------------------- tabs (demo) -------------------------
Tab& App::connectHostDemo(const Host& host, bool immediate, bool asSplit, double nowArg) {
    const HostIdentity* ident = host.defaultIdentity();
    std::string username = ident ? ident->username : "deploy";
    SessionProfile profile = SessionProfile::make(host.id, host.label, host.hostname, host.port, username,
                                                  ident ? std::optional<std::string>(ident->id) : std::nullopt);
    int id = nextTabId++;
    tabs.push_back(Tab::make(id, profile, nowArg, immediate));
    Tab& t = tabs.back();
    if (asSplit)
        splitTab = id;
    else
        activeTab = id;
    focusedTerminal = id;
    return t;
}

void App::activateTab(int tabId, int pane) {
    if (!tabById(tabId))
        return;
    if (splitTab && *splitTab == tabId) {
        focusPane = 1;
    } else {
        activeTab = tabId;
        focusPane = pane == 1 && splitTab ? 1 : 0;
    }
    focusedTerminal = tabId;
}

bool App::closeTabConfirmNeeded(const Tab& tab) const {
    return tab.status == ConnStatus::Connected || tab.status == ConnStatus::Connecting ||
           tab.status == ConnStatus::WaitingHostKey;
}

void App::closeTab(int tabId, bool force) {
    (void)force;
    auto it = std::find_if(tabs.begin(), tabs.end(), [&](const Tab& t) { return t.id == tabId; });
    if (it == tabs.end())
        return;
    if (live && backend)
        backend->closePane(tabId);
    tabs.erase(it);
    if (splitTab && *splitTab == tabId)
        splitTab.reset();
    if (activeTab && *activeTab == tabId) {
        if (splitTab) {
            activeTab = splitTab;
            splitTab.reset();
        } else if (!tabs.empty())
            activeTab = tabs.back().id;
        else
            activeTab.reset();
    }
    if (focusedTerminal && *focusedTerminal == tabId)
        focusedTerminal = activeTab;
    focusPane = 0;
    if (tabs.empty()) {
        activeTab.reset();
        splitTab.reset();
        focusedTerminal.reset();
        filesDock = false;
    }
    if (splitTab && activeTab && *splitTab == *activeTab)
        splitTab.reset();
}

void App::closeAllTabs() {
    std::vector<int> ids;
    ids.reserve(tabs.size());
    for (auto& tb : tabs)
        ids.push_back(tb.id);
    for (int id : ids)
        closeTab(id, true);
    if (tabs.empty()) {
        activeTab.reset();
        splitTab.reset();
        focusedTerminal.reset();
        focusPane = 0;
        filesDock = false;
        view = MainView::Terminal;
    }
}

void App::openHost(const std::string& hostId) {
    if (live) {
        liveDispatch("host-row:" + hostId);
        return;
    }
    openHostIdentity(hostId, "");
}

void App::openHostIdentity(const std::string& hostId, const std::string& identityId) {
    if (live) {
        liveDispatch("host-identity:" + hostId + ":" + identityId);
        return;
    }
    Host* h = hostById(hostId);
    if (!h)
        return;
    const HostIdentity* ident = identityId.empty() ? nullptr : h->identityById(identityId);
    if (!ident)
        ident = h->defaultIdentity();
    if (!ident)
        return;
    // One session per host user: reuse the existing tab for the same username.
    if (Tab* existing = terminalTabForIdentity(hostId, ident->username)) {
        activateTab(existing->id);
        overlay = Overlay::None;
        return;
    }
    const KnownHost* kh = data.knownFor(h->hostname, h->port);
    auto pk = data.presentedKey(h->label, h->hostname, h->port);
    bool mismatch = false;
    for (auto& m : data.mismatch_hosts)
        if (m == h->label)
            mismatch = true;
    if (!kh || mismatch) {
        hostKey = HostKeyState{};
        hostKey.active = true;
        hostKey.hostId = h->id;
        hostKey.hostLabel = h->label;
        hostKey.target = hostTargetFull(h->hostname, h->port, ident->username);
        hostKey.keyType = pk.key_type;
        hostKey.fingerprint = pk.fingerprint;
        hostKey.mismatch = mismatch;
        if (mismatch && kh) {
            hostKey.trustedFp = kh->fingerprint_sha256;
            hostKey.trustedType = kh->key_type;
        }
        overlay = Overlay::HostKey;
        return;
    }
    SessionProfile profile = SessionProfile::make(h->id, h->label, h->hostname, h->port, ident->username, ident->id);
    int id = nextTabId++;
    tabs.push_back(Tab::make(id, profile, now, true));
    activeTab = id;
    focusedTerminal = id;
    focusPane = 0;
    overlay = Overlay::None;
}

void App::connectQuickDemo(const std::string& input) {
    if (live) {
        liveDispatch("quick-connect:" + input);
        return;
    }
    // parse user@host[:port]
    std::string s = input;
    size_t at = s.find('@');
    std::string user = at == std::string::npos ? "deploy" : s.substr(0, at);
    std::string hp = at == std::string::npos ? s : s.substr(at + 1);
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
    if (user.empty())
        user = "deploy";
    if (hp.empty())
        return;
    std::string natural = hostNaturalKey(hp, port);
    for (auto& h : data.hosts) {
        if (hostNaturalKey(h.hostname, h.port) != natural)
            continue;
        HostIdentity* ident = h.identityByUsername(user);
        if (!ident) {
            int64_t stamp = nowMillis();
            HostIdentity added;
            added.id = newUuid();
            added.host_id = h.id;
            added.username = user;
            added.auth_method = "password";
            added.key_id = std::nullopt;
            added.is_default = false;
            added.created_at = stamp;
            added.updated_at = stamp;
            h.identities.push_back(added);
            ident = &h.identities.back();
        }
        std::string hostId = h.id, identId = ident->id;
        openHostIdentity(hostId, identId);
        return;
    }
    // ephemeral demo tab
    SessionProfile profile = SessionProfile::make(std::nullopt, hp, hp, port, user);
    int id = nextTabId++;
    tabs.push_back(Tab::make(id, profile, now, true));
    activeTab = id;
    focusedTerminal = id;
    focusPane = 0;
    overlay = Overlay::None;
}

// ------------------------- overlays -------------------------
void App::closeOverlay() {
    Overlay was = overlay;
    overlay = Overlay::None;
    if (was == Overlay::TabMenu)
        tabMenu = TabMenuState{};
    if (was == Overlay::Keychain) {
        keychain.scanning = false;
        keyImportScan.reset();
    }
    if (was == Overlay::Keychain && keychain.returnToEditor) {
        keychain.returnToEditor = false;
        overlay = Overlay::HostEditor;
    }
    if (was == Overlay::HostEditor) {
        hostForm = HostForm{};  // also wipes any draft passwords typed into the sheet
    }
    if (was == Overlay::ImportExport) {
        ie.exportPw.clear();
        ie.exportPw2.clear();
        ie.importPw.clear();
    }
    if (was == Overlay::Palette)
        palette.query.clear();
    if (live && backend && mode == AppMode::Unlocked)
        backend->persistAfterDispatch(*this);
}

void App::openHostEditor(std::optional<std::string> id, const std::string& ret) {
    hostForm = HostForm{};
    overlay = Overlay::HostEditor;
    overlayReturn = ret;
    if (id) {
        const Host* h = hostById(*id);
        if (!h) {
            overlay = Overlay::None;
            return;
        }
        hostForm.editing = *id;
        hostForm.label = h->label;
        hostForm.hostname = h->hostname;
        hostForm.port = std::to_string(h->port);
        hostForm.groupId = h->group_id;
        hostForm.favorite = h->favorite;
        hostForm.notes = h->notes;
        for (size_t i = 0; i < h->tags.size(); ++i) {
            if (i)
                hostForm.tags += ", ";
            hostForm.tags += h->tags[i];
        }
        for (const auto& ident : h->identities) {
            HostIdentityDraft d;
            d.id = ident.id;
            d.username = ident.username;
            d.auth = ident.auth_method;
            d.keyId = ident.key_id;
            d.isDefault = ident.is_default;
            d.hasSavedPassword = !ident.password_sealed.empty();
            if (d.auth == "key" && (!d.keyId || keyIndex(*d.keyId) < 0) && !data.keys.empty())
                d.keyId = data.keys.front().id;
            hostForm.identities.push_back(std::move(d));
        }
        if (hostForm.identities.empty()) {
            HostIdentityDraft d;
            d.auth = "password";
            d.isDefault = true;
            hostForm.identities.push_back(std::move(d));
        }
        // Keep exactly one default identity (first flagged, otherwise the first draft).
        int def = -1;
        for (size_t i = 0; i < hostForm.identities.size(); ++i) {
            if (hostForm.identities[i].isDefault) {
                def = (int)i;
                break;
            }
        }
        if (def < 0)
            def = 0;
        for (size_t i = 0; i < hostForm.identities.size(); ++i)
            hostForm.identities[i].isDefault = ((int)i == def);
        hostForm.selectedIdentity = def;
    } else {
        HostIdentityDraft d;
        d.auth = "password";
        d.isDefault = true;
        hostForm.identities.push_back(std::move(d));
        hostForm.selectedIdentity = 0;
    }
}

void App::openKeychain(const std::string& ret) {
    keychain = KeychainState{};
    keyImportScan.reset();
    overlay = Overlay::Keychain;
    overlayReturn = ret;
    if (!data.keys.empty())
        keychain.selected = data.keys.front().id;
}

void App::openKnownHosts(const std::string& ret) {
    knownState = KnownState{};
    overlay = Overlay::KnownHosts;
    overlayReturn = ret;
}

void App::openSnippets(std::optional<std::string> id, const std::string& ret) {
    snippet = SnippetState{};
    overlay = Overlay::Snippets;
    overlayReturn = ret;
    if (id) {
        const Snippet* sn = nullptr;
        for (auto& x : data.snippets)
            if (x.id == *id)
                sn = &x;
        if (sn) {
            snippet.editingId = sn->id;
            snippet.name = sn->name;
            snippet.command = sn->command;
            snippet.description = sn->description;
        }
    }
}

void App::openForwarding(const std::string& ret) {
    fwd = ForwardState{};
    overlay = Overlay::Forwarding;
    overlayReturn = ret;
}

void App::openImportExport(IeTab tab, const std::string& ret) {
    ie = ImportExportState{};
    ie.tab = tab;
    overlay = Overlay::ImportExport;
    overlayReturn = ret;
}

void App::openSettings(const std::string& ret) {
    overlay = Overlay::Settings;
    overlayReturn = ret;
}

void App::openPalette(const std::string& ret) {
    palette = PaletteState{};
    overlay = Overlay::Palette;
    overlayReturn = ret;
}

void App::openSplitMenu(const std::string& ret) {
    overlay = Overlay::SplitMenu;
    overlayReturn = ret;
}

void App::openTabMenu(int tabId, float x, float y) {
    if (!tabById(tabId))
        return;
    tabMenu.tabId = tabId;
    tabMenu.x = x;
    tabMenu.y = y;
    overlay = Overlay::TabMenu;
}

void App::openHostKeyPrompt(const std::string& hostId) {
    Host* h = hostById(hostId);
    if (!h)
        return;
    auto pk = data.presentedKey(h->label, h->hostname, h->port);
    hostKey = HostKeyState{};
    hostKey.active = true;
    hostKey.hostId = h->id;
    hostKey.hostLabel = h->label;
    const HostIdentity* ident = h->defaultIdentity();
    hostKey.target = hostTargetFull(h->hostname, h->port, ident ? ident->username : "");
    hostKey.keyType = pk.key_type;
    hostKey.fingerprint = pk.fingerprint;
    overlay = Overlay::HostKey;
}

// ------------------------- toasts -------------------------
void App::addToast(ToastKind kind, const std::string& text) {
    if (toasts.size() >= 4)
        toasts.erase(toasts.begin());
    toasts.push_back(Toast{nextToastId++, kind, text, now + 3.6});
}

bool App::tick(double nowSec) {
    now = nowSec;
    bool changed = pollKeyImportScan();
    if (live) {
        if (backend && backend->tick(*this))
            changed = true;
    } else {
        for (auto& t : tabs) {
            if (t.status == ConnStatus::Connecting && t.connectAt > 0 && now >= t.connectAt) {
                t.finishConnecting();
                changed = true;
            }
        }
        // Advance active demo transfers only while the transfer queue can actually be seen.
        bool transfersVisible = (view == MainView::Sftp || filesDock);
        if (transfersVisible) {
            for (auto& tr : sftp.transfers) {
                if (tr.status == TransferStatus::Active && tr.total > 0) {
                    tr.done = std::min<double>(tr.total, tr.done + tr.speed * 0.016);
                    if (tr.done >= tr.total)
                        tr.status = TransferStatus::Done;
                    changed = true;
                }
            }
        }
    }
    for (auto it = toasts.begin(); it != toasts.end();) {
        if (it->expiresAt <= now) {
            it = toasts.erase(it);
            changed = true;
        } else
            ++it;
    }
    return changed;
}

// ------------------------- event entry points -------------------------
// Pointer handlers (onMouseDown / onMouseMove / onMouseUp / cancelDrag) live in actions.cpp.
void App::paint(Ui& ui) {
    // Drop targets are only valid for the frame that painted them (a closed SFTP pane must never
    // accept drops using stale geometry).
    sftpPaneAreaValid[0] = sftpPaneAreaValid[1] = false;
    sftpRows[0].clear();
    sftpRows[1].clear();
    // window logical size passed via ui.g dimensions / scale
    float w = (float)ui.g->pixelWidth() / ui.g->scale();
    float h = (float)ui.g->pixelHeight() / ui.g->scale();
    viewportW = w;
    viewportH = h;
    Palette t = colors();
    if (mode == AppMode::Onboarding || mode == AppMode::Locked) {
        paintAuth(*this, ui, t, w, h);
    } else {
        paintShell(*this, ui, t, w, h);
        if (overlay != Overlay::None)
            paintOverlays(*this, ui, t, w, h);
        if (updater.restartConfirm)
            paintUpdateRestartConfirm(*this, ui, t, w, h);
    }
    paintToasts(*this, ui, t, w, h);
}

// ------------------------- dispatch -------------------------
void App::dispatch(const std::string& id) {
    if (id.empty())
        return;
    if (live) {
        if (liveDispatch(id)) {
            if (backend && mode == AppMode::Unlocked)
                backend->persistAfterDispatch(*this);
            return;
        }
    }
    if (id == "overlay:close" || id == "overlay:scrim") {
        closeOverlay();
        return;
    }
    bool handled = false;
    // Overlay-specific handlers first.
    if (cmdHostEditor(*this, id))
        handled = true;
    else if (cmdHostKey(*this, id))
        handled = true;
    else if (cmdKeychain(*this, id))
        handled = true;
    else if (cmdKnownHosts(*this, id))
        handled = true;
    else if (cmdSnippets(*this, id))
        handled = true;
    else if (cmdForwarding(*this, id))
        handled = true;
    else if (cmdImportExport(*this, id))
        handled = true;
    else if (cmdSettings(*this, id))
        handled = true;
    else if (cmdPalette(*this, id))
        handled = true;
    else if (cmdSftp(*this, id))
        handled = true;
    else if (cmdSplitMenu(*this, id))
        handled = true;
    else if (cmdAuth(*this, id))
        handled = true;
    if (!handled)
        cmdShell(*this, id);
    if (live && backend && mode == AppMode::Unlocked)
        backend->persistAfterDispatch(*this);
}
