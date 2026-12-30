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
#define CPPTERM_VERSION "0.2.7"
#endif
constexpr const char* CURRENT_VERSION = CPPTERM_VERSION;
constexpr float FILES_DOCK_MIN_W = 1100.0f;
// Resizable shell layout (logical px). The sidebar and Files dock keep clamps in App so paint and
// pointer drags share one source of truth.
constexpr float SIDEBAR_MIN_W = 220.0f;
constexpr float SIDEBAR_MAX_W = 420.0f;
constexpr float SIDEBAR_MIN_MAIN_W = 520.0f;  // narrowest main area kept while the sidebar grows
constexpr float DOCK_MIN_W = 360.0f;          // narrowest Files dock while dragging the divider
constexpr float DOCK_MAX_W = 720.0f;
constexpr float DOCK_MIN_TERMINAL_W = 300.0f;  // terminal keeps at least this much beside the dock
constexpr float SFTP_DRAG_THRESHOLD = 5.0f;    // pointer travel before a row press becomes a drag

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
    SplitMenu,
    TabMenu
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
    int autoLockMin = 10;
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
    std::string label, hostname, port;
    bool any() const { return !label.empty() || !hostname.empty() || !port.empty(); }
};

struct HostIdentityDraft {
    std::string id;  // existing identity id, or empty for a new identity
    std::string username;
    std::string auth = "password";  // "password" | "key" | "agent"
    std::optional<std::string> keyId;
    std::string
        password;  // new plaintext (empty = keep existing / no password); never persisted in UI state after save
    bool showPassword = false;
    bool isDefault = false;
    bool hasSavedPassword = false;  // existing password sealed in vault; hint "leave blank to keep"
    std::string usernameError, keyError;
};

struct HostForm {
    std::optional<std::string> editing;  // host id
    std::string label, hostname, port = "22", tags, notes;
    std::optional<std::string> groupId;
    std::string newGroup, groupError;
    bool favorite = false;
    std::vector<HostIdentityDraft> identities;
    int selectedIdentity = 0;
    HostErrors errors;
    bool confirmDelete = false;
    std::string actionError;
};

struct KeyImportCandidate {
    std::string path, name, key_type, fingerprint_sha256;
    bool encrypted = false;
    bool already_imported = false;
};

enum class KeyForm { None, Generate, Import };

struct KeychainState {
    std::optional<std::string> selected;
    KeyForm form = KeyForm::None;
    std::string name, passphrase, keyText;
    // Import form state
    std::string importPath;
    std::vector<KeyImportCandidate> importCandidates;
    std::string importKeyType, importFingerprint, importPublicKey;
    bool importEncrypted = false;
    bool scanning = false;  // ~/.ssh scan running on a worker thread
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
    return f == ImportFile::Encrypted ? "cppterm-export-2026-12-25.cppterm" : "cppterm-laptop-plain.cppterm";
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
    std::string exportName = "cppterm-export-2026-12-25.cppterm";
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

struct TabMenuState {
    int tabId = -1;
    float x = 0.0f, y = 0.0f;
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

// In-app drag & drop between the Local and Remote panes. Pressing a row arms `Pending`; moving
// past SFTP_DRAG_THRESHOLD promotes it to `Dragging` so plain clicks and double-clicks keep working.
enum class SftpDragPhase { None, Pending, Dragging };
struct SftpDrag {
    SftpDragPhase phase = SftpDragPhase::None;
    Side source = Side::Local;
    int row = -1;      // source row index at press time (re-resolved by name on drop)
    std::string name;  // source entry name (also the drag ghost label)
    FileKind kind = FileKind::File;
    float startX = 0.0f, startY = 0.0f;  // press position (drag threshold origin)
    float x = 0.0f, y = 0.0f;            // current pointer position
    Side target = Side::Remote;          // opposite pane
    int targetFolder = -1;               // destination folder row under the pointer, or -1 for current dir
    bool targetValid = false;            // pointer is over the opposite pane
    bool active() const { return phase == SftpDragPhase::Dragging; }
    void reset() { *this = SftpDrag{}; }
};

// OS drag (Explorer/Finder) hovering the Remote pane. Regular files dropped there upload to the
// remote folder under the pointer, or the current remote directory.
struct SftpExternalDrag {
    bool active = false;
    bool targetValid = false;
    int targetFolder = -1;
    void reset() { *this = SftpExternalDrag{}; }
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
    SftpDrag drag;
    SftpExternalDrag externalDrag;
    std::vector<std::string> pendingExternalUploads;  // absolute local paths awaiting dispatch
    static SftpState demo();
    static SftpState blank();
    int takeId() { return nextId++; }
    const std::vector<FileEntry>* localEntries() const;
    const std::vector<FileEntry>* remoteEntries() const;
    std::string localKey() const { return "/" + joinPath(localPath, "/"); }  // display helper
    static std::string joinPath(const std::vector<std::string>& parts, const std::string& sep);
};

// Drops are dispatched as command ids so demo (cmdSftp) and live (liveSftpCommand) enqueue through
// their normal transfer paths. Format: "sftp:drop-upload:<srcRow>:<dstCode>" (local -> remote) or
// "sftp:drop-download:<srcRow>:<dstCode>" (remote -> local); dstCode = folderRow + 1, 0 = current dir.
inline std::string sftpDropCommandId(Side source, int srcRow, int folderRow) {
    return std::string(source == Side::Local ? "sftp:drop-upload:" : "sftp:drop-download:") + std::to_string(srcRow) +
           ":" + std::to_string(folderRow + 1);
}
inline bool parseSftpDropCommand(const std::string& id, Side& source, int& srcRow, int& folderRow) {
    const std::string up = "sftp:drop-upload:", down = "sftp:drop-download:";
    size_t pos = 0;
    if (id.rfind(up, 0) == 0) {
        source = Side::Local;
        pos = up.size();
    } else if (id.rfind(down, 0) == 0) {
        source = Side::Remote;
        pos = down.size();
    } else
        return false;
    auto readInt = [&](int& out) {
        size_t start = pos;
        int v = 0;
        while (pos < id.size() && id[pos] >= '0' && id[pos] <= '9' && pos - start < 7) {
            v = v * 10 + (id[pos] - '0');
            ++pos;
        }
        if (pos == start || (pos < id.size() && id[pos] >= '0' && id[pos] <= '9'))
            return false;
        out = v;
        return true;
    };
    int row = 0, code = 0;
    if (!readInt(row) || pos >= id.size() || id[pos] != ':')
        return false;
    ++pos;
    if (!readInt(code) || pos != id.size())
        return false;
    srcRow = row;
    folderRow = code - 1;  // 0 = current directory, n > 0 = folder row n - 1
    return true;
}

// External OS drops have no source row. Same destination encoding: "sftp:drop-external:<folderRow+1>".
inline std::string sftpExternalDropCommandId(int folderRow) {
    return "sftp:drop-external:" + std::to_string(folderRow + 1);
}
inline bool parseSftpExternalDropCommand(const std::string& id, int& folderRow) {
    const std::string prefix = "sftp:drop-external:";
    if (id.rfind(prefix, 0) != 0)
        return false;
    size_t pos = prefix.size();
    if (pos >= id.size() || id.size() - pos > 7)
        return false;
    int code = 0;
    for (size_t i = pos; i < id.size(); ++i) {
        if (id[i] < '0' || id[i] > '9')
            return false;
        code = code * 10 + (id[i] - '0');
    }
    folderRow = code - 1;
    return true;
}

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
