#include "models/model.h"
#include "core/text_util.h"
#include <QUuid>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <iomanip>
#include <sstream>

using cppterm::lowerAscii;
using cppterm::trim;

std::string synthFingerprint(const std::string& seed) {
    static const char* A = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
    uint64_t state = 0xcbf29ce484222325ULL;
    for (unsigned char c : seed) {
        state ^= c;
        state *= 0x00000100000001b3ULL;
    }
    std::string out = "SHA256:";
    for (int i = 0; i < 43; ++i) {
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        out.push_back(A[(state >> 33) % 62]);
    }
    return out;
}

std::string synthPublicKey(const std::string& key_type, const std::string& seed, const std::string& comment) {
    std::string blob = synthFingerprint(seed);
    if (blob.rfind("SHA256:", 0) == 0)
        blob = blob.substr(7);
    if (blob.size() > 43)
        blob.resize(43);
    return key_type + " AAAAC3NzaC1lZDI1NTE5AAAAI" + blob + " " + comment;
}

std::string keyPublic(const std::string& blob, const std::string& comment) {
    return "ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAI" + blob + " " + comment;
}

const Group* DemoData::groupById(const std::string& id) const {
    for (auto& g : groups)
        if (g.id == id)
            return &g;
    return nullptr;
}
const SshKey* DemoData::keyById(const std::string& id) const {
    for (auto& k : keys)
        if (k.id == id)
            return &k;
    return nullptr;
}
const Host* DemoData::hostById(const std::string& id) const {
    for (auto& h : hosts)
        if (h.id == id)
            return &h;
    return nullptr;
}
Host* DemoData::hostById(const std::string& id) {
    for (auto& h : hosts)
        if (h.id == id)
            return &h;
    return nullptr;
}
const Host* DemoData::hostByLabel(const std::string& label) const {
    for (auto& h : hosts)
        if (h.label == label)
            return &h;
    return nullptr;
}
std::string DemoData::groupName(const std::optional<std::string>& id) const {
    if (!id)
        return "";
    auto* g = groupById(*id);
    return g ? g->name : "";
}
std::string DemoData::keyName(const std::optional<std::string>& id) const {
    if (!id)
        return "";
    auto* k = keyById(*id);
    return k ? k->name : "";
}
const KnownHost* DemoData::knownFor(const std::string& hostname, int port) const {
    for (auto& k : known_hosts) {
        if (k.port == port) {
            std::string a = k.hostname, b = hostname;
            std::transform(a.begin(), a.end(), a.begin(), [](unsigned char c) { return (char)std::tolower(c); });
            std::transform(b.begin(), b.end(), b.begin(), [](unsigned char c) { return (char)std::tolower(c); });
            if (a == b)
                return &k;
        }
    }
    return nullptr;
}
DemoData::PresentedKey DemoData::presentedKey(const std::string& label, const std::string& hostname, int port) const {
    for (auto& m : mismatch_hosts)
        if (m == label)
            return {"ssh-ed25519", fps::CI_RUNNER_CHANGED,
                    synthPublicKey("ssh-ed25519", fps::CI_RUNNER_CHANGED, hostname)};
    if (auto* k = knownFor(hostname, port))
        return {k->key_type, k->fingerprint_sha256, k->public_key};
    std::string fp = synthFingerprint(hostname + ":" + std::to_string(port));
    return {"ssh-ed25519", fp, synthPublicKey("ssh-ed25519", fp, hostname + ":" + std::to_string(port))};
}

FileKind kindForName(const std::string& name) {
    std::string n = name;
    std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    auto ends = [&](const char* s) {
        size_t sl = std::strlen(s);
        return n.size() >= sl && n.compare(n.size() - sl, sl, s) == 0;
    };
    if (ends(".sh"))
        return FileKind::Script;
    if (ends(".conf") || ends(".yml") || ends(".yaml") || ends(".toml") || ends(".ini"))
        return FileKind::Config;
    if (ends(".md") || ends(".txt") || ends(".log") || ends(".csv") || ends(".sums"))
        return FileKind::Markdown;
    if (ends(".tar.gz") || ends(".tgz") || ends(".zip"))
        return FileKind::Archive;
    if (ends(".png") || ends(".svg") || ends(".jpg"))
        return FileKind::Image;
    return FileKind::File;
}

