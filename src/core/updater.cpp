#include "core/updater.h"
#include "core/json.h"
#include <QChar>
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QLatin1StringView>
#include <QProcess>
#include <QString>
#include <QVector>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <mutex>
#include <thread>
#include <sodium.h>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace fs = std::filesystem;

namespace cppterm::updater {

namespace {

constexpr const char* kReleaseSigningPubkeyHexConst =
    "bfda515664c1443750caae85f7b05f06b69bb729e79b8bc56bcfb5474457c1ae";

std::string bytesToString(const QByteArray& bytes) {
    return std::string(bytes.constData(), static_cast<size_t>(bytes.size()));
}

fs::path toPath(const std::string& utf8) {
    const auto* data = reinterpret_cast<const char8_t*>(utf8.data());
    return fs::path(std::u8string(data, utf8.size()));
}

std::string pathToUtf8(const fs::path& p) {
    const auto u = p.u8string();
    return std::string(reinterpret_cast<const char*>(u.data()), u.size());
}

Error err(ErrorKind kind, std::string message) {
    return Error{kind, std::move(message)};
}

Error invalidUrl() {
    return err(ErrorKind::InvalidUrl, "URL is not an allowed HTTPS GitHub URL");
}

Error invalidRelease(std::string detail) {
    return err(ErrorKind::InvalidRelease, "invalid release metadata: " + std::move(detail));
}

Error invalidChecksum() {
    return err(ErrorKind::InvalidChecksumFormat, "invalid checksum file format");
}

Error invalidSignature() {
    return err(ErrorKind::InvalidSignature, "release checksum signature verification failed");
}

Error tooLarge() {
    return err(ErrorKind::TooLarge, "update payload exceeds the allowed size limit");
}

Error unsupportedPlatform() {
    return err(ErrorKind::UnsupportedPlatform,
               "self-update is not supported on this platform; download the release manually");
}

Error ioError(const std::string& detail) {
    return err(ErrorKind::Io, "update I/O error: " + detail);
}

template <typename T>
Result<T> okResult(T value) {
    Result<T> r;
    r.value = std::move(value);
    return r;
}

template <typename T>
Result<T> errResult(Error e) {
    Result<T> r;
    r.error = std::move(e);
    return r;
}

Status okStatus() {
    return Status{};
}

Status errStatus(Error e) {
    Status s;
    s.error = std::move(e);
    return s;
}

void ensureSodium() {
    static std::once_flag once;
    std::call_once(once, []() { sodium_init(); });
}

bool isControl(uint32_t cp) {
    return cp < 0x20 || (cp >= 0x7F && cp <= 0x9F);
}

bool isUnicodeSpace(uint32_t cp) {
    if (cp == 0x20 || (cp >= 0x09 && cp <= 0x0D))
        return true;
    if (cp >= 0x85 && cp <= 0xA0)
        return cp == 0x85 || cp == 0xA0;
    if (cp == 0x1680 || (cp >= 0x2000 && cp <= 0x200A) || cp == 0x2028 || cp == 0x2029 || cp == 0x202F ||
        cp == 0x205F || cp == 0x3000)
        return true;
    return false;
}

void appendCodePoint(std::string& out, uint32_t cp) {
    if (cp <= 0x7F) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

size_t utf8EncodedLength(uint32_t cp) {
    if (cp <= 0x7F)
        return 1;
    if (cp <= 0x7FF)
        return 2;
    if (cp <= 0xFFFF)
        return 3;
    return 4;
}

bool isValidUtf8(const std::string& s) {
    size_t i = 0;
    while (i < s.size()) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (c < 0x80) {
            ++i;
            continue;
        }
        int extra = 0;
        uint32_t cp = 0;
        if ((c & 0xE0) == 0xC0) {
            extra = 1;
            cp = c & 0x1F;
            if (cp < 2)
                return false;
        } else if ((c & 0xF0) == 0xE0) {
            extra = 2;
            cp = c & 0x0F;
        } else if ((c & 0xF8) == 0xF0) {
            extra = 3;
            cp = c & 0x07;
        } else {
            return false;
        }
        if (i + static_cast<size_t>(extra) >= s.size())
            return false;
        for (int k = 1; k <= extra; ++k) {
            const unsigned char b = static_cast<unsigned char>(s[i + k]);
            if ((b & 0xC0) != 0x80)
                return false;
            cp = (cp << 6) | (b & 0x3F);
        }
        if ((extra == 2 && cp < 0x800) || (extra == 3 && cp < 0x10000) || cp > 0x10FFFF ||
            (cp >= 0xD800 && cp <= 0xDFFF))
            return false;
        i += static_cast<size_t>(extra) + 1;
    }
    return true;
}

bool isAsciiAlphaNumHyphen(const std::string& s) {
    if (s.empty())
        return false;
    for (unsigned char c : s)
        if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '-'))
            return false;
    return true;
}

bool parseU64(const std::string& s, uint64_t& out) {
    if (s.empty())
        return false;
    uint64_t v = 0;
    for (unsigned char c : s) {
        if (c < '0' || c > '9')
            return false;
        const uint64_t d = c - '0';
        if (v > (std::numeric_limits<uint64_t>::max() - d) / 10)
            return false;
        v = v * 10 + d;
    }
    out = v;
    return true;
}

bool parseCoreNumber(const std::string& s, uint64_t& out) {
    if (s.empty())
        return false;
    if (s.size() > 1 && s[0] == '0')
        return false;
    return parseU64(s, out);
}

bool validateIdentifiers(const std::string& text, bool allowLeadingZeros) {
    if (text.empty())
        return false;
    size_t pos = 0;
    while (true) {
        const size_t dot = text.find('.', pos);
        const std::string part = dot == std::string::npos ? text.substr(pos) : text.substr(pos, dot - pos);
        if (!isAsciiAlphaNumHyphen(part))
            return false;
        bool allDigits = true;
        for (unsigned char c : part)
            if (c < '0' || c > '9')
                allDigits = false;
        if (allDigits && !allowLeadingZeros && part.size() > 1 && part[0] == '0')
            return false;
        if (dot == std::string::npos)
            break;
        pos = dot + 1;
    }
    return true;
}

bool isStableReleaseTagShape(const std::string& tag) {
    if (tag.size() < 6 || tag[0] != 'v')
        return false;
    const std::string rest = tag.substr(1);
    size_t pos = 0;
    int parts = 0;
    while (true) {
        const size_t dot = rest.find('.', pos);
        const std::string part = dot == std::string::npos ? rest.substr(pos) : rest.substr(pos, dot - pos);
        if (part.empty())
            return false;
        for (unsigned char c : part)
            if (c < '0' || c > '9')
                return false;
        ++parts;
        if (dot == std::string::npos)
            break;
        pos = dot + 1;
    }
    return parts == 3;
}

bool parseSha256Hex(const std::string& in, std::string& outLower) {
    if (in.size() != 64)
        return false;
    std::string out;
    out.reserve(64);
    for (unsigned char c : in) {
        int v = -1;
        if (c >= '0' && c <= '9')
            v = c - '0';
        else if (c >= 'a' && c <= 'f')
            v = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F')
            v = c - 'A' + 10;
        if (v < 0)
            return false;
        out.push_back("0123456789abcdef"[v]);
    }
    outLower = out;
    return true;
}

bool constantTimeEqual(const std::string& a, const std::string& b) {
    if (a.size() != b.size())
        return false;
    unsigned char diff = 0;
    for (size_t i = 0; i < a.size(); ++i)
        diff |= static_cast<unsigned char>(a[i]) ^ static_cast<unsigned char>(b[i]);
    return diff == 0;
}

