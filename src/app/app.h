// Central application state and controller for CppTerm C++.
#pragma once
#include "app/state.h"
#include "ui/ui.h"
#include <memory>

struct LiveBackend;
class VtTerminal;

class App {
public:
    App();
    ~App();
    App(const App&) = delete;
    App& operator=(const App&) = delete;

    // ---- global state ----
    bool live = false;
    AppMode mode = AppMode::Onboarding;
    Overlay overlay = Overlay::None;
    MainView view = MainView::Terminal;
    bool sidebarCollapsed = false;
    SidebarFilter sidebarFilter;
    bool filesDock = false;
    bool systemDark = true;

    DemoData data;
    SettingsState settings;
    OnboardingState onboarding;
    LockedState locked;
    HostForm hostForm;
    KeychainState keychain;
    KnownState knownState;
    HostKeyState hostKey;
    SnippetState snippet;
    ForwardState fwd;
    ImportExportState ie;
    PaletteState palette;
    SftpState sftp;
    LiveUpdaterUi updater;
    LiveSecurityUi security;

    std::vector<Tab> tabs;
    int nextTabId = 1;
    std::optional<int> activeTab, splitTab;
    int focusPane = 0;
    std::optional<int> focusedTerminal;
    std::set<std::string> fwdRunning;
    std::vector<Toast> toasts;
    int nextToastId = 1;
    double now = 0.0;

    std::string overlayReturn = "search-trigger";
    std::string openMenu;  // which context menu / dropdown is open (optional)
    bool quitRequested = false;
    bool nativeDialogs = false;  // true in the GUI front-ends; headless tests keep deterministic file destinations

    // ---- live backend (nullptr in demo) ----
    std::unique_ptr<LiveBackend> backend;

    // ---- setup ----
    void initDemo();
    void applyScene(const std::string& scene);

    // ---- helpers ----
    bool resolvedDark() const;
    Palette colors() const { return Palette::make(resolvedDark()); }
    Host* hostById(const std::string& id);
    const Host* hostById(const std::string& id) const;
    Host* hostByLabel(const std::string& label);
    const Host* hostByLabel(const std::string& label) const;
    int hostIndex(const std::string& id) const;
    int keyIndex(const std::string& id) const;
    int knownIndex(const std::string& id) const;
    int snippetIndex(const std::string& id) const;
    int fwdIndex(const std::string& id) const;
    std::string hostLabel(const std::optional<std::string>& id) const;
    std::vector<Host*> hostsInGroup(const std::optional<std::string>& groupId);
    std::vector<Host*> filteredUngrouped();
    Tab* tabById(int id);
    const Tab* tabById(int id) const;
    Tab* activeTabPtr();
    const Tab* activeTabPtr() const;
    Tab* splitTabPtr();
    Tab* focusedTab();  // focused pane: split tab if focusPane==1 else active tab
    Tab* focusedTerminalTab();
    Tab* terminalTabByHost(const std::string& hostId);
    int rttFor(const Tab& tab) const;
    bool fwdIsRunning(const std::string& id) const { return fwdRunning.count(id) > 0; }
    int fwdActiveCount() const;
    std::string forwardRoute(const PortForward& f) const;
    static std::string forwardKindLabel(const std::string& kind);

    // ---- auth / vault (demo implemented in app.cpp; live in live.cpp) ----
    void submitOnboarding();
    void submitUnlock();
    void lockVault();
    void enterUnlocked();
    std::pair<int, std::string> passwordStrength() const;
    std::string busyLabel() const;
    bool canUnlockWithDevice() const;

    // ---- tabs (demo) ----
    Tab& connectHostDemo(const Host& host, bool immediate, bool asSplit = false, double now = 0.0);
    void openHost(const std::string& hostId);
    void connectQuickDemo(const std::string& input);
    void activateTab(int tabId, int pane = 0);
    void closeTab(int tabId, bool force = false);
    bool closeTabConfirmNeeded(const Tab& tab) const;

    // ---- overlay open/close ----
    void closeOverlay();
    void openHostEditor(std::optional<std::string> id, const std::string& ret = "search-trigger");
    void openKeychain(const std::string& ret = "tool-keys");
    void openKnownHosts(const std::string& ret = "tool-known-hosts");
    void openSnippets(std::optional<std::string> id = std::nullopt, const std::string& ret = "tool-snippets");
    void openForwarding(const std::string& ret = "tool-forwards");
    void openImportExport(IeTab tab, const std::string& ret = "tool-transfer");
    void openSettings(const std::string& ret = "tool-settings");
    void openPalette(const std::string& ret = "search-trigger");
    void openSplitMenu(const std::string& ret = "split-action");
    void openHostKeyPrompt(const std::string& hostId);

