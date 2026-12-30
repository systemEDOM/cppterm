// Central application state and controller for CppTerm C++.
#pragma once
#include "app/state.h"
#include "ui/ui.h"
#include <memory>
#include <mutex>

struct LiveBackend;
class VtTerminal;

// Pointer gesture owned by the shell's divider handles (SFTP row drags live in SftpState::drag).
enum class ShellDrag { None, Sidebar, Dock };

// One file row as laid out by the last SFTP pane paint; used to resolve folder drop targets.
struct SftpDragRow {
    Rect rect;
    int index = -1;
    bool folder = false;
};

// Shared hand-off between the ~/.ssh scan worker thread and the UI thread.
struct KeyImportScanState {
    std::mutex mutex;
    bool done = false;
    std::vector<KeyImportCandidate> candidates;
    std::string error;
};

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
    TabMenuState tabMenu;
    SftpState sftp;
    std::shared_ptr<KeyImportScanState> keyImportScan;
    LiveUpdaterUi updater;
    LiveSecurityUi security;

    std::vector<Tab> tabs;
    int nextTabId = 1;
    std::optional<int> activeTab, splitTab;
    int focusPane = 0;
    std::optional<int> focusedTerminal;
    std::set<std::string> fwdRunning;
    std::set<std::string> expandedHosts;  // sidebar hosts showing their identity sub-rows
    std::vector<Toast> toasts;
    int nextToastId = 1;
    double now = 0.0;
    double lastActivityAt = 0.0;  // idle auto-lock timer base (same clock as now)

    // ---- resizable layout + pointer drag state ----
    float sidebarWidth = metrics::SIDEBAR_W;  // chosen sidebar width; collapse/expand preserves it
    float filesDockWidth = 0.0f;              // chosen Files dock width; 0 = automatic default until dragged
    ShellDrag shellDrag = ShellDrag::None;
    float dragStartX = 0.0f;       // pointer x when the resize press started
    float dragStartWidth = 0.0f;   // effective handle width when the resize press started
    float dragStoredWidth = 0.0f;  // stored width before the resize (restored when cancelled with Escape)
    float viewportW = 1280.0f;     // logical window size from the last paint (drives viewport clamps)
    float viewportH = 800.0f;
    Rect sftpPaneArea[2];  // last painted Local/Remote pane rects, indexed by Side
    bool sftpPaneAreaValid[2] = {false, false};
    std::vector<SftpDragRow> sftpRows[2];  // last painted file rows per pane (folder drop targets)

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
    // Finds the session for one host user (host id + case-insensitive trimmed username).
    Tab* terminalTabForIdentity(const std::string& hostId, const std::string& username);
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
    void setRememberDevice(bool enabled);

    // ---- tabs (demo) ----
    Tab& connectHostDemo(const Host& host, bool immediate, bool asSplit = false, double now = 0.0);
    void openHost(const std::string& hostId);  // default identity
    void openHostIdentity(const std::string& hostId, const std::string& identityId);
    void connectQuickDemo(const std::string& input);
    void activateTab(int tabId, int pane = 0);
    void closeTab(int tabId, bool force = false);
    void closeAllTabs();
    bool closeTabConfirmNeeded(const Tab& tab) const;
    void openTabMenu(int tabId, float x, float y);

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
    void touchActivity() { lastActivityAt = now; }

    // ---- layout sizing (logical px) ----
    float defaultDockWidth(float windowW) const;
    float effectiveSidebarWidth(float windowW) const;
    float effectiveDockWidth(float windowW, float mainW) const;
    float clampSidebarWidth(float requested, float windowW) const;
    float clampDockWidth(float requested, float mainW) const;
    float mainWidthFor(float windowW) const;

    // ---- events ----
    void paint(Ui& ui);
    void dispatch(const std::string& id);
    // hitId is the Ui hit under the press (empty when none); doubleClick is true for a double-click press.
    void onMouseDown(float x, float y, const std::string& hitId = "", bool doubleClick = false);
    // Right-click opens the tab context menu when the pointer is over a tab chip.
    bool onRightClick(float x, float y, const std::string& hitId);
    // Drains a finished background ~/.ssh scan into the keychain import form; true when updated.
    bool pollKeyImportScan();
    // Returns true when a drag consumed the gesture: the canvas suppresses the click dispatch.
    bool onMouseUp(float x, float y);
    void onMouseMove(float x, float y);
    // Escape / focus loss: aborts any in-progress resize or SFTP drag; true when one was active.
    bool cancelDrag();
    void updateSftpDragTarget();
    // External OS file drags: hover feedback on the Remote pane and upload dispatch.
    bool updateExternalSftpDrop(float x, float y);
    void clearExternalSftpDrop();
    bool dropExternalSftpFiles(float x, float y, const std::vector<std::string>& paths);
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
void paintTabMenu(App& app, Ui& ui, const Palette& t, float w, float h);

// SFTP / Files
void paintSftp(App& app, Ui& ui, const Palette& t, float x, float y, float w, float h);
void paintFilesDock(App& app, Ui& ui, const Palette& t, Rect rect);
bool filesDockSideBySide(const App& app, float width);
// Floating drag ghost for an in-progress SFTP row drag (painted above the shell, below toasts).
void paintSftpDragGhost(App& app, Ui& ui, const Palette& t, float w, float h);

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