bool validAssetFileName(const std::string& name) {
    if (name.empty() || name.size() > 256 || name == "." || name == "..")
        return false;
    for (unsigned char c : name) {
        if (c < 0x20 || c == 0x7F || c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '/' || c == '\\')
            return false;
    }
    return true;
}

bool validHeaderValue(const std::string& value) {
    if (value.empty() || value.size() > 256)
        return false;
    for (unsigned char c : value)
        if (c < 0x20 || c == 0x7F)
            return false;
    return true;
}

std::string lowerAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

bool hostAllowed(const std::string& host) {
    return host == "api.github.com" || host == "github.com" || host == "objects.githubusercontent.com" ||
           host == "release-assets.githubusercontent.com";
}

// Returns the lowercase host of a validated GitHub URL, or empty when disallowed.
std::string validatedHost(const std::string& url) {
    if (url.empty() || url.size() > 2048)
        return {};
    for (unsigned char c : url) {
        if (c <= 0x20 || c == 0x7F || c == '\\')
            return {};
    }
    const std::string prefix = "https://";
    if (url.compare(0, prefix.size(), prefix) != 0)
        return {};
    const std::string rest = url.substr(prefix.size());
    const size_t authEnd = rest.find_first_of("/?#");
    const std::string authority = authEnd == std::string::npos ? rest : rest.substr(0, authEnd);
    if (authority.empty() || authority.find('@') != std::string::npos)
        return {};
    std::string host = authority;
    const size_t colon = authority.rfind(':');
    if (colon != std::string::npos) {
        host = authority.substr(0, colon);
        const std::string port = authority.substr(colon + 1);
        if (port.empty() || port.size() > 5)
            return {};
        uint64_t portNum = 0;
        if (!parseU64(port, portNum) || portNum != 443)
            return {};
    }
    host = lowerAscii(host);
    if (!hostAllowed(host))
        return {};
    return host;
}

Error validateApiUrl(const std::string& url) {
    const std::string host = validatedHost(url);
    if (host != "api.github.com")
        return invalidUrl();
    return {};
}

Error validateDownloadUrl(const std::string& url) {
    if (validatedHost(url).empty())
        return invalidUrl();
    const std::string prefix = kReleaseDownloadPrefix;
    if (url.compare(0, prefix.size(), prefix) != 0)
        return invalidUrl();
    const std::string rest = url.substr(prefix.size());
    if (rest.empty() || rest[0] == '/')
        return invalidUrl();
    return {};
}

Error validateReleaseHtmlUrl(const std::string& url) {
    if (validatedHost(url).empty())
        return invalidRelease("release `html_url` is not an allowed GitHub URL");
    const std::string prefix = kReleaseHtmlPrefix;
    if (url.compare(0, prefix.size(), prefix) != 0)
        return invalidRelease("release `html_url` does not point to CppTerm releases");
    const std::string rest = url.substr(prefix.size());
    if (rest.empty() || rest[0] == '/')
        return invalidRelease("release `html_url` does not point to CppTerm releases");
    return {};
}

// ---- filesystem helpers -------------------------------------------------------

bool pathExistsNoFollow(const std::string& path) {
    std::error_code ec;
    const fs::file_status st = fs::symlink_status(toPath(path), ec);
    return !ec && fs::exists(st);
}

bool pathExistsAny(const std::string& path) {
    std::error_code ec;
    return fs::exists(toPath(path), ec);
}

bool removeNoThrow(const std::string& path) {
    std::error_code ec;
    fs::remove(toPath(path), ec);
    return !ec;
}

bool readWholeFile(const std::string& path, QByteArray& out, size_t maxBytes) {
    QFile f(QString::fromUtf8(path.data(), static_cast<qsizetype>(path.size())));
    if (!f.open(QIODevice::ReadOnly))
        return false;
    if (f.size() < 0 || static_cast<uint64_t>(f.size()) > maxBytes)
        return false;
    out = f.readAll();
    return static_cast<uint64_t>(out.size()) <= maxBytes;
}

Error writeNewSynced(const std::string& path, const QByteArray& bytes) {
    removeNoThrow(path);
    QFile f(QString::fromUtf8(path.data(), static_cast<qsizetype>(path.size())));
    if (!f.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
        return ioError("failed to create `" + path + "`: " + bytesToString(f.errorString().toUtf8()));
    }
    qint64 written = 0;
    while (written < bytes.size()) {
        const qint64 n = f.write(bytes.constData() + written, bytes.size() - written);
        if (n <= 0) {
            const std::string detail = bytesToString(f.errorString().toUtf8());
            f.close();
            removeNoThrow(path);
            return ioError("failed to write `" + path + "`: " + detail);
        }
        written += n;
    }
    f.flush();
    f.close();
    if (f.error() != QFileDevice::NoError) {
        const std::string detail = bytesToString(f.errorString().toUtf8());
        removeNoThrow(path);
        return ioError("failed to write `" + path + "`: " + detail);
    }
    return {};
}