static FileEntry dirE(const std::string& n, const std::string& m) {
    return FileEntry{n, FileKind::Dir, 0, m};
}
static FileEntry fileE(const std::string& n, FileKind k, uint64_t s, const std::string& m) {
    return FileEntry{n, k, s, m};
}

std::map<std::string, std::vector<FileEntry>> localDirs() {
    std::map<std::string, std::vector<FileEntry>> m;
    m["/"] = {dirE("Users", "12 Nov 2026")};
    m["/Users"] = {dirE("you", "12 Nov 2026")};
    m["/Users/you"] = {dirE("Desktop", "24 Dec 2026"), dirE("Documents", "24 Dec 2026"),
                       dirE("Downloads", "25 Dec 2026")};
    m["/Users/you/Desktop"] = {};
    m["/Users/you/Documents"] = {
        fileE("runbook-ssh-keys.md", FileKind::Markdown, 9420, "21 Dec 2026"),
        fileE("cppterm-export-2026-12-25.cppterm", FileKind::Archive, 42800, "25 Dec 2026"),
        fileE("team-onboarding.md", FileKind::Markdown, 14208, "14 Dec 2026"),
    };
    m["/Users/you/Downloads"] = {
        fileE("prod-backup-2026-12-20.tar.gz", FileKind::Archive, 48200000, "20 Dec 2026"),
        fileE("hosts-inventory.csv", FileKind::Markdown, 2412, "22 Dec 2026"),
        fileE("incident-2026-12-18.log", FileKind::Markdown, 319488, "18 Dec 2026"),
        fileE("logo-mark.svg", FileKind::Image, 1840, "09 Dec 2026"),
        fileE("cppterm-release-notes.md", FileKind::Markdown, 6246, "24 Dec 2026"),
    };
    return m;
}

std::map<std::string, std::vector<FileEntry>> remoteDirs() {
    std::map<std::string, std::vector<FileEntry>> m;
    m["/"] = {dirE("home", "18 Nov 2026")};
    m["/home"] = {dirE("deploy", "18 Nov 2026")};
    m["/home/deploy"] = {
        dirE("logs", "25 Dec 2026"),
        dirE("releases", "23 Dec 2026"),
        dirE("scripts", "20 Dec 2026"),
        dirE("tmp", "25 Dec 2026"),
        fileE("backup-2026-12-24.tar.gz", FileKind::Archive, 212336640, "24 Dec 2026"),
        fileE("deploy.sh", FileKind::Script, 4182, "20 Dec 2026"),
        fileE("docker-compose.yml", FileKind::Config, 2874, "23 Dec 2026"),
        fileE("nginx.conf", FileKind::Config, 5912, "18 Dec 2026"),
        fileE("notes.md", FileKind::Markdown, 3108, "23 Dec 2026"),
    };
    m["/home/deploy/releases"] = {
        dirE("v0.2.0", "23 Dec 2026"),
        dirE("v0.1.9", "02 Dec 2026"),
        fileE("CHANGELOG.md", FileKind::Markdown, 12640, "23 Dec 2026"),
    };
    m["/home/deploy/releases/v0.2.0"] = {
        fileE("SHA256SUMS", FileKind::Markdown, 1104, "23 Dec 2026"),
        fileE("cppterm-api", FileKind::Binary, 38240256, "23 Dec 2026"),
        fileE("web-dist.tar.gz", FileKind::Archive, 8912000, "23 Dec 2026"),
    };
    m["/home/deploy/scripts"] = {
        fileE("deploy.sh", FileKind::Script, 5632, "20 Dec 2026"),
        fileE("healthcheck.sh", FileKind::Script, 1946, "14 Dec 2026"),
        fileE("rotate-logs.sh", FileKind::Script, 2208, "08 Dec 2026"),
    };
    m["/home/deploy/logs"] = {
        fileE("access.log", FileKind::Markdown, 19084288, "25 Dec 2026"),
        fileE("deploy.log", FileKind::Markdown, 45875, "23 Dec 2026"),
        fileE("error.log", FileKind::Markdown, 2203648, "25 Dec 2026"),
    };
    m["/home/deploy/tmp"] = {};
    return m;
}

