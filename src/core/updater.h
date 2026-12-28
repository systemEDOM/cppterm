// UI-agnostic self-updater for CppTerm: GitHub Releases check, Ed25519-signed
// SHA256SUMS verification, staging/apply/rollback and persistent state.
//
// Release contract (repo systemEDOM/cppterm):
//   asset:     cppterm-<version>-windows-x64-updater-payload.exe (raw updater payload)
//   checksums: SHA256SUMS.txt (<64 lowercase hex>  <filename>)
//   signature: SHA256SUMS.txt.sig (64 raw Ed25519 bytes over the exact checksums bytes)
// See README.md and docs/UPDATER.md for the full contract.
#pragma once
#include <QByteArray>
#include <QStringList>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

namespace cppterm::updater {

constexpr const char* kRepoSlug = "systemEDOM/cppterm";
constexpr const char* kApiUrl = "https://api.github.com/repos/systemEDOM/cppterm/releases/latest";
constexpr const char* kReleaseDownloadPrefix = "https://github.com/systemEDOM/cppterm/releases/download/";
constexpr const char* kReleaseHtmlPrefix = "https://github.com/systemEDOM/cppterm/releases/";
constexpr const char* kFallbackReleaseUrl = "https://github.com/systemEDOM/cppterm/releases/latest";
constexpr const char* kChecksumsAsset = "SHA256SUMS.txt";
constexpr const char* kChecksumsSignatureAsset = "SHA256SUMS.txt.sig";
constexpr const char* kWindowsX64UpdaterPayloadSuffix = "windows-x64-updater-payload.exe";
constexpr uint64_t kCheckIntervalSecs = 86400;
constexpr size_t kApiMaxBytes = 2u * 1024u * 1024u;
constexpr size_t kNotesMaxBytes = 4096u;
constexpr size_t kChecksumsMaxBytes = 256u * 1024u;
constexpr size_t kSignatureBytes = 64u;
constexpr uint64_t kAssetMaxBytes = 256ull * 1024ull * 1024ull;
constexpr uint64_t kConnectTimeoutSecs = 10;
constexpr uint64_t kMetadataTimeoutSecs = 60;
constexpr uint64_t kAssetTimeoutSecs = 600;
constexpr int kMaxRedirects = 5;
constexpr uint32_t kUnconfirmedLaunchLimit = 2;

enum class ErrorKind {
    None,
    Transport,
    RateLimited,
    InvalidUrl,
    InvalidRelease,
    InvalidChecksumFormat,
    InvalidSignature,
    ChecksumMismatch,
    AssetNotFound,
    TooLarge,
    UnsupportedPlatform,
    NotWritable,
    Io,
};

struct Error {
    ErrorKind kind = ErrorKind::None;
    std::string message;
    bool ok() const { return kind == ErrorKind::None; }
};

struct Status {
    Error error;
    bool ok() const { return error.ok(); }
};

template <typename T>
struct Result {
    T value{};
    Error error;
    bool ok() const { return error.ok(); }
};

// ---- versions ----------------------------------------------------------------

struct Version {
    struct PreId {
        bool numeric = false;
        uint64_t number = 0;
        std::string text;
    };
    uint64_t major = 0;
    uint64_t minor = 0;
    uint64_t patch = 0;
    std::vector<PreId> prerelease;