std::optional<std::string> sha256FileHex(const std::string& path, Error* outError = nullptr) {
    QFile f(QString::fromUtf8(path.data(), static_cast<qsizetype>(path.size())));
    if (!f.open(QIODevice::ReadOnly)) {
        if (outError)
            *outError = ioError("failed to read `" + path + "`: " + bytesToString(f.errorString().toUtf8()));
        return std::nullopt;
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    while (!f.atEnd()) {
        const QByteArray chunk = f.read(64 * 1024);
        if (chunk.isEmpty() && f.error() != QFileDevice::NoError) {
            if (outError)
                *outError = ioError("failed to read `" + path + "`: " + bytesToString(f.errorString().toUtf8()));
            return std::nullopt;
        }
        hash.addData(chunk);
    }
    return bytesToString(hash.result().toHex());
}

// ---- staging helpers ----------------------------------------------------------

struct StagedMeta {
    Version version;
    std::string sha256;
};

std::optional<StagedMeta> readStagedMeta(const std::string& exe) {
    const std::string mp = metaPath(exe);
    if (!isRegularFile(mp))
        return std::nullopt;
    QByteArray bytes;
    if (!readWholeFile(mp, bytes, 4096))
        return std::nullopt;
    QJsonParseError pe{};
    const QJsonDocument doc = QJsonDocument::fromJson(bytes, &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject())
        return std::nullopt;
    const QJsonObject obj = doc.object();
    if (!obj.value(QLatin1StringView("version")).isString() || !obj.value(QLatin1StringView("sha256")).isString())
        return std::nullopt;
    const std::string versionText = json::us(obj.value(QLatin1StringView("version")).toString());
    const std::string shaText = json::us(obj.value(QLatin1StringView("sha256")).toString());
    auto version = Version::parse(versionText);
    if (!version.ok())
        return std::nullopt;
    std::string sha;
    if (!parseSha256Hex(shaText, sha))
        return std::nullopt;
    return StagedMeta{version.value, sha};
}

void removeStagedFiles(const std::string& exe) {
    removeNoThrow(stagingPath(exe));
    removeNoThrow(metaPath(exe));
    removeNoThrow(partialPath(exe));
    removeNoThrow(metaPartialPath(exe));
}

void removeOrphanStaging(const std::string& exe) {
    removeNoThrow(partialPath(exe));
    removeNoThrow(metaPartialPath(exe));
    if (!pathExistsAny(stagingPath(exe)))
        removeNoThrow(metaPath(exe));
}

std::string renameErrorText(const std::error_code& ec) {
    return ec ? ec.message() : std::string("rename failed");
}

bool renameWithRetries(const std::string& from, const std::string& to, const StageSeams* seams, std::error_code& lastEc,
                       std::string& lastMessage) {
    static constexpr int kBackoffMs[3] = {50, 150, 400};
    for (int attempt = 0; attempt < 4; ++attempt) {
        std::error_code ec;
        bool ok = false;
        if (seams && seams->rename) {
            ok = seams->rename(from, to, ec);
        } else {
            fs::rename(toPath(from), toPath(to), ec);
            ok = !ec;
        }
        if (ok)
            return true;
        lastEc = ec;
        lastMessage = renameErrorText(ec);
        if (attempt < 3) {
            if (seams && seams->sleepMs)
                seams->sleepMs(kBackoffMs[attempt]);
            else
                std::this_thread::sleep_for(std::chrono::milliseconds(kBackoffMs[attempt]));
        }
    }
    return false;
}

Result<ApplyOutcome> applyStagedInternal(const std::string& exe, const std::string& currentVersion,
                                         const StageSeams* seams) {
    if (toPath(exe).filename().empty())
        return errResult<ApplyOutcome>(ioError("`" + exe + "` does not name an executable file"));
    const std::string staged = stagingPath(exe);
    std::error_code statusEc;
    const fs::file_status status = fs::symlink_status(toPath(staged), statusEc);
    const bool missing = (statusEc == std::errc::no_such_file_or_directory) || (!statusEc && !fs::exists(status));
    if (statusEc && statusEc != std::errc::no_such_file_or_directory)
        return errResult<ApplyOutcome>(ioError("failed to inspect staged update: " + statusEc.message()));
    if (missing) {
        removeOrphanStaging(exe);
        ApplyOutcome out;
        out.kind = ApplyKind::NoPending;
        return okResult(out);
    }
    if (!fs::is_regular_file(status)) {
        removeStagedFiles(exe);
        ApplyOutcome out;
        out.kind = ApplyKind::Rejected;
        out.reason = "staged update is not a regular file";
        return okResult(out);
    }
    const auto meta = readStagedMeta(exe);
    if (!meta) {
        removeStagedFiles(exe);
        ApplyOutcome out;
        out.kind = ApplyKind::Rejected;
        out.reason = "missing or corrupt staged metadata";
        return okResult(out);
    }
    Error hashErr;
    const auto actual = sha256FileHex(staged, &hashErr);
    if (!actual)
        return errResult<ApplyOutcome>(hashErr);
    if (!constantTimeEqual(*actual, meta->sha256)) {
        removeStagedFiles(exe);
        ApplyOutcome out;
        out.kind = ApplyKind::Rejected;
        out.reason = "staged update checksum mismatch";
        return okResult(out);
    }
    auto current = Version::parse(currentVersion);
    if (!current.ok())
        return errResult<ApplyOutcome>(
            invalidRelease("invalid current version `" + truncateUtf8(currentVersion, 64) + "`"));
    if (meta->version.compare(current.value) <= 0) {
        removeStagedFiles(exe);
        ApplyOutcome out;
        out.kind = ApplyKind::Rejected;
        out.reason = "staged version is not newer";
        return okResult(out);
    }
    std::error_code ec1;
    std::string msg1;
    if (!renameWithRetries(exe, oldPath(exe), seams, ec1, msg1))
        return errResult<ApplyOutcome>(ioError("failed to move current executable `" + exe + "` aside: " + msg1));
    std::error_code ec2;
    std::string msg2;
    if (!renameWithRetries(staged, exe, seams, ec2, msg2)) {
        std::error_code ec3;
        std::string msg3;
        const bool restored = renameWithRetries(oldPath(exe), exe, seams, ec3, msg3);
        const std::string base = "failed to install staged update `" + staged + "`: " + msg2;
        if (restored)
            return errResult<ApplyOutcome>(ioError(base + "; previous executable restored"));
        return errResult<ApplyOutcome>(
            ioError(base + "; rollback also failed: " + msg3 + "; previous executable remains at `" + oldPath(exe) +
                    "` and must be renamed or copied back to `" + exe + "` to restore CppTerm"));
    }
    removeNoThrow(metaPath(exe));
    removeNoThrow(partialPath(exe));
    removeNoThrow(metaPartialPath(exe));
    ApplyOutcome out;
    out.kind = ApplyKind::Applied;
    out.version = meta->version.toString();
    return okResult(out);
}

bool rollbackUnconfirmedInternal(const std::string& exe, const std::string& statePath, const StageSeams* seams) {
    UpdateState state = loadState(statePath);
    if (!state.pendingVersion)
        return false;
    const std::string pending = *state.pendingVersion;
    if (!isRegularFile(oldPath(exe)))
        return false;
    std::error_code ecMove;
    std::string msgMove;
    if (!renameWithRetries(exe, brokenPath(exe), seams, ecMove, msgMove)) {
        if (ecMove != std::errc::no_such_file_or_directory)
            return false;
    }
    std::error_code ecRestore;
    std::string msgRestore;
    const bool restored = renameWithRetries(oldPath(exe), exe, seams, ecRestore, msgRestore);
    state.failedVersion = pending;
    state.pendingVersion.reset();
    state.pendingLaunches = 0;
    state.stagedVersion.reset();
    state.appliedVersion.reset();
    saveState(statePath, state);
    if (!restored) {
        std::error_code ecBroken;
        std::string msgBroken;
        renameWithRetries(brokenPath(exe), exe, seams, ecBroken, msgBroken);
        return false;
    }
    removeNoThrow(brokenPath(exe));
    return true;
}

}  // namespace

// ============================ versions =========================================

Result<Version> Version::parse(const std::string& tag) {
    if (tag.empty() || tag.size() > 128 ||
        !std::all_of(tag.begin(), tag.end(), [](unsigned char c) { return c < 0x80; }))
        return errResult<Version>(invalidRelease("invalid version tag `" + truncateUtf8(tag, 64) + "`"));
    std::string rest = tag;
    if (!rest.empty() && rest[0] == 'v')
        rest.erase(rest.begin());
    const size_t plus = rest.find('+');
    if (plus != std::string::npos) {
        if (!validateIdentifiers(rest.substr(plus + 1), true))
            return errResult<Version>(invalidRelease("invalid version tag `" + truncateUtf8(tag, 64) + "`"));
        rest = rest.substr(0, plus);
    }
    const size_t dash = rest.find('-');
    const std::string core = dash == std::string::npos ? rest : rest.substr(0, dash);
    const std::string pre = dash == std::string::npos ? std::string() : rest.substr(dash + 1);
    const auto bad = [&]() {
        return errResult<Version>(invalidRelease("invalid version tag `" + truncateUtf8(tag, 64) + "`"));
    };
    std::vector<std::string> parts;
    size_t pos = 0;
    while (true) {
        const size_t dot = core.find('.', pos);
        parts.push_back(dot == std::string::npos ? core.substr(pos) : core.substr(pos, dot - pos));
        if (dot == std::string::npos)
            break;
        pos = dot + 1;
    }
    if (parts.size() != 3)
        return bad();
    Version v;
    if (!parseCoreNumber(parts[0], v.major) || !parseCoreNumber(parts[1], v.minor) ||
        !parseCoreNumber(parts[2], v.patch))
        return bad();
    if (dash != std::string::npos) {
        if (pre.empty())
            return bad();
        size_t ppos = 0;
        while (true) {
            const size_t dot = pre.find('.', ppos);
            const std::string id = dot == std::string::npos ? pre.substr(ppos) : pre.substr(ppos, dot - ppos);
            if (!isAsciiAlphaNumHyphen(id))
                return bad();
            bool digits = true;
            for (unsigned char c : id)
                if (c < '0' || c > '9')
                    digits = false;
            PreId item;
            if (digits) {
                if (id.size() > 1 && id[0] == '0')
                    return bad();
                uint64_t num = 0;
                if (!parseU64(id, num))
                    return bad();
                item.numeric = true;
                item.number = num;
            } else {
                item.numeric = false;
                item.text = id;
            }
            v.prerelease.push_back(std::move(item));
            if (dot == std::string::npos)
                break;
            ppos = dot + 1;
        }
    }
    return okResult(v);
}