    // ---- toasts ----
    void addToast(ToastKind kind, const std::string& text);
    bool tick(double nowSec);  // returns true when a repaint is needed (live tasks/output, demo timers, toast expiry)

    // ---- events ----
    void paint(Ui& ui);
    void dispatch(const std::string& id);
    void onMouseDown(float x, float y);
    void onMouseUp(float x, float y);
    void onMouseMove(float x, float y);
    bool onWheel(float delta);
    bool onText(const std::string& utf8);
    bool onKey(int key, bool ctrl, bool shift, bool alt);
    bool onBackspace();
    bool onDelete();

    // ---- live integration hooks (implemented in live.cpp) ----
    void liveBoot();
    void liveTick();
    bool liveDispatch(const std::string& id);
    void livePaint(Ui& ui);
    void liveLock();
    void liveUnlockWithDevice();
    void liveCreateVault();
    bool liveOnKey(int key, bool ctrl, bool shift, bool alt);
    bool liveOnText(const std::string& utf8);
    void liveSendText(const std::string& utf8);
    void liveSelectHost(const std::string& hostId);
    void liveOpenFilesDock();
    void liveCloseSftp();

    // Demo-only helpers
    bool isDemo() const { return !live; }
    void resetSftpBlank();
};

// ---- paint entry points ----
void paintAuth(App& app, Ui& ui, const Palette& t, float w, float h);
void paintShell(App& app, Ui& ui, const Palette& t, float w, float h);
void paintTerminalSurface(App& app, Ui& ui, const Palette& t, Tab& tab, Rect area, bool focused, bool dark);
void paintOverlays(App& app, Ui& ui, const Palette& t, float w, float h);
void paintToasts(App& app, Ui& ui, const Palette& t, float w, float h);
void paintSplitMenu(App& app, Ui& ui, const Palette& t, float w, float h, float anchorX, float anchorY);

// Overlay paint functions (each file owns its dispatch too).
void paintHostEditor(App& app, Ui& ui, const Palette& t, float w, float h);
void paintHostKey(App& app, Ui& ui, const Palette& t, float w, float h);
void paintKeychain(App& app, Ui& ui, const Palette& t, float w, float h);
void paintKnownHosts(App& app, Ui& ui, const Palette& t, float w, float h);
void paintSnippets(App& app, Ui& ui, const Palette& t, float w, float h);
void paintForwarding(App& app, Ui& ui, const Palette& t, float w, float h);
void paintImportExport(App& app, Ui& ui, const Palette& t, float w, float h);
void paintSettings(App& app, Ui& ui, const Palette& t, float w, float h);
void paintPalette(App& app, Ui& ui, const Palette& t, float w, float h);

// SFTP / Files
void paintSftp(App& app, Ui& ui, const Palette& t, float x, float y, float w, float h);
void paintFilesDock(App& app, Ui& ui, const Palette& t, Rect rect);
bool filesDockSideBySide(const App& app, float width);

// Command handlers.
bool cmdAuth(App& app, const std::string& id);
bool cmdShell(App& app, const std::string& id);
bool cmdHostEditor(App& app, const std::string& id);
bool cmdHostKey(App& app, const std::string& id);
bool cmdKeychain(App& app, const std::string& id);
bool cmdKnownHosts(App& app, const std::string& id);
bool cmdSnippets(App& app, const std::string& id);
bool cmdForwarding(App& app, const std::string& id);
bool cmdImportExport(App& app, const std::string& id);
bool cmdSettings(App& app, const std::string& id);
bool cmdPalette(App& app, const std::string& id);
bool cmdSftp(App& app, const std::string& id);
bool cmdSplitMenu(App& app, const std::string& id);

// Live updater UI/commands (live.cpp).
void paintUpdateStrip(App& app, Ui& ui, const Palette& t, float w, Rect r);
void paintUpdateRestartConfirm(App& app, Ui& ui, const Palette& t, float w, float h);
int updaterSessionCount(const App& app);
std::string updaterRestartBlockedReason(const App& app);