    static Result<Version> parse(const std::string& tag);
    std::string toString() const;
    bool isPrerelease() const { return !prerelease.empty(); }
    int compare(const Version& other) const;
    bool operator==(const Version& o) const { return compare(o) == 0; }
    bool operator!=(const Version& o) const { return compare(o) != 0; }
    bool operator<(const Version& o) const { return compare(o) < 0; }
    bool operator<=(const Version& o) const { return compare(o) <= 0; }
    bool operator>(const Version& o) const { return compare(o) > 0; }
    bool operator>=(const Version& o) const { return compare(o) >= 0; }
};

// Self-update is only offered on Windows x64 builds currently.
bool currentPlatformSupported();
// Returns the release asset name (e.g. cppterm-0.2.2-windows-x64-updater-payload.exe) or
// UnsupportedPlatform for platforms without a self-update payload.
Result<std::string> assetName(const Version& version);

// ---- HTTP transport (system curl, no TLS stack) -------------------------------

class HttpTransport {
public:
    virtual ~HttpTransport() = default;
    // GET url; returns at most maxBytes bytes; timeoutSecs is the total transfer timeout.
    virtual Result<QByteArray> get(const std::string& url, const std::string& accept, size_t maxBytes,
                                   uint64_t timeoutSecs) = 0;
};

class CurlTransport : public HttpTransport {
public:
    explicit CurlTransport(std::string userAgent);
    Result<QByteArray> get(const std::string& url, const std::string& accept, size_t maxBytes,
                           uint64_t timeoutSecs) override;
    const std::string& userAgent() const { return userAgent_; }

private:
    std::string userAgent_;
};

// Exposed for tests: exact curl argument vector (without the program path).
QStringList curlArguments(const std::string& url, const std::string& accept, size_t maxBytes, uint64_t timeoutSecs,
                          const std::string& userAgent);
bool isAllowedGithubUrl(const std::string& url);
bool isAllowedReleaseUrl(const std::string& url);

// ---- release metadata and verification ---------------------------------------

struct Candidate {
    std::string version;  // normalized X.Y.Z, no leading v
    std::string tag;      // original tag, e.g. v0.2.2
    std::string notes;    // cleaned release notes, capped at kNotesMaxBytes
    std::string htmlUrl;
    std::string assetName;
    std::string assetUrl;
    std::string checksumsUrl;
    std::string checksumsSignatureUrl;
    std::optional<uint64_t> size;
};

struct CheckOutcome {
    // Empty when the latest stable release is not newer than the running version.
    std::optional<Candidate> candidate;
};

Result<CheckOutcome> checkForUpdate(const std::string& currentVersion, HttpTransport& http,
                                    const std::string& apiUrl = kApiUrl);

struct ChecksumEntry {
    std::string filename;
    std::string digestHex;  // lowercase 64 hex
};

Result<std::vector<ChecksumEntry>> parseChecksums(const std::string& text);
std::string sha256Hex(const QByteArray& bytes);
std::string sha256Hex(const void* data, size_t len);
std::string releaseSigningPubkeyHex();

Result<QByteArray> downloadAndVerify(const Candidate& candidate, HttpTransport& http);
// Test seam: verifies against an explicit key instead of the embedded release key.
Result<QByteArray> downloadAndVerifyWithKey(const Candidate& candidate, HttpTransport& http,
                                            const std::string& pubkeyHex);

// ---- persistent state and 24h throttle ---------------------------------------

struct UpdateState {
    std::optional<uint64_t> lastCheckedUnix;
    std::optional<std::string> stagedVersion;
    std::optional<std::string> failedVersion;
    std::optional<std::string> appliedVersion;
    std::optional<std::string> pendingVersion;
    uint32_t pendingLaunches = 0;
};

UpdateState loadState(const std::string& path);
Status saveState(const std::string& path, const UpdateState& state);
bool checkDue(const UpdateState& state, uint64_t nowUnix);
void recordChecked(UpdateState& state, uint64_t nowUnix);

// ---- staging, apply, rollback, confirm ---------------------------------------

enum class ApplyKind { NoPending, Applied, Rejected, RolledBack };

struct ApplyOutcome {
    ApplyKind kind = ApplyKind::NoPending;
    std::string version;
    std::string reason;
};

// Injectable rename/sleep hooks for unit tests; production passes nullptr.
struct StageSeams {
    using RenameFn = std::function<bool(const std::string& from, const std::string& to, std::error_code& ec)>;
    RenameFn rename;
    std::function<void(int)> sleepMs;
};

std::string stagingPath(const std::string& exe);
std::string metaPath(const std::string& exe);
std::string oldPath(const std::string& exe);
std::string brokenPath(const std::string& exe);
std::string partialPath(const std::string& exe);
std::string metaPartialPath(const std::string& exe);
bool isRegularFile(const std::string& path);
std::optional<std::string> stagedVersionOnDisk(const std::string& exe);

Status ensureWritable(const std::string& exe);
Status stageUpdate(const std::string& exe, const Version& version, const std::string& expectedSha256Hex,
                   const QByteArray& bytes);
Result<ApplyOutcome> applyStaged(const std::string& exe, const std::string& currentVersion,
                                 const StageSeams* seams = nullptr);
// Never fails startup: maps internal errors to Rejected outcomes.
ApplyOutcome applyOnStartup(const std::string& exe, const std::string& currentVersion, const std::string& statePath,
                            const StageSeams* seams = nullptr);
bool rollbackUnconfirmed(const std::string& exe, const std::string& statePath, const StageSeams* seams = nullptr);
void confirmHealthy(const std::string& exe, const std::string& currentVersion, const std::string& statePath);
void cleanupStale(const std::string& exe);

// Launch the (possibly updated) executable detached, with the original args/cwd.
Status restartInto(const std::string& exe, const std::vector<std::string>& args);

// ---- text helpers -------------------------------------------------------------

std::string truncateUtf8(const std::string& input, size_t maxBytes);
std::string cleanText(const std::string& input, size_t maxBytes, bool keepWhitespace);
std::string notesPreview(const std::string& notes);
bool versionsMatch(const std::string& a, const std::string& b);

}  // namespace cppterm::updater