std::string Version::toString() const {
    std::string out = std::to_string(major) + "." + std::to_string(minor) + "." + std::to_string(patch);
    if (!prerelease.empty()) {
        out.push_back('-');
        for (size_t i = 0; i < prerelease.size(); ++i) {
            if (i)
                out.push_back('.');
            out += prerelease[i].numeric ? std::to_string(prerelease[i].number) : prerelease[i].text;
        }
    }
    return out;
}

int Version::compare(const Version& other) const {
    if (major != other.major)
        return major < other.major ? -1 : 1;
    if (minor != other.minor)
        return minor < other.minor ? -1 : 1;
    if (patch != other.patch)
        return patch < other.patch ? -1 : 1;
    if (prerelease.empty() && other.prerelease.empty())
        return 0;
    if (prerelease.empty())
        return 1;
    if (other.prerelease.empty())
        return -1;
    const size_t n = std::min(prerelease.size(), other.prerelease.size());
    for (size_t i = 0; i < n; ++i) {
        const PreId& a = prerelease[i];
        const PreId& b = other.prerelease[i];
        if (a.numeric && b.numeric) {
            if (a.number != b.number)
                return a.number < b.number ? -1 : 1;
        } else if (a.numeric != b.numeric) {
            return a.numeric ? -1 : 1;
        } else if (a.text != b.text) {
            return a.text < b.text ? -1 : 1;
        }
    }
    if (prerelease.size() == other.prerelease.size())
        return 0;
    return prerelease.size() < other.prerelease.size() ? -1 : 1;
}

bool currentPlatformSupported() {
#if defined(_WIN32) && (defined(_M_X64) || defined(__x86_64__))
    return true;
#else
    return false;
#endif
}

Result<std::string> assetName(const Version& version) {
    if (!currentPlatformSupported())
        return errResult<std::string>(unsupportedPlatform());
    return okResult(std::string("cppterm-") + version.toString() + "-" + kWindowsX64UpdaterPayloadSuffix);
}

// ============================ HTTP transport ===================================

bool isAllowedGithubUrl(const std::string& url) {
    return !validatedHost(url).empty();
}

bool isAllowedReleaseUrl(const std::string& url) {
    for (unsigned char c : url)
        if (c <= 0x20 || c == 0x7F || c == '\\')
            return false;
    const std::string prefix = kReleaseHtmlPrefix;
    if (url.compare(0, prefix.size(), prefix) != 0)
        return false;
    const std::string rest = url.substr(prefix.size());
    return !rest.empty() && rest[0] != '/' && !validatedHost(url).empty();
}

QStringList curlArguments(const std::string& url, const std::string& accept, size_t maxBytes, uint64_t timeoutSecs,
                          const std::string& userAgent) {
    QStringList args;
    args << "-q" << "--fail" << "--silent" << "--show-error" << "--location" << "--globoff" << "--proto" << "=https"
         << "--proto-redir" << "=https" << "--connect-timeout" << QString::number(kConnectTimeoutSecs) << "--max-time"
         << QString::number(timeoutSecs) << "--max-redirs" << QString::number(kMaxRedirects);
    if (timeoutSecs >= kAssetTimeoutSecs)
        args << "--speed-limit" << "1024" << "--speed-time" << "30";
    args << "--max-filesize" << QString::number(maxBytes) << "-A"
         << QString::fromUtf8(userAgent.data(), static_cast<qsizetype>(userAgent.size())) << "-H"
         << QString("Accept: %1").arg(QString::fromUtf8(accept.data(), static_cast<qsizetype>(accept.size()))) << "--"
         << QString::fromUtf8(url.data(), static_cast<qsizetype>(url.size()));
    return args;
}

CurlTransport::CurlTransport(std::string userAgent) : userAgent_(std::move(userAgent)) {}

Result<QByteArray> CurlTransport::get(const std::string& url, const std::string& accept, size_t maxBytes,
                                      uint64_t timeoutSecs) {
    if (!isAllowedGithubUrl(url))
        return errResult<QByteArray>(invalidUrl());
    if (!validHeaderValue(userAgent_) || !validHeaderValue(accept))
        return errResult<QByteArray>(err(ErrorKind::Transport, "invalid curl header value"));
    std::string curlPath;
#ifdef _WIN32
    const QString systemRoot = qEnvironmentVariable("SystemRoot");
    if (systemRoot.isEmpty())
        return errResult<QByteArray>(
            err(ErrorKind::Transport, "`SystemRoot` is not set; cannot locate `System32\\curl.exe`"));
    curlPath = json::us(QDir(systemRoot).filePath(QStringLiteral("System32/curl.exe")));
#else
    curlPath = "/usr/bin/curl";
#endif
    QProcess proc;
    proc.setProgram(QString::fromUtf8(curlPath.data(), static_cast<qsizetype>(curlPath.size())));
    proc.setArguments(curlArguments(url, accept, maxBytes, timeoutSecs, userAgent_));
#ifdef Q_OS_WIN
    proc.setCreateProcessArgumentsModifier(
        [](QProcess::CreateProcessArguments* args) { args->flags |= CREATE_NO_WINDOW; });
#endif
    proc.start();
    if (!proc.waitForStarted(5000)) {
        const QString es = proc.errorString();
        const std::string detail = bytesToString(es.toUtf8());
        if (!QFileInfo::exists(QString::fromUtf8(curlPath.data(), static_cast<qsizetype>(curlPath.size())))) {
            return errResult<QByteArray>(
                err(ErrorKind::Transport,
                    "`curl` executable not found at `" + curlPath + "`; install curl and make sure it is available"));
        }
        return errResult<QByteArray>(err(ErrorKind::Transport, "failed to launch `" + curlPath + "`: " + detail));
    }
    QByteArray out;
    QByteArray errOut;
    bool tooLargeFlag = false;
    QElapsedTimer timer;
    timer.start();
    const qint64 timeoutMs = static_cast<qint64>(timeoutSecs) * 1000;
    const auto drainStdout = [&]() {
        proc.setReadChannel(QProcess::StandardOutput);
        while (proc.bytesAvailable() > 0) {
            const qint64 avail = proc.bytesAvailable();
            const qint64 want = std::min<qint64>(avail, 65536);
            const QByteArray chunk = proc.read(want);
            if (chunk.isEmpty())
                break;
            if (out.size() + chunk.size() > static_cast<qsizetype>(maxBytes)) {
                tooLargeFlag = true;
                return;
            }
            out.append(chunk);
        }
    };
    const auto drainStderr = [&]() {
        proc.setReadChannel(QProcess::StandardError);
        while (proc.bytesAvailable() > 0) {
            const qint64 avail = proc.bytesAvailable();
            const qint64 want = std::min<qint64>(avail, 65536);
            const QByteArray chunk = proc.read(want);
            if (chunk.isEmpty())
                break;
            if (errOut.size() < 4096) {
                const qsizetype room = 4096 - errOut.size();
                errOut.append(chunk.left(std::min<qsizetype>(room, chunk.size())));
            }
        }
    };
    while (proc.state() != QProcess::NotRunning) {
        if (timer.elapsed() >= timeoutMs) {
            proc.kill();
            proc.waitForFinished(1000);
            drainStderr();
            return errResult<QByteArray>(
                err(ErrorKind::Transport, "`curl` timed out after " + std::to_string(timeoutSecs) + " s"));
        }
        proc.waitForFinished(25);
        drainStdout();
        drainStderr();
        if (tooLargeFlag) {
            proc.kill();
            proc.waitForFinished(1000);
            return errResult<QByteArray>(tooLarge());
        }
    }
    drainStdout();
    drainStderr();
    if (tooLargeFlag)
        return errResult<QByteArray>(tooLarge());
    if (proc.exitStatus() != QProcess::NormalExit) {
        const std::string excerpt = cleanText(bytesToString(errOut), 512, false);
        std::string msg = "`curl` failed (terminated by signal)";
        if (!excerpt.empty())
            msg += ": " + excerpt;
        return errResult<QByteArray>(err(ErrorKind::Transport, msg));
    }
    const int code = proc.exitCode();
    const std::string excerpt = cleanText(bytesToString(errOut), 512, false);
    if (code == 63)
        return errResult<QByteArray>(tooLarge());
    if (code == 22 && (excerpt.find("returned error: 403") != std::string::npos ||
                       excerpt.find("returned error: 429") != std::string::npos)) {
        return errResult<QByteArray>(err(ErrorKind::RateLimited, "GitHub rate limit reached; try again later"));
    }
    if (code != 0) {
        std::string msg = "`curl` failed (exit code " + std::to_string(code) + ")";
        if (!excerpt.empty())
            msg += ": " + excerpt;
        return errResult<QByteArray>(err(ErrorKind::Transport, msg));
    }
    return okResult(out);
}