std::string formatSize(uint64_t bytes) {
    char buf[64];
    double b = (double)bytes;
    const double K = 1024.0;
    if (b >= K * K * K)
        std::snprintf(buf, sizeof buf, "%.1f GB", b / (K * K * K));
    else if (b >= K * K)
        std::snprintf(buf, sizeof buf, "%.1f MB", b / (K * K));
    else if (b >= K)
        std::snprintf(buf, sizeof buf, "%.1f KB", b / K);
    else
        std::snprintf(buf, sizeof buf, "%llu B", (unsigned long long)bytes);
    return buf;
}

std::string formatDate(int64_t ms) {
    static const char* MONTHS[12] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                     "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    int64_t days = ms >= 0 ? ms / 86400000LL : -((-ms + 86399999LL) / 86400000LL);
    int64_t z = days + 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    int64_t doe = z - era * 146097;
    int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t y = yoe + era * 400;
    int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int64_t mp = (5 * doy + 2) / 153;
    int64_t dd = doy - (153 * mp + 2) / 5 + 1;
    int64_t mm = mp + (mp < 10 ? 3 : -9);
    if (mm <= 2)
        ++y;
    char buf[64];
    std::snprintf(buf, sizeof buf, "%lld %s %lld", (long long)dd, MONTHS[std::clamp<int64_t>(mm - 1, 0, 11)],
                  (long long)y);
    return buf;
}

int64_t nowMillis() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

std::string newUuid() {
    return QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString();
}

std::string normalizeHostname(const std::string& h) {
    std::string s = trim(h);
    if (s.size() >= 2 && s.front() == '[' && s.back() == ']')
        s = s.substr(1, s.size() - 2);
    if (!s.empty() && s.back() == '.')
        s.pop_back();
    return lowerAscii(s);
}
std::string hostNaturalKey(const std::string& hostname, int port) {
    return normalizeHostname(hostname) + "|" + std::to_string(port);
}
std::string hostIdentityNaturalKey(const std::string& hostId, const std::string& username) {
    return hostId + "|" + lowerAscii(trim(username));
}
const HostIdentity* Host::defaultIdentity() const {
    for (const auto& i : identities)
        if (i.is_default)
            return &i;
    return identities.empty() ? nullptr : &identities.front();
}
HostIdentity* Host::defaultIdentity() {
    for (auto& i : identities)
        if (i.is_default)
            return &i;
    return identities.empty() ? nullptr : &identities.front();
}
const HostIdentity* Host::identityById(const std::string& id) const {
    for (const auto& i : identities)
        if (i.id == id)
            return &i;
    return nullptr;
}
HostIdentity* Host::identityById(const std::string& id) {
    for (auto& i : identities)
        if (i.id == id)
            return &i;
    return nullptr;
}
const HostIdentity* Host::identityByUsername(const std::string& username) const {
    std::string key = lowerAscii(trim(username));
    for (const auto& i : identities)
        if (lowerAscii(trim(i.username)) == key)
            return &i;
    return nullptr;
}
HostIdentity* Host::identityByUsername(const std::string& username) {
    std::string key = lowerAscii(trim(username));
    for (auto& i : identities)
        if (lowerAscii(trim(i.username)) == key)
            return &i;
    return nullptr;
}
std::string hostTargetFull(const std::string& hostname, int port, const std::string& username) {
    return username + "@" + hostname + ":" + std::to_string(port);
}
std::string hostTarget(const std::string& hostname, int port, const std::string& username) {
    if (port == 22)
        return username + "@" + hostname;
    return username + "@" + hostname + ":" + std::to_string(port);
}
std::string authMethodName(const std::string& m) {
    return m;
}
