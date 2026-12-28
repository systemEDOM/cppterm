// UI + domain state for the CppTerm C++ application.
#pragma once
#include "models/model.h"
#include "models/demo_terminal.h"
#include "platform/theme.h"
#include <set>
#include <optional>
#include <map>
#include <string>
#include <vector>

constexpr const char* DEMO_PASSWORD = "demo";
#ifndef CPPTERM_VERSION
#define CPPTERM_VERSION "0.2.2"
#endif
constexpr const char* CURRENT_VERSION = CPPTERM_VERSION;
constexpr float FILES_DOCK_MIN_W = 1100.0f;

enum class AppMode { Onboarding, Locked, Unlocked };
enum class ThemePref { Dark, Light, System };
enum class MainView { Terminal, Sftp };
enum class Overlay {
    None,
    HostEditor,
    Keychain,
    KnownHosts,
    HostKey,
    Snippets,
    Forwarding,
    ImportExport,
    Settings,
    Palette,
    SplitMenu
};
enum class ToastKind { Success, Info, Danger };

struct Toast {
    int id = 0;
    ToastKind kind = ToastKind::Info;
    std::string text;
    double expiresAt = 0.0;
};

struct SettingsState {
    ThemePref theme = ThemePref::Dark;
    float termPx = 13.0f;
    int scrollback = 10000;
    int autoLockMin = 15;
    bool lockDisconnects = true;
    bool reduceMotion = false;
    bool confirmSnippetRun = true;
    bool startSftpAtHome = true;
    bool restoreWorkspace = true;
    bool checkUpdatesOnStartup = true;
    bool autoDownloadUpdates = true;
};

struct OnboardingState {
    std::string password, confirm;
    bool remember = true;
    bool show = false;
    std::string pwError, confirmError;
};

struct LockedState {
    std::string password;
    std::string error;
    bool show = false;
};

struct HostErrors {
    std::string label, hostname, port, username, key;
    bool any() const {
        return !label.empty() || !hostname.empty() || !port.empty() || !username.empty() || !key.empty();
    }
};

struct HostForm {
    std::optional<std::string> editing;
    std::string label, hostname, port = "22", username, password, tags, notes;
    std::string auth = "password";
    std::optional<std::string> keyId, groupId;
    std::string newGroup, groupError;
    bool favorite = false;
    bool showPassword = false;
    HostErrors errors;
    bool confirmDelete = false;
    std::string actionError;
};

enum class KeyForm { None, Generate, Import };

struct KeychainState {
    std::optional<std::string> selected;
    KeyForm form = KeyForm::None;
    std::string name, passphrase, keyText;
    int importType = 0;
    std::string nameError, actionError;
    bool confirmRemove = false;
    bool returnToEditor = false;
};

struct KnownState {
    std::optional<std::string> del;
};

struct HostKeyState {
    bool active = false;
    std::optional<std::string> hostId;
    std::string hostLabel, target, keyType, fingerprint;
    std::optional<std::string> trustedFp, trustedType;
    bool mismatch = false;
    bool ack = false;
};

struct SnippetState {
    std::optional<std::string> editingId;
    std::string name, command, description;
    std::string error, actionError;
    bool confirmDelete = false;
    bool runConfirm = false;
};

struct FwdErrors {
    std::string name, bindHost, bindPort, targetHost, targetPort, host;
    bool any() const {
        return !name.empty() || !bindHost.empty() || !bindPort.empty() || !targetHost.empty() || !targetPort.empty() ||
               !host.empty();
    }
};

struct ForwardState {
    bool formOpen = false;
    std::optional<std::string> editingId;
    std::string name;
    std::string kind = "local";
    std::string bindHost = "127.0.0.1", bindPort = "8080";
    std::string targetHost = "localhost", targetPort = "80";
    std::optional<std::string> hostId;
    bool autoStart = false;
    FwdErrors errors;
    bool confirmDelete = false;
};

enum class IeTab { Export, Import };
enum class ImportStage { Pick, Preview };
enum class ImportFile { Encrypted, Plain };

inline std::string importFileName(ImportFile f) {
    return f == ImportFile::Encrypted ? "cppterm-export-2026-12-25.rustyterm" : "cppterm-laptop-plain.rustyterm";
}
inline std::string importFileMeta(ImportFile f) {
    return f == ImportFile::Encrypted ? "encrypted · 42.8 KB · exported 25 Dec 2026"
                                      : "plain text · 38.1 KB · exported 21 Dec 2026";
}

struct IeErrors {
    std::string pw, confirm, name, ack;
    bool any() const { return !pw.empty() || !confirm.empty() || !name.empty() || !ack.empty(); }
};

struct ImportReport {
    int hostsAdded = 0, hostsReplaced = 0, keysAdded = 0, knownAdded = 0;
    bool knownConflictSkipped = false;
    int snippetsAdded = 0, snippetsReplaced = 0, forwardsAdded = 0, skipped = 0;
};

struct ImportExportState {
    IeTab tab = IeTab::Export;
    bool exportPlain = false;
    bool exportAck = false;
    std::string exportPw, exportPw2;
    std::string exportName = "cppterm-export-2026-12-25.rustyterm";
    IeErrors exportErrors;
    bool exportDone = false;
    ImportFile importFile = ImportFile::Encrypted;
    std::string importPw;
    ImportStage importStage = ImportStage::Pick;
    std::string importError;
    bool importConflictKeep = false;
    std::optional<ImportReport> importDone;
    std::string exportPath;  // live
};

struct PaletteState {
    std::string query;
    int selected = 0;
};

enum class Side { Local, Remote };
enum class TransferDir { Upload, Download };
enum class TransferStatus { Active, Done, Cancelled, Failed };

struct Transfer {
    int id = 0;
    std::string name;
    TransferDir dir = TransferDir::Upload;
    Side destSide = Side::Remote;
    std::string destPath, destLabel;
    FileEntry entry;
    uint64_t total = 0;
    double done = 0.0;
    double speed = 0.0;
    TransferStatus status = TransferStatus::Active;
    std::string error;
};

struct SftpState {
    std::vector<std::string> localPath, remotePath;
    std::map<std::string, std::vector<FileEntry>> localDirs, remoteDirs;
    std::optional<std::string> localSel, remoteSel;
    Side activeSide = Side::Local;
    std::vector<Transfer> transfers;
    int nextId = 1;
    bool folderOpen = false;
    std::string folderEdit, folderError;
    bool renameOpen = false;
    Side renameSide = Side::Local;
    std::string renameFrom, renameEdit, renameError;
    // live connection state
    bool connected = true;
    bool connecting = false;
    std::string error;
    static SftpState demo();
    static SftpState blank();
    int takeId() { return nextId++; }
    const std::vector<FileEntry>* localEntries() const;
    const std::vector<FileEntry>* remoteEntries() const;
    std::string localKey() const { return "/" + joinPath(localPath, "/"); }  // display helper
    static std::string joinPath(const std::vector<std::string>& parts, const std::string& sep);
};

struct SidebarFilter {
    enum Kind { All, Favorites, Group } kind = All;
    std::string groupId;
};

struct LiveUpdaterUi {
    std::string phase = "Idle";  // Idle, Checking, UpToDate, Available, Downloading, Ready, ManualDownload, Error
    std::string version, notes, htmlUrl, message, detail;
    bool stripDismissed = false;
    bool restartConfirm = false;
    int pendingSessions = 0;
};

struct LiveSecurityUi {
    std::string currentPw, newPw, confirmPw;
    bool rememberPw = false;
    std::string error, success;
};