// ============================ release check ====================================

namespace {

std::optional<QJsonObject> findAsset(const QJsonArray& assets, const std::string& name) {
    for (const QJsonValue& v : assets) {
        if (!v.isObject())
            continue;
        const QJsonObject o = v.toObject();
        if (o.value(QLatin1StringView("name")).toString() ==
            QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size())))
            return o;
    }
    return std::nullopt;
}

Error readAssetUrl(const QJsonObject& asset, const char* what, std::string& out) {
    const QJsonValue v = asset.value(QLatin1StringView("browser_download_url"));
    if (!v.isString()) {
        (void)what;
        return invalidUrl();
    }
    out = json::us(v.toString());
    return validateDownloadUrl(out);
}

}  // namespace

Result<CheckOutcome> checkForUpdate(const std::string& currentVersion, HttpTransport& http, const std::string& apiUrl) {
    Error urlErr = validateApiUrl(apiUrl);
    if (!urlErr.ok())
        return errResult<CheckOutcome>(urlErr);
    auto current = Version::parse(currentVersion);
    if (!current.ok())
        return errResult<CheckOutcome>(
            invalidRelease("invalid current version `" + truncateUtf8(currentVersion, 64) + "`"));
    if (!currentPlatformSupported())
        return errResult<CheckOutcome>(unsupportedPlatform());
    auto response = http.get(apiUrl, "application/vnd.github+json", kApiMaxBytes, kMetadataTimeoutSecs);
    if (!response.ok())
        return errResult<CheckOutcome>(response.error);
    QJsonParseError pe{};
    const QJsonDocument doc = QJsonDocument::fromJson(response.value, &pe);
    if (pe.error != QJsonParseError::NoError)
        return errResult<CheckOutcome>(
            invalidRelease("malformed release JSON: " + bytesToString(pe.errorString().toUtf8())));
    if (!doc.isObject())
        return errResult<CheckOutcome>(invalidRelease("malformed release JSON: not an object"));
    const QJsonObject obj = doc.object();
    if (obj.value(QLatin1StringView("draft")).toBool(false) || obj.value(QLatin1StringView("prerelease")).toBool(false))
        return okResult(CheckOutcome{});
    const QJsonValue tagVal = obj.value(QLatin1StringView("tag_name"));
    if (!tagVal.isString())
        return errResult<CheckOutcome>(invalidRelease("release is missing `tag_name`"));
    const std::string tag = json::us(tagVal.toString());
    if (!isStableReleaseTagShape(tag))
        return errResult<CheckOutcome>(invalidRelease("release tag is not a stable vMAJOR.MINOR.PATCH version"));
    auto version = Version::parse(tag);
    if (!version.ok())
        return errResult<CheckOutcome>(version.error);
    if (version.value.compare(current.value) <= 0)
        return okResult(CheckOutcome{});
    const QJsonValue htmlVal = obj.value(QLatin1StringView("html_url"));
    if (!htmlVal.isString())
        return errResult<CheckOutcome>(invalidRelease("release is missing `html_url`"));
    const std::string htmlUrl = json::us(htmlVal.toString());
    Error htmlErr = validateReleaseHtmlUrl(htmlUrl);
    if (!htmlErr.ok())
        return errResult<CheckOutcome>(htmlErr);
    auto expectedAsset = assetName(version.value);
    if (!expectedAsset.ok())
        return errResult<CheckOutcome>(expectedAsset.error);
    const QJsonArray assets = obj.value(QLatin1StringView("assets")).toArray();
    const auto asset = findAsset(assets, expectedAsset.value);
    if (!asset)
        return errResult<CheckOutcome>(
            err(ErrorKind::AssetNotFound, "release asset not found: `" + expectedAsset.value + "`"));
    Candidate c;
    c.version = version.value.toString();
    c.tag = tag;
    c.htmlUrl = htmlUrl;
    c.assetName = expectedAsset.value;
    Error ae = readAssetUrl(*asset, "payload", c.assetUrl);
    if (!ae.ok())
        return errResult<CheckOutcome>(ae);
    const auto checksums = findAsset(assets, kChecksumsAsset);
    if (!checksums)
        return errResult<CheckOutcome>(
            err(ErrorKind::AssetNotFound, "release asset not found: `" + std::string(kChecksumsAsset) + "`"));
    Error ce = readAssetUrl(*checksums, "checksums", c.checksumsUrl);
    if (!ce.ok())
        return errResult<CheckOutcome>(ce);
    const auto signature = findAsset(assets, kChecksumsSignatureAsset);
    if (!signature)
        return errResult<CheckOutcome>(
            err(ErrorKind::AssetNotFound, "release asset not found: `" + std::string(kChecksumsSignatureAsset) + "`"));
    Error se = readAssetUrl(*signature, "signature", c.checksumsSignatureUrl);
    if (!se.ok())
        return errResult<CheckOutcome>(se);
    const QJsonValue sizeVal = asset->value(QLatin1StringView("size"));
    if (sizeVal.isDouble()) {
        const double d = sizeVal.toDouble();
        if (std::isfinite(d) && d >= 0)
            c.size = static_cast<uint64_t>(d);
    }
    const QJsonValue bodyVal = obj.value(QLatin1StringView("body"));
    const std::string rawNotes = bodyVal.isString() ? json::us(bodyVal.toString()) : std::string();
    c.notes = cleanText(rawNotes, kNotesMaxBytes, true);
    CheckOutcome outcome;
    outcome.candidate = std::move(c);
    return okResult(outcome);
}

// ============================ checksums and verification =======================

std::string releaseSigningPubkeyHex() {
    return kReleaseSigningPubkeyHexConst;
}

