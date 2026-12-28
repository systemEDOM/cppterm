#include "models/model.h"
#include <QUuid>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <iomanip>
#include <sstream>

namespace {
const int64_t T_NOV_18 = 1794960000000LL;
const int64_t T_DEC_02 = 1796169600000LL;
const int64_t T_DEC_08 = 1796688000000LL;
const int64_t T_DEC_14 = 1797206400000LL;
const int64_t T_DEC_20 = 1797724800000LL;
const int64_t T_DEC_23 = 1797984000000LL;
}  // namespace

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

DemoData DemoData::seed() {
    DemoData d;
    auto group = [&](const std::string& id, const std::string& name, int order, int64_t t) {
        d.groups.push_back(Group{id, name, order, t, t});
    };
    group("g-prod", "Production", 0, T_NOV_18);
    group("g-stage", "Staging", 1, T_NOV_18);
    group("g-infra", "Infrastructure", 2, T_NOV_18);
    group("g-data", "Data", 3, T_DEC_02);
    group("g-personal", "Personal", 4, T_DEC_08);

    auto key = [&](const std::string& id, const std::string& name, const std::string& type, const std::string& fp,
                   const std::string& pub, bool pass, int64_t t) {
        d.keys.push_back(SshKey{id, name, type, fp, pub, pass, t, t, {}, {}});
    };
    key("k-prod", "prod-deploy", "ssh-ed25519", fps::KEY_PROD_DEPLOY,
        keyPublic("OMq7xR2mVk9sTb4tYw1sHd8jF3aGuE6iXoK2rM", "deploy@cppterm"), true, T_NOV_18);
    key("k-staging", "staging-ci", "ssh-ed25519", fps::KEY_STAGING_CI,
        keyPublic("8mWq3xNz6kTb1sYw9rHd4jF2aGuE7iXoK5rM3n", "ci@staging"), false, T_DEC_02);
    key("k-ops", "ops-ed25519", "ssh-ed25519", fps::KEY_OPS,
        keyPublic("5rVp8xQm2kTz4sNb7wHd9jF1aGuE3iXoK6rM8n", "ops@cppterm"), true, T_DEC_08);
    key("k-legacy", "legacy-rsa-4096", "ssh-rsa", fps::KEY_LEGACY_RSA,
        "ssh-rsa "
        "AAAAB3NzaC1yc2EAAAADAQABAAACAQC7demoOnlySyntheticKeyMaterialForPrototype00000000000000000000000000000000000000"
        "00000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"
        "00000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"
        "00000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"
        "00000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"
        "00000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"
        "00000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"
        "00000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"
        "000000 legacy@cppterm",
        true, T_NOV_18);

    auto host = [&](const std::string& id, const std::string& label, const std::string& hostname, int port,
                    const std::string& user, const std::string& auth, std::optional<std::string> keyId,
                    const std::string& groupId, std::vector<std::string> tags, bool fav, const std::string& notes,
                    int64_t t) {
        Host h;
        h.id = id;
        h.label = label;
        h.hostname = hostname;
        h.port = port;
        h.username = user;
        h.auth_method = auth;
        h.key_id = keyId;
        h.group_id = groupId;
        h.tags = std::move(tags);
        h.favorite = fav;
        h.notes = notes;
        h.created_at = t;
        h.updated_at = t;
        d.hosts.push_back(std::move(h));
    };
    host("h-prod-web-01", "prod-web-01", "10.24.8.11", 22, "deploy", "key", "k-prod", "g-prod",
         {"web", "nginx", "eu-west"}, true,
         "Primary edge node behind the EU load balancer. nginx + api-blue/api-green containers.", T_NOV_18);
    host("h-prod-web-02", "prod-web-02", "10.24.8.12", 22, "deploy", "key", "k-prod", "g-prod",
         {"web", "nginx", "eu-west"}, true, "Secondary edge node. Drains traffic during deploys from prod-web-01.",
         T_DEC_02);
    host("h-prod-db-primary", "prod-db-primary", "10.24.9.20", 2222, "dba", "password", std::nullopt, "g-prod",
         {"postgres", "primary"}, true,
         "PostgreSQL 16 primary. Reach through bastion-eu; never expose port 5432 publicly.", T_NOV_18);
    host("h-staging-api", "staging-api", "staging.api.internal", 22, "ubuntu", "key", "k-staging", "g-stage",
         {"api", "docker"}, false, "Staging runs the same compose stack as production, one release ahead.", T_DEC_08);
    host("h-bastion-eu", "bastion-eu", "bastion.eu.cppterm.dev", 22, "ops", "key", "k-ops", "g-infra",
         {"jump", "bastion"}, true, "Jump host for the 10.24.0.0/16 network. Audit log lives in /var/log/auth.log.",
         T_NOV_18);
    host("h-metrics-01", "metrics-01", "10.24.30.5", 22, "monitoring", "password", std::nullopt, "g-infra",
         {"grafana", "prometheus"}, false, "Prometheus + Grafana. First connection needs host-key confirmation.",
         T_DEC_14);
    host("h-ci-runner-03", "ci-runner-03", "10.30.4.3", 22, "runner", "key", "k-staging", "g-stage", {"ci", "build"},
         false, "Ephemeral build runner. Its host key was recently reinstalled.", T_DEC_14);
    host("h-backup-vault", "backup-vault", "10.24.40.9", 22, "backup", "key", "k-ops", "g-data", {"restic", "s3"},
         false, "Restic repository host. Nightly snapshots start at 02:15 UTC.", T_DEC_20);
    host("h-pi-lab", "pi-lab", "192.168.1.42", 22, "pi", "password", std::nullopt, "g-personal", {"homelab", "arm64"},
         false, "Home lab node: Pi-hole and a tiny Gitea mirror.", T_DEC_23);

    auto known = [&](const std::string& id, const std::string& hostname, int port, const std::string& type,
                     const std::string& fp, int64_t added) {
        d.known_hosts.push_back(KnownHost{id, hostname, port, type, synthPublicKey(type, fp, hostname), fp, added});
    };
    known("kh-prod-web-01", "10.24.8.11", 22, "ssh-ed25519", fps::PROD_WEB_01, T_NOV_18);
    known("kh-prod-web-02", "10.24.8.12", 22, "ssh-ed25519", fps::PROD_WEB_02, T_DEC_02);
    known("kh-db-primary", "10.24.9.20", 2222, "ecdsa-sha2-nistp256", fps::DB_PRIMARY, T_NOV_18);
    known("kh-staging-api", "staging.api.internal", 22, "ssh-ed25519", fps::STAGING_API, T_DEC_08);
    known("kh-bastion", "bastion.eu.cppterm.dev", 22, "ssh-ed25519", fps::BASTION, T_NOV_18);
    known("kh-ci-runner", "10.30.4.3", 22, "ssh-ed25519", fps::CI_RUNNER, T_DEC_14);

    auto snippet = [&](const std::string& id, const std::string& name, const std::string& cmd, const std::string& desc,
                       int64_t t) {
        d.snippets.push_back(Snippet{id, name, cmd, desc, t, t});
    };
    snippet("sn-du", "Disk usage by directory", "du -xh --max-depth=1 / | sort -rh | head -20",
            "Find the largest directories without leaving the filesystem.", T_DEC_08);
    snippet("sn-docker", "Docker container health", "docker ps --format 'table {{.Names}}\\t{{.Status}}\\t{{.Ports}}'",
            "List running containers with status and published ports.", T_DEC_08);
    snippet("sn-api", "API service journal", "sudo journalctl -u cppterm-api -n 40 --no-pager",
            "Last 40 log lines from the API unit.", T_DEC_14);
    snippet("sn-who", "Active SSH sessions", "who; ss -tnp | grep ':22'",
            "Who is logged in and which SSH sockets are open.", T_DEC_20);
    snippet("sn-restart", "Restart API service",
            "sudo systemctl restart cppterm-api && systemctl is-active cppterm-api",
            "Roll the API unit and confirm it came back.", T_DEC_20);

    auto fwd = [&](const std::string& id, const std::string& hostId, const std::string& name, const std::string& kind,
                   const std::string& bindHost, int bindPort, std::optional<std::string> th, std::optional<int> tp,
                   bool autoStart, int64_t t) {
        PortForward f;
        f.id = id;
        f.host_id = hostId;
        f.name = name;
        f.kind = kind;
        f.bind_host = bindHost;
        f.bind_port = bindPort;
        f.target_host = th;
        f.target_port = tp;
        f.auto_start = autoStart;
        f.created_at = t;
        f.updated_at = t;
        d.forwards.push_back(f);
    };
    fwd("f-grafana", "h-bastion-eu", "Grafana dashboard", "local", "127.0.0.1", 3000, "10.24.30.5", 3000, true,
        T_DEC_08);
    fwd("f-postgres", "h-bastion-eu", "Postgres primary", "local", "127.0.0.1", 5433, "10.24.9.20", 5432, false,
        T_DEC_02);
    fwd("f-staging", "h-staging-api", "Staging API", "local", "127.0.0.1", 8080, "localhost", 8080, true, T_DEC_14);
    fwd("f-registry", "h-ci-runner-03", "Registry callback", "remote", "127.0.0.1", 9000, "localhost", 5000, false,
        T_DEC_14);
    fwd("f-socks", "h-bastion-eu", "SOCKS proxy", "dynamic", "127.0.0.1", 1080, std::nullopt, std::nullopt, false,
        T_DEC_20);
    d.mismatch_hosts = {"ci-runner-03"};
    return d;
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
        fileE("cppterm-export-2026-12-25.rustyterm", FileKind::Archive, 42800, "25 Dec 2026"),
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

static std::string lowerAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    return s;
}
std::string normalizeHostname(const std::string& h) {
    std::string s = h;
    while (!s.empty() && std::isspace((unsigned char)s.front()))
        s.erase(s.begin());
    while (!s.empty() && std::isspace((unsigned char)s.back()))
        s.pop_back();
    if (s.size() >= 2 && s.front() == '[' && s.back() == ']')
        s = s.substr(1, s.size() - 2);
    if (!s.empty() && s.back() == '.')
        s.pop_back();
    return lowerAscii(s);
}
std::string hostNaturalKey(const std::string& hostname, int port, const std::string& username) {
    std::string u = username;
    while (!u.empty() && std::isspace((unsigned char)u.front()))
        u.erase(u.begin());
    while (!u.empty() && std::isspace((unsigned char)u.back()))
        u.pop_back();
    return normalizeHostname(hostname) + "|" + std::to_string(port) + "|" + lowerAscii(u);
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
