// Live backend: real vault + SSH/SFTP sessions + UI-thread task queue.
#pragma once
#include "app/state.h"
#include "core/updater.h"
#include "persistence/vault.h"
#include "core/ssh.h"
#include "core/vt.h"
#include <memory>
#include <optional>
#include <map>
#include <mutex>
#include <functional>
#include <deque>
#include <thread>
#include <atomic>

class App;

struct LivePane {
    int tabId = 0;
    std::string hostId;
    std::shared_ptr<cppterm::SshSession> ssh;
    std::unique_ptr<VtTerminal> vt;
    int cols = 120, rows = 34;
    bool attached = false;
    double connectedAt = 0.0;
};

class LiveBackend {
public:
    cppterm::AppPaths paths;
    cppterm::Vault vault;
    DemoData persisted;
    bool keychainAvailable = false;
    std::map<int, LivePane> panes;
    std::mutex uiMutex;
    std::deque<std::function<void(App&)>> uiTasks;

    // Pending TOFU prompt state.
    int pendingPromptTabId = -1;
    std::string pendingPromptHostId;
    std::string pendingPromptIdentityId;
    std::shared_ptr<cppterm::SshSession> pendingSsh;
    cppterm::SshAuth pendingAuth;
    cppterm::HostKeyInfo pendingKeyInfo;

    // SFTP live state.
    std::shared_ptr<cppterm::SshSession> sftpSsh;
    std::string sftpHostId;
    std::string sftpIdentityId;
    std::string sftpRemoteCwd;
    std::string sftpLocalCwd;
    // Cancellation flags for queued/active SFTP transfer jobs (UI-thread owned; shared with workers).
    std::map<int, std::shared_ptr<std::atomic<bool>>> sftpTransferCancels;

    std::map<std::string, std::unique_ptr<cppterm::LocalForwarder>> forwarders;

    // Updater: App::updater is owned by the UI thread; workers post results through postUI()
    // and stale results are discarded via updaterEpoch. updaterEnabled is set only by the GUI
    // main for normal interactive live launches (tests/headless modes stay offline).
    bool updaterEnabled = false;
    bool updaterRunning = false;
    int updaterEpoch = 0;
    std::optional<cppterm::updater::Candidate> updaterCandidate;
    std::string updaterSettingsSnapshot;
    std::string editorWorkspaceSnapshot;

    void postUI(std::function<void(App&)> fn) {
        std::lock_guard<std::mutex> lk(uiMutex);
        uiTasks.push_back(std::move(fn));
    }
    bool drainUI(App& app);

    LivePane* paneForTab(int tabId);
    VtSnapshot snapshotForTab(int tabId);

    // Credentials for a host identity (decrypted on demand; never stored in App/data).
    bool buildAuth(const Host& host, const HostIdentity& identity, cppterm::SshAuth& auth, std::string& err);

    // Live orchestration helpers (implemented in live.cpp).
    void connectHostAsync(App& app, const Host& host, const HostIdentity& identity, int tabId, bool isSplit);
    void attachPane(App& app, int tabId, const std::shared_ptr<cppterm::SshSession>& ssh, int cols, int rows);
    void closePane(int tabId);
    void closeAllPanes();
    bool ensureSftp(App& app, std::string* err);
    void closeSftp();
    void refreshLocalDir(const std::string& displayPath);
    void refreshRemoteDir(const std::string& remotePath);
    bool persistAfterDispatch(App& app);
    bool handleLiveCommand(App& app, const std::string& id);
    void saveSettingsFromApp(App& app);
    void loadSettingsIntoApp(App& app);
    void restoreWorkspace(App& app);
    void persistWorkspace(App& app);
    void afterEnterUnlocked(App& app);
    void enterLocked(App& app, bool explicitLock, const std::string& error = "");
    bool tick(App& app);  // true when UI-visible state changed (tasks, pane output, close)

    // Updater operations (called on the UI thread; checks/downloads run on worker threads).
    void startUpdaterCheck(App& app, bool autoCheck);
    void startUpdaterDownload(App& app);
    void beginUpdaterRestart(App& app);
};