std::string sha256Hex(const void* data, size_t len) {
    const QByteArray view = QByteArray::fromRawData(static_cast<const char*>(data), static_cast<qsizetype>(len));
    return bytesToString(QCryptographicHash::hash(view, QCryptographicHash::Sha256).toHex());
}

std::string sha256Hex(const QByteArray& bytes) {
    return sha256Hex(bytes.constData(), static_cast<size_t>(bytes.size()));
}

Result<std::vector<ChecksumEntry>> parseChecksums(const std::string& text) {
    if (!isValidUtf8(text))
        return errResult<std::vector<ChecksumEntry>>(invalidChecksum());
    std::vector<ChecksumEntry> entries;
    size_t pos = 0;
    while (pos <= text.size()) {
        const size_t nl = text.find('\n', pos);
        std::string line = nl == std::string::npos ? text.substr(pos) : text.substr(pos, nl - pos);
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (!line.empty()) {
            if (line.size() < 67 || line.size() > 512)
                return errResult<std::vector<ChecksumEntry>>(invalidChecksum());
            for (size_t i = 0; i < 64; ++i) {
                const unsigned char c = static_cast<unsigned char>(line[i]);
                if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
                    return errResult<std::vector<ChecksumEntry>>(invalidChecksum());
            }
            const std::string sep = line.substr(64, 2);
            if (sep != "  " && sep != " *")
                return errResult<std::vector<ChecksumEntry>>(invalidChecksum());
            const std::string filename = line.substr(66);
            if (filename.empty())
                return errResult<std::vector<ChecksumEntry>>(invalidChecksum());
            for (unsigned char c : filename)
                if (c < 0x20 || c == 0x7F)
                    return errResult<std::vector<ChecksumEntry>>(invalidChecksum());
            for (const auto& e : entries)
                if (e.filename == filename)
                    return errResult<std::vector<ChecksumEntry>>(invalidChecksum());
            entries.push_back(ChecksumEntry{filename, line.substr(0, 64)});
        }
        if (nl == std::string::npos)
            break;
        pos = nl + 1;
    }
    return okResult(entries);
}

Result<QByteArray> downloadAndVerifyWithKey(const Candidate& candidate, HttpTransport& http,
                                            const std::string& pubkeyHex) {
    if (!validAssetFileName(candidate.assetName))
        return errResult<QByteArray>(invalidRelease("invalid asset name"));
    if (candidate.size && *candidate.size > kAssetMaxBytes)
        return errResult<QByteArray>(tooLarge());
    Error e1 = validateDownloadUrl(candidate.assetUrl);
    if (!e1.ok())
        return errResult<QByteArray>(e1);
    Error e2 = validateDownloadUrl(candidate.checksumsUrl);
    if (!e2.ok())
        return errResult<QByteArray>(e2);
    Error e3 = validateDownloadUrl(candidate.checksumsSignatureUrl);
    if (!e3.ok())
        return errResult<QByteArray>(e3);
    std::string keyHex;
    if (!parseSha256Hex(pubkeyHex, keyHex))
        return errResult<QByteArray>(invalidSignature());
    QByteArray pubKey;
    pubKey.reserve(32);
    for (size_t i = 0; i < 64; i += 2)
        pubKey.append(static_cast<char>(std::stoi(keyHex.substr(i, 2), nullptr, 16)));
    ensureSodium();
    auto checksumsRes =
        http.get(candidate.checksumsUrl, "application/octet-stream", kChecksumsMaxBytes, kMetadataTimeoutSecs);
    if (!checksumsRes.ok())
        return errResult<QByteArray>(checksumsRes.error);
    auto sigRes =
        http.get(candidate.checksumsSignatureUrl, "application/octet-stream", kSignatureBytes, kMetadataTimeoutSecs);
    if (!sigRes.ok())
        return errResult<QByteArray>(sigRes.error);
    if (sigRes.value.size() != static_cast<qsizetype>(kSignatureBytes))
        return errResult<QByteArray>(invalidSignature());
    if (crypto_sign_verify_detached(reinterpret_cast<const unsigned char*>(sigRes.value.constData()),
                                    reinterpret_cast<const unsigned char*>(checksumsRes.value.constData()),
                                    static_cast<unsigned long long>(checksumsRes.value.size()),
                                    reinterpret_cast<const unsigned char*>(pubKey.constData())) != 0)
        return errResult<QByteArray>(invalidSignature());
    auto parsed = parseChecksums(bytesToString(checksumsRes.value));
    if (!parsed.ok())
        return errResult<QByteArray>(parsed.error);
    const ChecksumEntry* entry = nullptr;
    for (const auto& item : parsed.value)
        if (item.filename == candidate.assetName) {
            entry = &item;
            break;
        }
    if (!entry)
        return errResult<QByteArray>(
            err(ErrorKind::AssetNotFound, "release asset not found: `" + candidate.assetName + "`"));
    auto payloadRes = http.get(candidate.assetUrl, "application/octet-stream", kAssetMaxBytes, kAssetTimeoutSecs);
    if (!payloadRes.ok())
        return errResult<QByteArray>(payloadRes.error);
    const uint64_t actualSize = static_cast<uint64_t>(payloadRes.value.size());
    if (candidate.size && actualSize != *candidate.size)
        return errResult<QByteArray>(invalidRelease(
            "asset `" + truncateUtf8(candidate.assetName, 128) + "` size mismatch: release metadata says " +
            std::to_string(*candidate.size) + " bytes, downloaded " + std::to_string(actualSize)));
    const std::string actualHex = sha256Hex(payloadRes.value);
    if (!constantTimeEqual(actualHex, entry->digestHex))
        return errResult<QByteArray>(err(ErrorKind::ChecksumMismatch, "checksum mismatch for `" + candidate.assetName +
                                                                          "`: expected " + entry->digestHex + ", got " +
                                                                          actualHex));
    return okResult(payloadRes.value);
}

Result<QByteArray> downloadAndVerify(const Candidate& candidate, HttpTransport& http) {
    return downloadAndVerifyWithKey(candidate, http, kReleaseSigningPubkeyHexConst);
}

// ============================ persistent state =================================

UpdateState loadState(const std::string& path) {
    std::error_code ec;
    const fs::file_status st = fs::symlink_status(toPath(path), ec);
    if (ec || !fs::is_regular_file(st))
        return {};
    const uintmax_t size = fs::file_size(toPath(path), ec);
    if (ec || size > 64u * 1024u)
        return {};
    QByteArray bytes;
    if (!readWholeFile(path, bytes, 64u * 1024u))
        return {};
    QJsonParseError pe{};
    const QJsonDocument doc = QJsonDocument::fromJson(bytes, &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject())
        return {};
    const QJsonObject o = doc.object();
    UpdateState state;
    const auto readOptString = [&](const char* key, std::optional<std::string>& out) -> bool {
        if (!o.contains(QLatin1StringView(key))) {
            out.reset();
            return true;
        }
        const QJsonValue v = o.value(QLatin1StringView(key));
        if (v.isNull() || v.isUndefined()) {
            out.reset();
            return true;
        }
        if (!v.isString())
            return false;
        out = json::us(v.toString());
        return true;
    };
    if (!readOptString("staged_version", state.stagedVersion) ||
        !readOptString("failed_version", state.failedVersion) ||
        !readOptString("applied_version", state.appliedVersion) ||
        !readOptString("pending_version", state.pendingVersion))
        return {};
    if (o.contains(QLatin1StringView("last_checked_unix"))) {
        const QJsonValue v = o.value(QLatin1StringView("last_checked_unix"));
        if (v.isNull() || v.isUndefined()) {
            state.lastCheckedUnix.reset();
        } else if (v.isDouble() && std::isfinite(v.toDouble()) && v.toDouble() >= 0 &&
                   std::floor(v.toDouble()) == v.toDouble()) {
            state.lastCheckedUnix = static_cast<uint64_t>(v.toDouble());
        } else {
            return {};
        }
    }
    if (o.contains(QLatin1StringView("pending_launches"))) {
        const QJsonValue v = o.value(QLatin1StringView("pending_launches"));
        if (v.isDouble() && std::isfinite(v.toDouble()) && v.toDouble() >= 0 &&
            std::floor(v.toDouble()) == v.toDouble() && v.toDouble() <= 4294967295.0) {
            state.pendingLaunches = static_cast<uint32_t>(v.toDouble());
        } else {
            return {};
        }
    }
    return state;
}

Status saveState(const std::string& path, const UpdateState& state) {
    QJsonObject o;
    const auto putOpt = [&](const char* key, const std::optional<std::string>& v) {
        o.insert(QLatin1StringView(key), v ? QJsonValue(QString::fromUtf8(v->data(), static_cast<qsizetype>(v->size())))
                                           : QJsonValue(QJsonValue::Null));
    };
    o.insert(QLatin1StringView("last_checked_unix"), state.lastCheckedUnix
                                                         ? QJsonValue(static_cast<qint64>(*state.lastCheckedUnix))
                                                         : QJsonValue(QJsonValue::Null));
    putOpt("staged_version", state.stagedVersion);
    putOpt("failed_version", state.failedVersion);
    putOpt("applied_version", state.appliedVersion);
    putOpt("pending_version", state.pendingVersion);
    o.insert(QLatin1StringView("pending_launches"), static_cast<int>(state.pendingLaunches));
    const QByteArray json = QJsonDocument(o).toJson(QJsonDocument::Compact);
    const fs::path p = toPath(path);
    const fs::path parent = p.parent_path();
    if (!parent.empty()) {
        std::error_code ec;
        fs::create_directories(parent, ec);
        if (ec)
            return errStatus(ioError("failed to create `" + pathToUtf8(parent) + "`: " + ec.message()));
    }
    const std::string tmp = path + ".tmp";
    Error we = writeNewSynced(tmp, json);
    if (!we.ok())
        return errStatus(we);
    std::error_code ec2;
    fs::rename(toPath(tmp), p, ec2);
    if (ec2) {
        removeNoThrow(tmp);
        return errStatus(ioError("failed to save updater state: " + ec2.message()));
    }
    return okStatus();
}

bool checkDue(const UpdateState& state, uint64_t nowUnix) {
    if (!state.lastCheckedUnix)
        return true;
    if (nowUnix < *state.lastCheckedUnix)
        return false;
    return nowUnix - *state.lastCheckedUnix >= kCheckIntervalSecs;
}

void recordChecked(UpdateState& state, uint64_t nowUnix) {
    state.lastCheckedUnix = nowUnix;
}

// ============================ staging / apply ==================================

std::string stagingPath(const std::string& exe) {
    return exe + ".new";
}
std::string metaPath(const std::string& exe) {
    return exe + ".new.meta";
}
std::string oldPath(const std::string& exe) {
    return exe + ".old";
}
std::string brokenPath(const std::string& exe) {
    return exe + ".broken";
}
std::string partialPath(const std::string& exe) {
    return exe + ".new.part";
}
std::string metaPartialPath(const std::string& exe) {
    return exe + ".new.meta.part";
}

bool isRegularFile(const std::string& path) {
    std::error_code ec;
    const fs::file_status st = fs::symlink_status(toPath(path), ec);
    return !ec && fs::is_regular_file(st);
}

std::optional<std::string> stagedVersionOnDisk(const std::string& exe) {
    const auto meta = readStagedMeta(exe);
    if (!meta)
        return std::nullopt;
    return meta->version.toString();
}

Status ensureWritable(const std::string& exe) {
    if (toPath(exe).filename().empty())
        return errStatus(ioError("`" + exe + "` does not name an executable file"));
    const std::string probe = partialPath(exe);
    removeNoThrow(probe);
    QFile f(QString::fromUtf8(probe.data(), static_cast<qsizetype>(probe.size())));
    if (!f.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
        const QFileDevice::FileError fe = f.error();
        const std::string detail = bytesToString(f.errorString().toUtf8());
        f.close();
        removeNoThrow(probe);
        if (fe == QFileDevice::PermissionsError) {
            const fs::path dir = toPath(exe).parent_path();
            const std::string dirText = dir.empty() ? std::string(".") : pathToUtf8(dir);
            return errStatus(err(ErrorKind::NotWritable,
                                 "install directory is not writable, download the update manually: " + dirText));
        }
        return errStatus(ioError("failed to probe `" + probe + "`: " + detail));
    }
    f.close();
    removeNoThrow(probe);
    return okStatus();
}

Status stageUpdate(const std::string& exe, const Version& version, const std::string& expectedSha256Hex,
                   const QByteArray& bytes) {
    std::string expected;
    if (!parseSha256Hex(expectedSha256Hex, expected))
        return errStatus(invalidChecksum());
    const std::string actual = sha256Hex(bytes);
    if (!constantTimeEqual(actual, expected)) {
        return errStatus(err(ErrorKind::ChecksumMismatch,
                             "checksum mismatch for `update payload`: expected " + expected + ", got " + actual));
    }
    Status writable = ensureWritable(exe);
    if (!writable.ok())
        return writable;
    QJsonObject metaObj;
    metaObj.insert(QLatin1StringView("version"),
                   QString::fromUtf8(version.toString().data(), static_cast<qsizetype>(version.toString().size())));
    metaObj.insert(QLatin1StringView("sha256"),
                   QString::fromLatin1(actual.data(), static_cast<qsizetype>(actual.size())));
    const QByteArray metaJson = QJsonDocument(metaObj).toJson(QJsonDocument::Compact);
    Error me = writeNewSynced(metaPartialPath(exe), metaJson);
    if (!me.ok()) {
        removeStagedFiles(exe);
        return errStatus(me);
    }
    std::error_code ec;
    fs::rename(toPath(metaPartialPath(exe)), toPath(metaPath(exe)), ec);
    if (ec) {
        removeStagedFiles(exe);
        return errStatus(ioError("failed to write staged metadata: " + ec.message()));
    }
    Error pe = writeNewSynced(partialPath(exe), bytes);
    if (!pe.ok()) {
        removeStagedFiles(exe);
        return errStatus(pe);
    }
#ifndef _WIN32
    QFile::setPermissions(QString::fromUtf8(partialPath(exe).data(), static_cast<qsizetype>(partialPath(exe).size())),
                          QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner |
                              QFileDevice::ReadGroup | QFileDevice::ExeGroup | QFileDevice::ReadOther |
                              QFileDevice::ExeOther);
#endif
    std::error_code ec2;
    fs::rename(toPath(partialPath(exe)), toPath(stagingPath(exe)), ec2);
    if (ec2) {
        removeStagedFiles(exe);
        return errStatus(ioError("failed to stage the update payload: " + ec2.message()));
    }
    return okStatus();
}

Result<ApplyOutcome> applyStaged(const std::string& exe, const std::string& currentVersion, const StageSeams* seams) {
    return applyStagedInternal(exe, currentVersion, seams);
}

void cleanupStale(const std::string& exe) {
    removeNoThrow(partialPath(exe));
    removeNoThrow(metaPartialPath(exe));
    if (!pathExistsAny(stagingPath(exe)))
        removeNoThrow(metaPath(exe));
    removeNoThrow(brokenPath(exe));
}

bool versionsMatch(const std::string& a, const std::string& b) {
    auto va = Version::parse(a);
    auto vb = Version::parse(b);
    if (va.ok() && vb.ok())
        return va.value.compare(vb.value) == 0;
    return a == b;
}

ApplyOutcome applyOnStartup(const std::string& exe, const std::string& currentVersion, const std::string& statePath,
                            const StageSeams* seams) {
    UpdateState state = loadState(statePath);
    cleanupStale(exe);
    if (state.pendingVersion) {
        const std::string pending = *state.pendingVersion;
        const bool matches = versionsMatch(pending, currentVersion);
        const bool oldExists = isRegularFile(oldPath(exe));
        if (matches && oldExists && state.pendingLaunches >= kUnconfirmedLaunchLimit) {
            if (rollbackUnconfirmedInternal(exe, statePath, seams)) {
                ApplyOutcome out;
                out.kind = ApplyKind::RolledBack;
                out.version = pending;
                return out;
            }
            state = loadState(statePath);
            if (!isRegularFile(exe)) {
                state.pendingVersion.reset();
                state.pendingLaunches = 0;
                state.failedVersion = pending;
                state.stagedVersion.reset();
                state.appliedVersion.reset();
                saveState(statePath, state);
                ApplyOutcome out;
                out.kind = ApplyKind::Rejected;
                out.reason = "failed to roll back update to " + pending + "; previous executable remains at `" +
                             oldPath(exe) + "`; copy it back to `" + exe + "` to restore CppTerm";
                return out;
            }
            if (state.pendingVersion && versionsMatch(*state.pendingVersion, currentVersion) &&
                !isRegularFile(oldPath(exe))) {
                state.pendingVersion.reset();
                state.pendingLaunches = 0;
                saveState(statePath, state);
            }
        } else if (matches && oldExists) {
            if (state.pendingLaunches < std::numeric_limits<uint32_t>::max())
                ++state.pendingLaunches;
            saveState(statePath, state);
        } else if (matches && !oldExists) {
            state.pendingVersion.reset();
            state.pendingLaunches = 0;
            saveState(statePath, state);
        } else if (!matches) {
            state.pendingVersion.reset();
            state.pendingLaunches = 0;
            saveState(statePath, state);
        }
    }
    const bool hadStaged = pathExistsAny(stagingPath(exe));
    if (hadStaged) {
        const auto meta = readStagedMeta(exe);
        if (meta && state.failedVersion && versionsMatch(*state.failedVersion, meta->version.toString())) {
            ApplyOutcome out;
            out.kind = ApplyKind::Rejected;
            out.reason = "a previous attempt failed; choose Restart now to retry";
            return out;
        }
    }
    Result<ApplyOutcome> res = applyStagedInternal(exe, currentVersion, seams);
    if (res.ok()) {
        ApplyOutcome out = res.value;
        if (out.kind == ApplyKind::Applied) {
            state.stagedVersion.reset();
            state.failedVersion.reset();
            state.appliedVersion = out.version;
            state.pendingVersion = out.version;
            state.pendingLaunches = 0;
            saveState(statePath, state);
            return out;
        }
        if (out.kind == ApplyKind::Rejected && hadStaged) {
            state.stagedVersion.reset();
            state.failedVersion.reset();
            saveState(statePath, state);
        }
        return out;
    }
    if (hadStaged) {
        const auto meta = readStagedMeta(exe);
        if (meta) {
            state.failedVersion = meta->version.toString();
            saveState(statePath, state);
        }
    }
    ApplyOutcome out;
    out.kind = ApplyKind::Rejected;
    out.reason = res.error.message;
    return out;
}

bool rollbackUnconfirmed(const std::string& exe, const std::string& statePath, const StageSeams* seams) {
    return rollbackUnconfirmedInternal(exe, statePath, seams);
}

void confirmHealthy(const std::string& exe, const std::string& currentVersion, const std::string& statePath) {
    if (!isRegularFile(exe))
        return;
    UpdateState state = loadState(statePath);
    const bool pendingMatches = state.pendingVersion && versionsMatch(*state.pendingVersion, currentVersion);
    if (pendingMatches) {
        removeNoThrow(oldPath(exe));
        cleanupStale(exe);
        state.pendingVersion.reset();
        state.pendingLaunches = 0;
        state.failedVersion.reset();
        saveState(statePath, state);
    } else {
        cleanupStale(exe);
    }
}

Status restartInto(const std::string& exe, const std::vector<std::string>& args) {
    QStringList qargs;
    for (const auto& a : args)
        qargs << QString::fromUtf8(a.data(), static_cast<qsizetype>(a.size()));
    const bool ok = QProcess::startDetached(QString::fromUtf8(exe.data(), static_cast<qsizetype>(exe.size())), qargs,
                                            QDir::currentPath());
    if (!ok)
        return errStatus(ioError("failed to launch updated executable `" + exe + "`"));
    return okStatus();
}

// ============================ text helpers =====================================

std::string truncateUtf8(const std::string& input, size_t maxBytes) {
    if (input.size() <= maxBytes)
        return input;
    size_t used = 0;
    size_t i = 0;
    while (i < input.size()) {
        const unsigned char c = static_cast<unsigned char>(input[i]);
        size_t len = 1;
        if ((c & 0xE0) == 0xC0)
            len = 2;
        else if ((c & 0xF0) == 0xE0)
            len = 3;
        else if ((c & 0xF8) == 0xF0)
            len = 4;
        if (i + len > input.size())
            len = 1;
        if (used + len > maxBytes)
            break;
        used += len;
        i += len;
    }
    return input.substr(0, used);
}

std::string cleanText(const std::string& input, size_t maxBytes, bool keepWhitespace) {
    const QString s = QString::fromUtf8(input.data(), static_cast<qsizetype>(input.size()));
    const QVector<uint> points = s.toUcs4();
    std::string out;
    bool pendingSpace = false;
    for (const uint cp : points) {
        if (cp == '\r')
            continue;
        if (isControl(cp)) {
            if (keepWhitespace) {
                if (cp == '\n' || cp == '\t') {
                    if (out.size() + 1 > maxBytes)
                        break;
                    out.push_back(static_cast<char>(cp));
                }
            } else if (isUnicodeSpace(cp)) {
                pendingSpace = true;
            }
            continue;
        }
        if (!keepWhitespace && isUnicodeSpace(cp)) {
            pendingSpace = true;
            continue;
        }
        if (pendingSpace) {
            pendingSpace = false;
            if (out.size() + 1 > maxBytes)
                break;
            if (!out.empty())
                out.push_back(' ');
        }
        const size_t need = utf8EncodedLength(cp);
        if (out.size() + need > maxBytes)
            break;
        appendCodePoint(out, cp);
    }
    return out;
}

std::string notesPreview(const std::string& notes) {
    QString s = QString::fromUtf8(notes.data(), static_cast<qsizetype>(notes.size())).trimmed();
    if (s.isEmpty())
        return {};
    const QStringList lines = s.split(QLatin1Char('\n'));
    const int maxLines = 8;
    bool cut = false;
    QStringList kept;
    for (int i = 0; i < lines.size(); ++i) {
        if (i >= maxLines) {
            cut = true;
            break;
        }
        kept << lines.at(i);
    }
    QString out = kept.join(QLatin1Char('\n'));
    const int maxChars = 600;
    if (out.size() > maxChars) {
        out = out.left(maxChars);
        cut = true;
    }
    if (cut)
        out += QChar(0x2026);
    return json::us(out);
}

}  // namespace cppterm::updater
