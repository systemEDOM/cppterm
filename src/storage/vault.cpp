#include "storage/vault.h"
#include <sodium.h>
#include <sqlite3.h>
#ifdef _WIN32
#include <windows.h>
#include <wincred.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>
#include <cstdlib>
#include <cerrno>
#endif
#include <filesystem>
#include <cstring>
#include <cstdio>
#include <fstream>
#include <ctime>

namespace fs = std::filesystem;

namespace cppterm {

namespace {
#ifdef _WIN32
constexpr const char* kCredStoreUnavailable = "Windows Credential Manager is unavailable.";
constexpr const char* kDeviceUnlockDisabled = "Windows unlock isn't enabled for this vault.";
constexpr const char* kDeviceUnlockFailed = "Windows couldn't unlock the vault. Enter your master password.";
#else
constexpr const char* kCredStoreUnavailable = "The per-user credential store is unavailable.";
constexpr const char* kDeviceUnlockDisabled = "Device unlock isn't enabled for this vault.";
constexpr const char* kDeviceUnlockFailed =
    "The saved device key couldn't unlock the vault. Enter your master password.";
#endif
bool g_sodium = false;
void ensureSodium() {
    if (!g_sodium) {
        sodium_init();
        g_sodium = true;
    }
}

struct Stmt {
    sqlite3_stmt* s = nullptr;
    Stmt(sqlite3* db, const char* sql) { sqlite3_prepare_v2(db, sql, -1, &s, nullptr); }
    ~Stmt() {
        if (s)
            sqlite3_finalize(s);
    }
    operator sqlite3_stmt*() const { return s; }
    bool ok() const { return s != nullptr; }
    void bindText(int i, const std::string& v) { sqlite3_bind_text(s, i, v.c_str(), (int)v.size(), SQLITE_TRANSIENT); }
    void bindBlob(int i, const std::vector<uint8_t>& v) {
        if (v.empty())
            sqlite3_bind_blob(s, i, "", 0, SQLITE_TRANSIENT);
        else
            sqlite3_bind_blob(s, i, v.data(), (int)v.size(), SQLITE_TRANSIENT);
    }
    void bindOptText(int i, const std::optional<std::string>& v) {
        if (v)
            bindText(i, *v);
        else
            sqlite3_bind_null(s, i);
    }
    void bindOptBlob(int i, const std::vector<uint8_t>& v, bool present) {
        if (present)
            bindBlob(i, v);
        else
            sqlite3_bind_null(s, i);
    }
    void bindInt(int i, int64_t v) { sqlite3_bind_int64(s, i, v); }
    std::string text(int i) const {
        auto* p = (const char*)sqlite3_column_text(s, i);
        return p ? std::string(p, sqlite3_column_bytes(s, i)) : "";
    }
    std::vector<uint8_t> blob(int i) const {
        auto* p = (const uint8_t*)sqlite3_column_blob(s, i);
        int n = sqlite3_column_bytes(s, i);
        return p && n > 0 ? std::vector<uint8_t>(p, p + n) : std::vector<uint8_t>{};
    }
    bool step() { return sqlite3_step(s) == SQLITE_ROW; }
    bool done() {
        int rc = sqlite3_step(s);
        return rc == SQLITE_DONE;
    }
};

#ifdef _WIN32
std::wstring wide(const std::string& s) {
    if (s.empty())
        return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}
std::string narrow(const std::wstring& w) {
    if (w.empty())
        return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}
#endif

const char* SCHEMA_SQL = R"SQL(
CREATE TABLE vault_meta (
    id                   INTEGER PRIMARY KEY CHECK (id = 1),
    vault_id             TEXT    NOT NULL UNIQUE,
    kdf_algorithm        TEXT    NOT NULL CHECK (kdf_algorithm = 'argon2id'),
    kdf_memory_kib       INTEGER NOT NULL CHECK (kdf_memory_kib BETWEEN 8 AND 2097152),
    kdf_iterations       INTEGER NOT NULL CHECK (kdf_iterations BETWEEN 1 AND 64),
    kdf_parallelism      INTEGER NOT NULL CHECK (kdf_parallelism BETWEEN 1 AND 8),
    kdf_salt             BLOB    NOT NULL CHECK (length(kdf_salt) = 16),
    wrapped_dek          BLOB    NOT NULL CHECK (length(wrapped_dek) >= 41),
    keychain_wrapped_dek BLOB    NULL CHECK (keychain_wrapped_dek IS NULL OR length(keychain_wrapped_dek) >= 41),
    keychain_enabled     INTEGER NOT NULL DEFAULT 0 CHECK (keychain_enabled IN (0, 1)),
    created_at           INTEGER NOT NULL,
    updated_at           INTEGER NOT NULL,
    CHECK (keychain_enabled = 0 OR keychain_wrapped_dek IS NOT NULL)
);
CREATE TABLE groups (
    id         TEXT    PRIMARY KEY,
    name       TEXT    NOT NULL,
    name_key   TEXT    NOT NULL UNIQUE,
    sort_order INTEGER NOT NULL DEFAULT 0,
    created_at INTEGER NOT NULL,
    updated_at INTEGER NOT NULL
);
CREATE TABLE ssh_keys (
    id                  TEXT    PRIMARY KEY,
    name                TEXT    NOT NULL,
    key_type            TEXT    NOT NULL,
    fingerprint_sha256  TEXT    NOT NULL UNIQUE,
    public_key          TEXT    NOT NULL,
    has_passphrase      INTEGER NOT NULL CHECK (has_passphrase IN (0, 1)),
    private_key_sealed  BLOB    NOT NULL CHECK (length(private_key_sealed) >= 41),
    passphrase_sealed   BLOB    NULL CHECK (passphrase_sealed IS NULL OR length(passphrase_sealed) >= 41),
    created_at          INTEGER NOT NULL,
    updated_at          INTEGER NOT NULL,
    CHECK ((has_passphrase = 1) = (passphrase_sealed IS NOT NULL))
);
CREATE TABLE hosts (
    id              TEXT    PRIMARY KEY,
    label           TEXT    NOT NULL,
    hostname        TEXT    NOT NULL,
    port            INTEGER NOT NULL CHECK (port BETWEEN 1 AND 65535),
    username        TEXT    NOT NULL,
    auth_method     TEXT    NOT NULL CHECK (auth_method IN ('password', 'key', 'agent')),
    key_id          TEXT    NULL REFERENCES ssh_keys(id) ON DELETE RESTRICT,
    group_id        TEXT    NULL REFERENCES groups(id) ON DELETE SET NULL,
    tags            TEXT    NOT NULL DEFAULT '[]',
    favorite        INTEGER NOT NULL DEFAULT 0 CHECK (favorite IN (0, 1)),
    notes           TEXT    NOT NULL DEFAULT '',
    password_sealed BLOB    NULL CHECK (password_sealed IS NULL OR length(password_sealed) >= 41),
    natural_key     TEXT    NOT NULL UNIQUE,
    created_at      INTEGER NOT NULL,
    updated_at      INTEGER NOT NULL,
    CHECK ((auth_method = 'key') = (key_id IS NOT NULL)),
    CHECK (password_sealed IS NULL OR auth_method = 'password')
);
CREATE INDEX idx_hosts_group ON hosts(group_id);
CREATE INDEX idx_hosts_key   ON hosts(key_id);
CREATE TABLE known_hosts (
    id                 TEXT    PRIMARY KEY,
    hostname           TEXT    NOT NULL,
    port               INTEGER NOT NULL CHECK (port BETWEEN 1 AND 65535),
    key_type           TEXT    NOT NULL,
    public_key         TEXT    NOT NULL,
    fingerprint_sha256 TEXT    NOT NULL,
    natural_key        TEXT    NOT NULL UNIQUE,
    added_at           INTEGER NOT NULL
);
CREATE TABLE snippets (
    id          TEXT    PRIMARY KEY,
    name        TEXT    NOT NULL,
    name_key    TEXT    NOT NULL UNIQUE,
    command     TEXT    NOT NULL,
    description TEXT    NOT NULL DEFAULT '',
    created_at  INTEGER NOT NULL,
    updated_at  INTEGER NOT NULL
);
CREATE TABLE port_forwards (
    id          TEXT    PRIMARY KEY,
    host_id     TEXT    NOT NULL REFERENCES hosts(id) ON DELETE CASCADE,
    name        TEXT    NOT NULL,
    kind        TEXT    NOT NULL CHECK (kind IN ('local', 'remote', 'dynamic')),
    bind_host   TEXT    NOT NULL,
    bind_port   INTEGER NOT NULL CHECK (bind_port BETWEEN 1 AND 65535),
    target_host TEXT    NULL,
    target_port INTEGER NULL CHECK (target_port IS NULL OR target_port BETWEEN 1 AND 65535),
    auto_start  INTEGER NOT NULL DEFAULT 0 CHECK (auto_start IN (0, 1)),
    created_at  INTEGER NOT NULL,
    updated_at  INTEGER NOT NULL,
    CHECK (
        (kind = 'dynamic' AND target_host IS NULL AND target_port IS NULL)
        OR
        (kind IN ('local', 'remote') AND target_host IS NOT NULL AND target_port IS NOT NULL)
    )
);
CREATE INDEX idx_port_forwards_host ON port_forwards(host_id);
CREATE TABLE settings (
    key        TEXT    PRIMARY KEY,
    value      TEXT    NOT NULL,
    updated_at INTEGER NOT NULL
);
)SQL";

std::vector<uint8_t> bytes(const std::string& s) {
    return std::vector<uint8_t>(s.begin(), s.end());
}
std::string textOf(const std::vector<uint8_t>& v) {
    return std::string(v.begin(), v.end());
}

std::string lowerAscii(std::string s) {
    for (auto& c : s)
        c = (char)std::tolower((unsigned char)c);
    return s;
}

}  // namespace

// ---------------- crypto primitives ----------------
void randomBytes(uint8_t* out, size_t n) {
    ensureSodium();
    randombytes_buf(out, n);
}

bool deriveKeyArgon2id(const std::string& password, const uint8_t* salt, size_t saltLen, uint32_t memKiB, uint32_t ops,
                       uint32_t parallelism, uint8_t outKey[32]) {
    ensureSodium();
    if (saltLen != crypto_pwhash_SALTBYTES)
        return false;
    if (parallelism != 1) {
        // libsodium's high-level crypto_pwhash is single-lane. Production params are p=1.
        return false;
    }
    if (memKiB < 8 || memKiB > 2097152 || ops < 1 || ops > 64)
        return false;
    unsigned long long memBytes = (unsigned long long)memKiB * 1024ULL;
    int rc = crypto_pwhash(outKey, 32, password.c_str(), (unsigned long long)password.size(), salt,
                           (unsigned long long)ops, (size_t)memBytes, crypto_pwhash_ALG_ARGON2ID13);
    return rc == 0;
}

std::vector<uint8_t> aeadEncrypt(const uint8_t key[32], const uint8_t nonce[24], const std::string& aad,
                                 const uint8_t* pt, size_t ptLen) {
    ensureSodium();
    std::vector<uint8_t> out(ptLen + crypto_aead_xchacha20poly1305_ietf_ABYTES);
    unsigned long long clen = 0;
    static const uint8_t dummy = 0;
    const uint8_t* msg = ptLen ? pt : &dummy;
    const uint8_t* aadPtr = aad.empty() ? &dummy : (const uint8_t*)aad.data();
    crypto_aead_xchacha20poly1305_ietf_encrypt(out.data(), &clen, msg, (unsigned long long)ptLen, aadPtr,
                                               (unsigned long long)aad.size(), nullptr, nonce, key);
    out.resize((size_t)clen);
    return out;
}

bool aeadDecrypt(const uint8_t key[32], const uint8_t nonce[24], const std::string& aad, const uint8_t* ct,
                 size_t ctLen, std::vector<uint8_t>& out) {
    ensureSodium();
    if (ctLen < crypto_aead_xchacha20poly1305_ietf_ABYTES)
        return false;
    out.assign(ctLen - crypto_aead_xchacha20poly1305_ietf_ABYTES, 0);
    unsigned long long mlen = 0;
    static const uint8_t dummy = 0;
    const uint8_t* aadPtr = aad.empty() ? &dummy : (const uint8_t*)aad.data();
    int rc = crypto_aead_xchacha20poly1305_ietf_decrypt(out.empty() ? nullptr : out.data(), &mlen, nullptr, ct,
                                                        (unsigned long long)ctLen, aadPtr,
                                                        (unsigned long long)aad.size(), nonce, key);
    if (rc != 0) {
        out.clear();
        return false;
    }
    out.resize((size_t)mlen);
    return true;
}

std::string sha256FingerprintBase64(const uint8_t* data, size_t len) {
    ensureSodium();
    uint8_t h[crypto_hash_sha256_BYTES];
    crypto_hash_sha256(h, data, (unsigned long long)len);
    const QByteArray b64 = QByteArray(reinterpret_cast<const char*>(h), static_cast<qsizetype>(sizeof(h)))
                               .toBase64(QByteArray::Base64Encoding | QByteArray::OmitTrailingEquals);
    return "SHA256:" + b64.toStdString();
}
bool generateEd25519OpenSshKey(const std::string& name, const std::string& comment, SshKey& outKey,
                               std::string& privateArmor) {
    ensureSodium();
    auto putU32 = [](std::string& s, uint32_t v) {
        s.push_back((char)((v >> 24) & 0xFF));
        s.push_back((char)((v >> 16) & 0xFF));
        s.push_back((char)((v >> 8) & 0xFF));
        s.push_back((char)(v & 0xFF));
    };
    auto putStr = [&](std::string& s, const std::string& v) {
        putU32(s, (uint32_t)v.size());
        s += v;
    };
    uint8_t pk[crypto_sign_PUBLICKEYBYTES], sk[crypto_sign_SECRETKEYBYTES];
    if (crypto_sign_keypair(pk, sk) != 0)
        return false;
    std::string pkStr((const char*)pk, sizeof(pk));
    std::string pubBlob;
    putStr(pubBlob, "ssh-ed25519");
    putStr(pubBlob, pkStr);
    const std::string pubB64 =
        QByteArray(pubBlob.data(), static_cast<qsizetype>(pubBlob.size())).toBase64().toStdString();
    std::string pubLine = "ssh-ed25519 " + pubB64 + " " + comment;
    std::string fp = sha256FingerprintBase64((const uint8_t*)pubBlob.data(), pubBlob.size());
    // openssh-key-v1 private section: checkint x2, keytype, pubkey, privkey(64), comment, 1..N padding to 8 bytes.
    std::string priv;
    uint32_t check = 0;
    randomBytes((uint8_t*)&check, sizeof(check));
    putU32(priv, check);
    putU32(priv, check);
    putStr(priv, "ssh-ed25519");
    putStr(priv, pkStr);
    putStr(priv, std::string((const char*)sk, sizeof(sk)));
    putStr(priv, comment);
    unsigned pad = 1;
    while (priv.size() % 8 != 0)
        priv.push_back((char)pad++);
    std::string inner = "openssh-key-v1";
    inner.push_back('\0');
    putStr(inner, "none");
    putStr(inner, "none");
    putStr(inner, "");
    putU32(inner, 1);
    putStr(inner, pubBlob);
    putStr(inner, priv);
    const std::string b64 = QByteArray(inner.data(), static_cast<qsizetype>(inner.size())).toBase64().toStdString();
    std::string armor = "-----BEGIN OPENSSH PRIVATE KEY-----\n";
    for (size_t i = 0; i < b64.size(); i += 70)
        armor += b64.substr(i, 70) + "\n";
    armor += "-----END OPENSSH PRIVATE KEY-----\n";
    sodium_memzero(sk, sizeof(sk));
    if (!priv.empty())
        sodium_memzero(priv.data(), priv.size());
    if (!inner.empty())
        sodium_memzero(inner.data(), inner.size());
    outKey = SshKey{};
    outKey.name = name;
    outKey.key_type = "ssh-ed25519";
    outKey.fingerprint_sha256 = fp;
    outKey.public_key = pubLine;
    outKey.has_passphrase = false;
    privateArmor = std::move(armor);
    return true;
}

// ---------------- Credential Manager ----------------
#ifdef _WIN32
bool credWrite(const std::string& target, const std::string& userName, const std::vector<uint8_t>& secret) {
    std::wstring wt = wide(target), wu = wide(userName);
    CREDENTIALW cred{};
    cred.Type = CRED_TYPE_GENERIC;
    cred.TargetName = wt.data();
    cred.UserName = wu.data();
    cred.CredentialBlobSize = (DWORD)secret.size();
    cred.CredentialBlob = (LPBYTE)secret.data();
    cred.Persist = CRED_PERSIST_LOCAL_MACHINE;
    return CredWriteW(&cred, 0) != FALSE;
}
bool credRead(const std::string& target, std::vector<uint8_t>& out) {
    std::wstring wt = wide(target);
    PCREDENTIALW cred = nullptr;
    if (!CredReadW(wt.c_str(), CRED_TYPE_GENERIC, 0, &cred))
        return false;
    out.assign(cred->CredentialBlob, cred->CredentialBlob + cred->CredentialBlobSize);
    CredFree(cred);
    return true;
}
bool credDelete(const std::string& target) {
    std::wstring wt = wide(target);
    if (CredDeleteW(wt.c_str(), CRED_TYPE_GENERIC, 0))
        return true;
    return GetLastError() == ERROR_NOT_FOUND;
}
#else
// POSIX fallback: the wrapped vault key lives in a user-only (0600) file inside the
// application data directory. It is never world-readable and is removed on disable/lock.
std::string credPath(const std::string& target) {
    AppPaths p = AppPaths::discover();
    std::error_code ec;
    std::string dir = p.dataDir + "/credentials";
    fs::create_directories(dir, ec);
    fs::permissions(p.dataDir, fs::perms::owner_all, fs::perm_options::replace, ec);
    fs::permissions(dir, fs::perms::owner_all, fs::perm_options::replace, ec);
    std::string safe;
    for (char c : target) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' ||
            c == '.')
            safe.push_back(c);
        else
            safe.push_back('_');
    }
    return dir + "/" + safe;
}
bool credWrite(const std::string& target, const std::string&, const std::vector<uint8_t>& secret) {
    std::string path = credPath(target);
    int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0)
        return false;
    size_t off = 0;
    while (off < secret.size()) {
        ssize_t n = ::write(fd, secret.data() + off, secret.size() - off);
        if (n <= 0) {
            if (errno == EINTR)
                continue;
            ::close(fd);
            return false;
        }
        off += (size_t)n;
    }
    ::close(fd);
    return true;
}
bool credRead(const std::string& target, std::vector<uint8_t>& out) {
    std::string path = credPath(target);
    std::ifstream f(path, std::ios::binary);
    if (!f)
        return false;
    out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return true;
}
bool credDelete(const std::string& target) {
    std::string path = credPath(target);
    if (::unlink(path.c_str()) == 0)
        return true;
    return errno == ENOENT;
}
#endif

// ---------------- AppPaths / workspace ----------------
namespace {
// One-time copy of a pre-rename RustyTerm data directory (vault, workspace, updater state) when
// CppTerm's default directory has no vault yet. An explicit CPPTERM_DATA_DIR is never migrated.
void migrateLegacyData(const std::string& newDir, const std::string& legacyDir) {
    if (legacyDir.empty())
        return;
    std::error_code ec;
    fs::path nd = fs::u8path(newDir), ld = fs::u8path(legacyDir);
    if (fs::exists(nd / "vault.db", ec))
        return;
    if (!fs::exists(ld / "vault.db", ec))
        return;
    fs::create_directories(nd, ec);
    if (ec)
        return;
    for (const char* name : {"vault.db", "vault.db-wal", "vault.db-shm", "workspace.json", "updater-state.json"}) {
        std::error_code e2;
        if (fs::exists(ld / name, e2) && !fs::exists(nd / name, e2))
            fs::copy_file(ld / name, nd / name, fs::copy_options::skip_existing, e2);
    }
}
}  // namespace

AppPaths AppPaths::discover() {
    AppPaths p;
#ifdef _WIN32
    wchar_t buf[32768];
    DWORD n = GetEnvironmentVariableW(L"CPPTERM_DATA_DIR", buf, 32768);
    std::wstring dir, legacyDir;
    const bool custom = n > 0 && n < 32768;
    if (custom)
        dir.assign(buf, n);
    else {
        n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, 32768);
        if (n > 0 && n < 32768) {
            std::wstring base(buf, n);
            dir = base + L"\\CppTerm";
            legacyDir = base + L"\\RustyTerm";  // pre-rename data directory, copied once if present
        } else {
            dir = L".\\CppTerm";
            legacyDir = L".\\RustyTerm";
        }
    }
    p.dataDir = narrow(dir);
    p.vaultDb = p.dataDir + "\\vault.db";
    p.workspaceFile = p.dataDir + "\\workspace.json";
    p.updaterStateFile = p.dataDir + "\\updater-state.json";
    if (!custom)
        migrateLegacyData(p.dataDir, narrow(legacyDir));
#else
    std::string dir, legacyDir;
    bool custom = false;
    if (const char* d = std::getenv("CPPTERM_DATA_DIR"); d && *d) {
        dir = d;
        custom = true;
    } else {
        std::string base;
        if (const char* x = std::getenv("XDG_DATA_HOME"); x && *x)
            base = x;
#ifdef __APPLE__
        else if (const char* h = std::getenv("HOME"); h && *h)
            base = std::string(h) + "/Library/Application Support";
#else
        else if (const char* h = std::getenv("HOME"); h && *h)
            base = std::string(h) + "/.local/share";
#endif
        else
            base = ".";
        dir = base + "/CppTerm";
        legacyDir = base + "/RustyTerm";  // pre-rename data directory
    }
    p.dataDir = dir;
    p.vaultDb = p.dataDir + "/vault.db";
    p.workspaceFile = p.dataDir + "/workspace.json";
    p.updaterStateFile = p.dataDir + "/updater-state.json";
    if (!custom)
        migrateLegacyData(p.dataDir, legacyDir);
#endif
    return p;
}

QJsonObject loadWorkspaceLayout(const AppPaths& paths) {
    QJsonObject empty;
    empty.insert("version", 1);
    empty.insert("tabs", QJsonArray());
    empty.insert("active", QJsonValue::Null);
    empty.insert("secondary", QJsonValue::Null);
    empty.insert("split", false);
    std::ifstream f(paths.workspaceFile, std::ios::binary);
    if (!f)
        return empty;
    std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    const QJsonDocument doc = json::parse(text);
    if (!doc.isObject())
        return empty;
    return doc.object();
}

bool saveWorkspaceLayout(const AppPaths& paths, const QJsonObject& j) {
    std::error_code ec;
    fs::create_directories(fs::path(paths.dataDir), ec);
    std::string tmp = paths.workspaceFile + ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f)
            return false;
        std::string d = json::dumpString(j);
        f.write(d.data(), (std::streamsize)d.size());
    }
    std::error_code ec2;
    fs::rename(fs::u8path(tmp), fs::u8path(paths.workspaceFile), ec2);
    if (ec2) {
        fs::remove(fs::u8path(paths.workspaceFile), ec2);
        fs::rename(fs::u8path(tmp), fs::u8path(paths.workspaceFile), ec2);
    }
    return !ec2;
}

// ---------------- Vault ----------------
Vault::Vault() {
    ensureSodium();
}
Vault::~Vault() {
    close();
}

bool Vault::exists(const std::string& path) {
    std::error_code ec;
    return fs::is_regular_file(fs::u8path(path), ec);
}

void Vault::close() {
    autoLock();
    if (db) {
        sqlite3_close(db);
        db = nullptr;
    }
}

bool Vault::exec(const char* sql, std::string* err) {
    char* msg = nullptr;
    int rc = sqlite3_exec(db, sql, nullptr, nullptr, &msg);
    if (rc != SQLITE_OK) {
        lastError = msg ? msg : sqlite3_errmsg(db);
        if (err)
            *err = lastError;
        if (msg)
            sqlite3_free(msg);
        return false;
    }
    return true;
}

bool Vault::prepareSchema() {
    if (!exec(SCHEMA_SQL))
        return false;
    return exec("PRAGMA user_version = 1;");
}

bool Vault::readMetaRow() {
    Stmt st(db,
            "SELECT vault_id, kdf_algorithm, kdf_memory_kib, kdf_iterations, kdf_parallelism, kdf_salt, wrapped_dek, "
            "keychain_wrapped_dek, keychain_enabled, created_at, updated_at FROM vault_meta WHERE id = 1");
    if (!st.ok() || !st.step())
        return false;
    meta_.vault_id = st.text(0);
    meta_.kdf_algorithm = st.text(1);
    meta_.kdf_memory_kib = (int)sqlite3_column_int64(st, 2);
    meta_.kdf_iterations = (int)sqlite3_column_int64(st, 3);
    meta_.kdf_parallelism = (int)sqlite3_column_int64(st, 4);
    meta_.kdf_salt = st.blob(5);
    meta_.wrapped_dek = st.blob(6);
    meta_.keychain_wrapped_dek = st.blob(7);
    meta_.has_keychain = sqlite3_column_type(st, 7) != SQLITE_NULL;
    meta_.keychain_enabled = sqlite3_column_int64(st, 8) != 0;
    meta_.created_at = sqlite3_column_int64(st, 9);
    meta_.updated_at = sqlite3_column_int64(st, 10);
    return true;
}

bool Vault::loadMeta(std::string*) {
    return readMetaRow();
}

bool Vault::create(const std::string& path, const std::string& masterPassword, std::string* err) {
    close();
    if (exists(path)) {
        if (err)
            *err = "A vault already exists at this location.";
        return false;
    }
    size_t chars = 0;
    for (unsigned char c : masterPassword)
        if ((c & 0xC0) != 0x80)
            ++chars;
    if (chars < 10) {
        if (err)
            *err = "Use at least 10 characters for your master password.";
        return false;
    }
    if (masterPassword.size() > 1024) {
        if (err)
            *err = "Master password is too long.";
        return false;
    }
    std::error_code ec;
    fs::create_directories(fs::u8path(path).parent_path(), ec);
    if (sqlite3_open_v2(path.c_str(), &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr) != SQLITE_OK) {
        if (err)
            *err = "Could not create the vault file.";
        close();
        return false;
    }
    bool ok = exec("PRAGMA foreign_keys = ON;") && exec("PRAGMA journal_mode = WAL;") &&
              exec("PRAGMA synchronous = NORMAL;") && exec("PRAGMA secure_delete = ON;") &&
              exec("PRAGMA busy_timeout = 5000;") && prepareSchema();
    if (!ok) {
        if (err)
            *err = lastError;
        close();
        std::error_code e2;
        fs::remove(fs::u8path(path), e2);
        return false;
    }
    meta_ = VaultMeta{};
    meta_.vault_id = newUuid();
    meta_.kdf_algorithm = "argon2id";
    meta_.kdf_memory_kib = 65536;
    meta_.kdf_iterations = 3;
    meta_.kdf_parallelism = 1;
    meta_.kdf_salt.resize(16);
    uint8_t salt[16];
    randomBytes(salt, 16);
    meta_.kdf_salt.assign(salt, salt + 16);
    uint8_t dek[32];
    randomBytes(dek, 32);
    uint8_t kek[32];
    if (!deriveKeyArgon2id(masterPassword, salt, 16, 65536, 3, 1, kek)) {
        if (err)
            *err = "Key derivation failed.";
        sodium_memzero(dek, 32);
        close();
        return false;
    }
    // Seal the random DEK under the password-derived KEK: 0x01 || nonce(24) || ciphertext || tag(16).
    uint8_t nonce[24];
    randomBytes(nonce, 24);
    std::string aad = meta_.vault_id + "|vault_meta|1|wrapped_dek";
    std::vector<uint8_t> pt(dek, dek + 32);
    std::vector<uint8_t> ct = aeadEncrypt(kek, nonce, aad, pt.data(), 32);
    meta_.wrapped_dek.clear();
    meta_.wrapped_dek.push_back(0x01);
    meta_.wrapped_dek.insert(meta_.wrapped_dek.end(), nonce, nonce + 24);
    meta_.wrapped_dek.insert(meta_.wrapped_dek.end(), ct.begin(), ct.end());
    sodium_memzero(kek, 32);
    if (!pt.empty())
        sodium_memzero(pt.data(), pt.size());
    int64_t now = nowMillis();
    meta_.created_at = meta_.updated_at = now;
    Stmt st(db, "INSERT INTO vault_meta (id, vault_id, kdf_algorithm, kdf_memory_kib, kdf_iterations, kdf_parallelism, "
                "kdf_salt, wrapped_dek, keychain_wrapped_dek, keychain_enabled, created_at, updated_at) VALUES "
                "(1,?,?,?,?,?,?,?,NULL,0,?,?)");
    st.bindText(1, meta_.vault_id);
    st.bindText(2, meta_.kdf_algorithm);
    st.bindInt(3, meta_.kdf_memory_kib);
    st.bindInt(4, meta_.kdf_iterations);
    st.bindInt(5, meta_.kdf_parallelism);
    st.bindBlob(6, meta_.kdf_salt);
    st.bindBlob(7, meta_.wrapped_dek);
    st.bindInt(8, now);
    st.bindInt(9, now);
    if (!st.done()) {
        if (err)
            *err = sqlite3_errmsg(db);
        sodium_memzero(kek, 32);
        sodium_memzero(dek, 32);
        close();
        return false;
    }
    memcpy(dek_.data(), dek, 32);
    sodium_memzero(dek, 32);
    unlocked_ = true;
    path_ = path;
    return true;
}

bool Vault::open(const std::string& path, std::string* err) {
    close();
    if (!exists(path)) {
        if (err)
            *err = "No vault exists yet.";
        return false;
    }
    if (sqlite3_open_v2(path.c_str(), &db, SQLITE_OPEN_READWRITE, nullptr) != SQLITE_OK) {
        if (err)
            *err = "Could not open the vault file.";
        close();
        return false;
    }
    if (!exec("PRAGMA foreign_keys = ON;") || !exec("PRAGMA journal_mode = WAL;") ||
        !exec("PRAGMA synchronous = NORMAL;") || !exec("PRAGMA secure_delete = ON;") ||
        !exec("PRAGMA busy_timeout = 5000;")) {
        if (err)
            *err = lastError;
        close();
        return false;
    }
    int version = 0;
    {
        Stmt st(db, "PRAGMA user_version;");
        if (st.step())
            version = (int)sqlite3_column_int64(st, 0);
    }
    if (version > 1) {
        if (err)
            *err = "This vault was created by a newer version of CppTerm.";
        close();
        return false;
    }
    if (version == 0) {
        int count = 0;
        {
            Stmt st(db, "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='vault_meta';");
            if (st.step())
                count = (int)sqlite3_column_int64(st, 0);
        }
        if (count == 0) {
            if (err)
                *err = "This file is not a CppTerm vault.";
            close();
            return false;
        }
        if (err)
            *err = "This vault has an unsupported schema version.";
        close();
        return false;
    }
    if (!readMetaRow()) {
        if (err)
            *err = "This vault file is damaged.";
        close();
        return false;
    }
    path_ = path;
    unlocked_ = false;
    dek_.fill(0);
    return true;
}

bool Vault::unlock(const std::string& masterPassword, std::string* err) {
    if (!db) {
        if (err)
            *err = "Vault is not open.";
        return false;
    }
    if (meta_.kdf_salt.size() != 16 || meta_.wrapped_dek.size() < 41) {
        if (err)
            *err = "This vault file is damaged and can't be opened.";
        return false;
    }
    uint8_t kek[32];
    if (!deriveKeyArgon2id(masterPassword, meta_.kdf_salt.data(), 16, (uint32_t)meta_.kdf_memory_kib,
                           (uint32_t)meta_.kdf_iterations, (uint32_t)meta_.kdf_parallelism, kek)) {
        if (err)
            *err = "This vault file is damaged and can't be opened.";
        return false;
    }
    if (meta_.wrapped_dek[0] != 0x01) {
        sodium_memzero(kek, 32);
        if (err)
            *err = "This vault file is damaged and can't be opened.";
        return false;
    }
    std::string aad = meta_.vault_id + "|vault_meta|1|wrapped_dek";
    std::vector<uint8_t> pt;
    bool ok = aeadDecrypt(kek, meta_.wrapped_dek.data() + 1, aad, meta_.wrapped_dek.data() + 25,
                          meta_.wrapped_dek.size() - 25, pt);
    sodium_memzero(kek, 32);
    if (!ok || pt.size() != 32) {
        if (err)
            *err = "The master password is incorrect.";
        return false;
    }
    memcpy(dek_.data(), pt.data(), 32);
    sodium_memzero(pt.data(), pt.size());
    unlocked_ = true;
    return true;
}

void Vault::autoLock() {
    sodium_memzero(dek_.data(), dek_.size());
    unlocked_ = false;
}

void Vault::explicitLock() {
    if (db) {
        std::string target = "RustyTerm:vault:" + meta_.vault_id;
        credDelete(target);
        std::string sql = "UPDATE vault_meta SET keychain_wrapped_dek = NULL, keychain_enabled = 0, updated_at = " +
                          std::to_string(nowMillis()) + " WHERE id = 1;";
        exec(sql.c_str());
        meta_.keychain_enabled = false;
        meta_.has_keychain = false;
        meta_.keychain_wrapped_dek.clear();
    }
    autoLock();
}

bool Vault::changeMasterPassword(const std::string& currentPw, const std::string& newPw, std::string* err) {
    if (!unlocked_) {
        if (err)
            *err = "Vault is locked.";
        return false;
    }
    uint8_t kek[32];
    if (!deriveKeyArgon2id(currentPw, meta_.kdf_salt.data(), 16, (uint32_t)meta_.kdf_memory_kib,
                           (uint32_t)meta_.kdf_iterations, (uint32_t)meta_.kdf_parallelism, kek)) {
        if (err)
            *err = "The current password is incorrect.";
        return false;
    }
    std::string aadOld = meta_.vault_id + "|vault_meta|1|wrapped_dek";
    std::vector<uint8_t> pt;
    bool ok = aeadDecrypt(kek, meta_.wrapped_dek.data() + 1, aadOld, meta_.wrapped_dek.data() + 25,
                          meta_.wrapped_dek.size() - 25, pt);
    sodium_memzero(kek, 32);
    if (!ok || pt.size() != 32) {
        if (err)
            *err = "The current password is incorrect.";
        return false;
    }
    size_t chars = 0;
    for (unsigned char c : newPw)
        if ((c & 0xC0) != 0x80)
            ++chars;
    if (chars < 10) {
        if (err)
            *err = "Use at least 10 characters for the new master password.";
        return false;
    }
    uint8_t salt[16];
    randomBytes(salt, 16);
    if (!deriveKeyArgon2id(newPw, salt, 16, 65536, 3, 1, kek)) {
        if (err)
            *err = "Key derivation failed.";
        return false;
    }
    uint8_t nonce[24];
    randomBytes(nonce, 24);
    std::string aadNew = meta_.vault_id + "|vault_meta|1|wrapped_dek";
    std::vector<uint8_t> ct = aeadEncrypt(kek, nonce, aadNew, pt.data(), 32);
    sodium_memzero(kek, 32);
    std::vector<uint8_t> wrapped;
    wrapped.push_back(0x01);
    wrapped.insert(wrapped.end(), nonce, nonce + 24);
    wrapped.insert(wrapped.end(), ct.begin(), ct.end());
    std::vector<uint8_t> saltV(salt, salt + 16);
    Stmt st(db, "UPDATE vault_meta SET kdf_memory_kib = 65536, kdf_iterations = 3, kdf_parallelism = 1, kdf_salt = ?, "
                "wrapped_dek = ?, updated_at = ? WHERE id = 1");
    st.bindBlob(1, saltV);
    st.bindBlob(2, wrapped);
    st.bindInt(3, nowMillis());
    if (!st.done()) {
        if (err)
            *err = sqlite3_errmsg(db);
        return false;
    }
    meta_.kdf_memory_kib = 65536;
    meta_.kdf_iterations = 3;
    meta_.kdf_parallelism = 1;
    meta_.kdf_salt = saltV;
    meta_.wrapped_dek = wrapped;
    size_t pn = pt.size();
    sodium_memzero(pt.data(), pn);
    return true;
}

bool Vault::enableKeychain(const std::string& masterPassword, std::string* err) {
    if (!db) {
        if (err)
            *err = "Vault is not open.";
        return false;
    }
    // Verify master password by attempting an unwrap.
    uint8_t kek[32];
    if (!deriveKeyArgon2id(masterPassword, meta_.kdf_salt.data(), 16, (uint32_t)meta_.kdf_memory_kib,
                           (uint32_t)meta_.kdf_iterations, (uint32_t)meta_.kdf_parallelism, kek)) {
        if (err)
            *err = "The master password is incorrect.";
        return false;
    }
    std::string aad = meta_.vault_id + "|vault_meta|1|wrapped_dek";
    std::vector<uint8_t> pt;
    bool ok = aeadDecrypt(kek, meta_.wrapped_dek.data() + 1, aad, meta_.wrapped_dek.data() + 25,
                          meta_.wrapped_dek.size() - 25, pt);
    sodium_memzero(kek, 32);
    if (!ok || pt.size() != 32) {
        if (err)
            *err = "The master password is incorrect.";
        return false;
    }
    uint8_t kc[32];
    randomBytes(kc, 32);
    uint8_t nonce[24];
    randomBytes(nonce, 24);
    std::string aadKc = meta_.vault_id + "|vault_meta|1|keychain_wrapped_dek";
    std::vector<uint8_t> ct = aeadEncrypt(kc, nonce, aadKc, pt.data(), 32);
    std::vector<uint8_t> wrapped;
    wrapped.push_back(0x01);
    wrapped.insert(wrapped.end(), nonce, nonce + 24);
    wrapped.insert(wrapped.end(), ct.begin(), ct.end());
    std::vector<uint8_t> kcVec(kc, kc + 32);
    sodium_memzero(kc, 32);
    // Target kept as "RustyTerm:vault:<id>" so vaults created by the original Rust app keep working.
    std::string target = "RustyTerm:vault:" + meta_.vault_id;
    std::string account = "vault:" + meta_.vault_id;
    if (!credWrite(target, account, kcVec)) {
        if (err)
            *err = kCredStoreUnavailable;
        return false;
    }
    Stmt st(db, "UPDATE vault_meta SET keychain_wrapped_dek = ?, keychain_enabled = 1, updated_at = ? WHERE id = 1");
    st.bindBlob(1, wrapped);
    st.bindInt(2, nowMillis());
    if (!st.done()) {
        credDelete(target);
        if (err)
            *err = sqlite3_errmsg(db);
        return false;
    }
    meta_.keychain_wrapped_dek = wrapped;
    meta_.has_keychain = true;
    meta_.keychain_enabled = true;
    sodium_memzero(pt.data(), pt.size());
    return true;
}

bool Vault::disableKeychain(const std::string& masterPassword, std::string* err) {
    if (!unlocked_) {
        if (err)
            *err = "Vault is locked.";
        return false;
    }
    // Verify password by re-unwrapping using the same checks as changeMasterPassword.
    uint8_t kek[32];
    if (!deriveKeyArgon2id(masterPassword, meta_.kdf_salt.data(), 16, (uint32_t)meta_.kdf_memory_kib,
                           (uint32_t)meta_.kdf_iterations, (uint32_t)meta_.kdf_parallelism, kek)) {
        if (err)
            *err = "The master password is incorrect.";
        return false;
    }
    std::string aad = meta_.vault_id + "|vault_meta|1|wrapped_dek";
    std::vector<uint8_t> pt;
    bool ok = aeadDecrypt(kek, meta_.wrapped_dek.data() + 1, aad, meta_.wrapped_dek.data() + 25,
                          meta_.wrapped_dek.size() - 25, pt);
    sodium_memzero(kek, 32);
    if (!ok) {
        if (err)
            *err = "The master password is incorrect.";
        return false;
    }
    credDelete("RustyTerm:vault:" + meta_.vault_id);
    if (!exec("UPDATE vault_meta SET keychain_wrapped_dek = NULL, keychain_enabled = 0 WHERE id = 1;")) {
        if (err)
            *err = lastError;
        return false;
    }
    meta_.keychain_enabled = false;
    meta_.has_keychain = false;
    meta_.keychain_wrapped_dek.clear();
    sodium_memzero(pt.data(), pt.size());
    return true;
}

bool Vault::unlockWithKeychain(std::string* err) {
    if (!db || !meta_.keychain_enabled || meta_.keychain_wrapped_dek.size() < 41) {
        if (err)
            *err = kDeviceUnlockDisabled;
        return false;
    }
    std::vector<uint8_t> kc;
    if (!credRead("RustyTerm:vault:" + meta_.vault_id, kc) || kc.size() != 32) {
        if (err)
            *err = kDeviceUnlockFailed;
        return false;
    }
    if (meta_.keychain_wrapped_dek[0] != 0x01) {
        if (err)
            *err = kDeviceUnlockFailed;
        return false;
    }
    std::string aad = meta_.vault_id + "|vault_meta|1|keychain_wrapped_dek";
    std::vector<uint8_t> pt;
    bool ok = aeadDecrypt(kc.data(), meta_.keychain_wrapped_dek.data() + 1, aad, meta_.keychain_wrapped_dek.data() + 25,
                          meta_.keychain_wrapped_dek.size() - 25, pt);
    sodium_memzero(kc.data(), kc.size());
    if (!ok || pt.size() != 32) {
        if (err)
            *err = kDeviceUnlockFailed;
        return false;
    }
    memcpy(dek_.data(), pt.data(), 32);
    sodium_memzero(pt.data(), pt.size());
    unlocked_ = true;
    return true;
}

std::vector<uint8_t> Vault::sealRecord(const std::string& table, const std::string& recordId, const std::string& field,
                                       const std::vector<uint8_t>& plaintext) const {
    if (!unlocked_)
        return {};
    std::string aad = meta_.vault_id + "|" + table + "|" + recordId + "|" + field;
    uint8_t nonce[24];
    randomBytes(nonce, 24);
    std::vector<uint8_t> ct = aeadEncrypt(dek_.data(), nonce, aad, plaintext.data(), plaintext.size());
    std::vector<uint8_t> blob;
    blob.reserve(1 + 24 + ct.size());
    blob.push_back(0x01);
    blob.insert(blob.end(), nonce, nonce + 24);
    blob.insert(blob.end(), ct.begin(), ct.end());
    return blob;
}

bool Vault::openRecord(const std::string& table, const std::string& recordId, const std::string& field,
                       const std::vector<uint8_t>& blob, std::vector<uint8_t>& plaintext) const {
    if (!unlocked_ || blob.size() < 41 || blob[0] != 0x01)
        return false;
    std::string aad = meta_.vault_id + "|" + table + "|" + recordId + "|" + field;
    return aeadDecrypt(dek_.data(), blob.data() + 1, aad, blob.data() + 25, blob.size() - 25, plaintext);
}

bool Vault::openSecretString(const std::string& table, const std::string& recordId, const std::string& field,
                             const std::vector<uint8_t>& blob, std::string& out) const {
    std::vector<uint8_t> pt;
    if (!openRecord(table, recordId, field, blob, pt))
        return false;
    out.assign(pt.begin(), pt.end());
    if (!pt.empty())
        sodium_memzero(pt.data(), pt.size());
    return true;
}

// ---------------- repositories ----------------
static std::string tagsJson(const std::vector<std::string>& tags) {
    QJsonArray a;
    for (const auto& t : tags)
        a.append(json::qs(t));
    return json::dumpString(a);
}
static std::vector<std::string> parseTags(const std::string& s) {
    std::vector<std::string> out;
    const QJsonDocument doc = json::parse(s);
    if (doc.isArray())
        for (const QJsonValue& v : doc.array())
            if (v.isString())
                out.push_back(json::us(v.toString()));
    return out;
}
static std::string nameKey(const std::string& s) {
    std::string out;  // ASCII lowercase (Unicode lower for non-ASCII approximated by bytes)
    for (unsigned char c : s)
        out.push_back((char)std::tolower(c));
    return out;
}

bool Vault::loadAll(DemoData& out, std::string* err) {
    if (!db) {
        if (err)
            *err = "Vault is not open.";
        return false;
    }
    out = DemoData{};
    {
        Stmt st(db, "SELECT id, name, sort_order, created_at, updated_at FROM groups ORDER BY sort_order, name_key");
        while (st.ok() && st.step())
            out.groups.push_back(Group{st.text(0), st.text(1), (int)sqlite3_column_int64(st, 2),
                                       sqlite3_column_int64(st, 3), sqlite3_column_int64(st, 4)});
    }
    {
        Stmt st(db, "SELECT id, name, key_type, fingerprint_sha256, public_key, has_passphrase, private_key_sealed, "
                    "passphrase_sealed, created_at, updated_at FROM ssh_keys ORDER BY fingerprint_sha256");
        while (st.ok() && st.step()) {
            SshKey k;
            k.id = st.text(0);
            k.name = st.text(1);
            k.key_type = st.text(2);
            k.fingerprint_sha256 = st.text(3);
            k.public_key = st.text(4);
            k.has_passphrase = sqlite3_column_int64(st, 5) != 0;
            k.private_key_sealed = st.blob(6);
            k.passphrase_sealed = st.blob(7);
            k.created_at = sqlite3_column_int64(st, 8);
            k.updated_at = sqlite3_column_int64(st, 9);
            out.keys.push_back(std::move(k));
        }
    }
    {
        Stmt st(db, "SELECT id, label, hostname, port, username, auth_method, key_id, group_id, tags, favorite, notes, "
                    "password_sealed, created_at, updated_at FROM hosts ORDER BY created_at, label");
        while (st.ok() && st.step()) {
            Host h;
            h.id = st.text(0);
            h.label = st.text(1);
            h.hostname = st.text(2);
            h.port = (int)sqlite3_column_int64(st, 3);
            h.username = st.text(4);
            h.auth_method = st.text(5);
            if (sqlite3_column_type(st, 6) != SQLITE_NULL)
                h.key_id = st.text(6);
            if (sqlite3_column_type(st, 7) != SQLITE_NULL)
                h.group_id = st.text(7);
            h.tags = parseTags(st.text(8));
            h.favorite = sqlite3_column_int64(st, 9) != 0;
            h.notes = st.text(10);
            h.password_sealed = st.blob(11);
            h.created_at = sqlite3_column_int64(st, 12);
            h.updated_at = sqlite3_column_int64(st, 13);
            out.hosts.push_back(std::move(h));
        }
    }
    {
        Stmt st(db, "SELECT id, hostname, port, key_type, public_key, fingerprint_sha256, added_at FROM known_hosts "
                    "ORDER BY hostname");
        while (st.ok() && st.step()) {
            KnownHost k;
            k.id = st.text(0);
            k.hostname = st.text(1);
            k.port = (int)sqlite3_column_int64(st, 2);
            k.key_type = st.text(3);
            k.public_key = st.text(4);
            k.fingerprint_sha256 = st.text(5);
            k.added_at = sqlite3_column_int64(st, 6);
            out.known_hosts.push_back(std::move(k));
        }
    }
    {
        Stmt st(db, "SELECT id, name, command, description, created_at, updated_at FROM snippets ORDER BY name_key");
        while (st.ok() && st.step())
            out.snippets.push_back(Snippet{st.text(0), st.text(1), st.text(2), st.text(3), sqlite3_column_int64(st, 4),
                                           sqlite3_column_int64(st, 5)});
    }
    {
        Stmt st(db, "SELECT id, host_id, name, kind, bind_host, bind_port, target_host, target_port, auto_start, "
                    "created_at, updated_at FROM port_forwards ORDER BY created_at");
        while (st.ok() && st.step()) {
            PortForward f;
            f.id = st.text(0);
            f.host_id = st.text(1);
            f.name = st.text(2);
            f.kind = st.text(3);
            f.bind_host = st.text(4);
            f.bind_port = (int)sqlite3_column_int64(st, 5);
            if (sqlite3_column_type(st, 6) != SQLITE_NULL)
                f.target_host = st.text(6);
            if (sqlite3_column_type(st, 7) != SQLITE_NULL)
                f.target_port = (int)sqlite3_column_int64(st, 7);
            f.auto_start = sqlite3_column_int64(st, 8) != 0;
            f.created_at = sqlite3_column_int64(st, 9);
            f.updated_at = sqlite3_column_int64(st, 10);
            out.forwards.push_back(std::move(f));
        }
    }
    return true;
}

bool Vault::createGroup(const std::string& name, Group& out, std::string* err) {
    if (!unlocked_) {
        if (err)
            *err = "Vault is locked.";
        return false;
    }
    int64_t now = nowMillis();
    int maxOrder = -1;
    {
        Stmt q(db, "SELECT COALESCE(MAX(sort_order), -1) FROM groups");
        if (q.step())
            maxOrder = (int)sqlite3_column_int64(q, 0);
    }
    out = Group{newUuid(), name, maxOrder + 1, now, now};
    Stmt st(db, "INSERT INTO groups (id, name, name_key, sort_order, created_at, updated_at) VALUES (?,?,?,?,?,?)");
    st.bindText(1, out.id);
    st.bindText(2, out.name);
    st.bindText(3, nameKey(out.name));
    st.bindInt(4, out.sort_order);
    st.bindInt(5, now);
    st.bindInt(6, now);
    if (!st.done()) {
        if (err)
            *err = sqlite3_errmsg(db);
        return false;
    }
    return true;
}

bool Vault::saveHost(Host& host, const std::optional<std::string>& newPasswordPlain, std::string* err) {
    if (!unlocked_) {
        if (err)
            *err = "Vault is locked.";
        return false;
    }
    int64_t now = nowMillis();
    bool isNew = host.id.empty();
    if (!isNew) {
        Stmt q(db, "SELECT 1 FROM hosts WHERE id = ?");
        q.bindText(1, host.id);
        isNew = !q.step();
    }
    if (isNew) {
        if (host.id.empty())
            host.id = newUuid();
        host.created_at = host.updated_at = now;
    } else
        host.updated_at = now;
    std::string nat = hostNaturalKey(host.hostname, host.port, host.username);
    std::vector<uint8_t> pwSealed;
    bool hasPw = false;
    if (host.auth_method == "password") {
        if (newPasswordPlain && !newPasswordPlain->empty()) {
            std::vector<uint8_t> pt(newPasswordPlain->begin(), newPasswordPlain->end());
            pwSealed = sealRecord("hosts", host.id, "password", pt);
            if (!pt.empty())
                sodium_memzero(pt.data(), pt.size());
            hasPw = !pwSealed.empty();
        } else {
            // Keep existing password blob when editing (if any).
            Stmt q(db, "SELECT password_sealed FROM hosts WHERE id = ?");
            q.bindText(1, host.id);
            if (q.step() && sqlite3_column_type(q, 0) != SQLITE_NULL) {
                pwSealed = q.blob(0);
                hasPw = true;
            }
        }
    }
    host.password_sealed = pwSealed;
    if (isNew) {
        Stmt st(db, "INSERT INTO hosts "
                    "(id,label,hostname,port,username,auth_method,key_id,group_id,tags,favorite,notes,password_sealed,"
                    "natural_key,created_at,updated_at) VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)");
        st.bindText(1, host.id);
        st.bindText(2, host.label);
        st.bindText(3, host.hostname);
        st.bindInt(4, host.port);
        st.bindText(5, host.username);
        st.bindText(6, host.auth_method);
        st.bindOptText(7, host.key_id);
        st.bindOptText(8, host.group_id);
        st.bindText(9, tagsJson(host.tags));
        st.bindInt(10, host.favorite ? 1 : 0);
        st.bindText(11, host.notes);
        st.bindOptBlob(12, pwSealed, hasPw);
        st.bindText(13, nat);
        st.bindInt(14, host.created_at);
        st.bindInt(15, host.updated_at);
        if (!st.done()) {
            if (err)
                *err = sqlite3_errmsg(db);
            return false;
        }
    } else {
        Stmt st(db, "UPDATE hosts SET "
                    "label=?,hostname=?,port=?,username=?,auth_method=?,key_id=?,group_id=?,tags=?,favorite=?,notes=?,"
                    "password_sealed=?,natural_key=?,updated_at=? WHERE id=?");
        st.bindText(1, host.label);
        st.bindText(2, host.hostname);
        st.bindInt(3, host.port);
        st.bindText(4, host.username);
        st.bindText(5, host.auth_method);
        st.bindOptText(6, host.key_id);
        st.bindOptText(7, host.group_id);
        st.bindText(8, tagsJson(host.tags));
        st.bindInt(9, host.favorite ? 1 : 0);
        st.bindText(10, host.notes);
        st.bindOptBlob(11, pwSealed, hasPw);
        st.bindText(12, nat);
        st.bindInt(13, host.updated_at);
        st.bindText(14, host.id);
        if (!st.done()) {
            if (err)
                *err = sqlite3_errmsg(db);
            return false;
        }
    }
    return true;
}

bool Vault::deleteHost(const std::string& id, std::string* err) {
    if (!unlocked_) {
        if (err)
            *err = "Vault is locked.";
        return false;
    }
    Stmt st(db, "DELETE FROM hosts WHERE id = ?");
    st.bindText(1, id);
    if (!st.done()) {
        if (err)
            *err = sqlite3_errmsg(db);
        return false;
    }
    return true;
}

bool Vault::saveKey(SshKey& key, const std::string& privateKeyOpenSsh,
                    const std::optional<std::string>& passphrasePlain, bool isNew, std::string* err) {
    if (!unlocked_) {
        if (err)
            *err = "Vault is locked.";
        return false;
    }
    int64_t now = nowMillis();
    if (isNew || key.id.empty()) {
        key.id = newUuid();
        key.created_at = key.updated_at = now;
        isNew = true;
    } else
        key.updated_at = now;
    std::vector<uint8_t> privPt(privateKeyOpenSsh.begin(), privateKeyOpenSsh.end());
    std::vector<uint8_t> privSealed = sealRecord("ssh_keys", key.id, "private_key", privPt);
    if (!privPt.empty())
        sodium_memzero(privPt.data(), privPt.size());
    std::vector<uint8_t> passSealed;
    bool hasPass = false;
    if (passphrasePlain && !passphrasePlain->empty()) {
        std::vector<uint8_t> pp(passphrasePlain->begin(), passphrasePlain->end());
        passSealed = sealRecord("ssh_keys", key.id, "passphrase", pp);
        if (!pp.empty())
            sodium_memzero(pp.data(), pp.size());
        hasPass = true;
    }
    key.has_passphrase = hasPass;
    key.private_key_sealed = privSealed;
    key.passphrase_sealed = passSealed;
    if (isNew) {
        Stmt st(db, "INSERT INTO ssh_keys "
                    "(id,name,key_type,fingerprint_sha256,public_key,has_passphrase,private_key_sealed,passphrase_"
                    "sealed,created_at,updated_at) VALUES (?,?,?,?,?,?,?,?,?,?)");
        st.bindText(1, key.id);
        st.bindText(2, key.name);
        st.bindText(3, key.key_type);
        st.bindText(4, key.fingerprint_sha256);
        st.bindText(5, key.public_key);
        st.bindInt(6, hasPass ? 1 : 0);
        st.bindBlob(7, privSealed);
        st.bindOptBlob(8, passSealed, hasPass);
        st.bindInt(9, key.created_at);
        st.bindInt(10, key.updated_at);
        if (!st.done()) {
            if (err)
                *err = sqlite3_errmsg(db);
            return false;
        }
    } else {
        Stmt st(db, "UPDATE ssh_keys SET "
                    "name=?,key_type=?,fingerprint_sha256=?,public_key=?,has_passphrase=?,private_key_sealed=?,"
                    "passphrase_sealed=?,updated_at=? WHERE id=?");
        st.bindText(1, key.name);
        st.bindText(2, key.key_type);
        st.bindText(3, key.fingerprint_sha256);
        st.bindText(4, key.public_key);
        st.bindInt(5, hasPass ? 1 : 0);
        st.bindBlob(6, privSealed);
        st.bindOptBlob(7, passSealed, hasPass);
        st.bindInt(8, key.updated_at);
        st.bindText(9, key.id);
        if (!st.done()) {
            if (err)
                *err = sqlite3_errmsg(db);
            return false;
        }
    }
    return true;
}

bool Vault::deleteKey(const std::string& id, std::string* err) {
    if (!unlocked_) {
        if (err)
            *err = "Vault is locked.";
        return false;
    }
    Stmt st(db, "DELETE FROM ssh_keys WHERE id = ?");
    st.bindText(1, id);
    if (!st.done()) {
        if (err)
            *err = sqlite3_errmsg(db);
        return false;
    }
    return true;
}

bool Vault::addKnownHost(KnownHost& kh, std::string* err) {
    if (!unlocked_) {
        if (err)
            *err = "Vault is locked.";
        return false;
    }
    if (kh.id.empty())
        kh.id = newUuid();
    if (kh.added_at == 0)
        kh.added_at = nowMillis();
    std::string nat = normalizeHostname(kh.hostname) + "|" + std::to_string(kh.port) + "|" + kh.key_type;
    Stmt st(db,
            "INSERT INTO known_hosts (id,hostname,port,key_type,public_key,fingerprint_sha256,natural_key,added_at) "
            "VALUES (?,?,?,?,?,?,?,?)");
    st.bindText(1, kh.id);
    st.bindText(2, kh.hostname);
    st.bindInt(3, kh.port);
    st.bindText(4, kh.key_type);
    st.bindText(5, kh.public_key);
    st.bindText(6, kh.fingerprint_sha256);
    st.bindText(7, nat);
    st.bindInt(8, kh.added_at);
    if (!st.done()) {
        if (err)
            *err = sqlite3_errmsg(db);
        return false;
    }
    return true;
}

bool Vault::updateKnownHost(KnownHost& kh, std::string* err) {
    if (!unlocked_) {
        if (err)
            *err = "Vault is locked.";
        return false;
    }
    Stmt st(
        db,
        "UPDATE known_hosts SET hostname=?,port=?,key_type=?,public_key=?,fingerprint_sha256=?,added_at=? WHERE id=?");
    st.bindText(1, kh.hostname);
    st.bindInt(2, kh.port);
    st.bindText(3, kh.key_type);
    st.bindText(4, kh.public_key);
    st.bindText(5, kh.fingerprint_sha256);
    st.bindInt(6, kh.added_at);
    st.bindText(7, kh.id);
    if (!st.done()) {
        if (err)
            *err = sqlite3_errmsg(db);
        return false;
    }
    return true;
}

bool Vault::deleteKnownHost(const std::string& id, std::string* err) {
    if (!unlocked_) {
        if (err)
            *err = "Vault is locked.";
        return false;
    }
    Stmt st(db, "DELETE FROM known_hosts WHERE id = ?");
    st.bindText(1, id);
    if (!st.done()) {
        if (err)
            *err = sqlite3_errmsg(db);
        return false;
    }
    return true;
}

bool Vault::saveSnippet(Snippet& s, bool isNew, std::string* err) {
    if (!unlocked_) {
        if (err)
            *err = "Vault is locked.";
        return false;
    }
    int64_t now = nowMillis();
    if (isNew || s.id.empty()) {
        s.id = newUuid();
        s.created_at = s.updated_at = now;
        isNew = true;
    } else
        s.updated_at = now;
    if (isNew) {
        Stmt st(
            db,
            "INSERT INTO snippets (id,name,name_key,command,description,created_at,updated_at) VALUES (?,?,?,?,?,?,?)");
        st.bindText(1, s.id);
        st.bindText(2, s.name);
        st.bindText(3, nameKey(s.name));
        st.bindText(4, s.command);
        st.bindText(5, s.description);
        st.bindInt(6, s.created_at);
        st.bindInt(7, s.updated_at);
        if (!st.done()) {
            if (err)
                *err = sqlite3_errmsg(db);
            return false;
        }
    } else {
        Stmt st(db, "UPDATE snippets SET name=?,name_key=?,command=?,description=?,updated_at=? WHERE id=?");
        st.bindText(1, s.name);
        st.bindText(2, nameKey(s.name));
        st.bindText(3, s.command);
        st.bindText(4, s.description);
        st.bindInt(5, s.updated_at);
        st.bindText(6, s.id);
        if (!st.done()) {
            if (err)
                *err = sqlite3_errmsg(db);
            return false;
        }
    }
    return true;
}

bool Vault::deleteSnippet(const std::string& id, std::string* err) {
    if (!unlocked_) {
        if (err)
            *err = "Vault is locked.";
        return false;
    }
    Stmt st(db, "DELETE FROM snippets WHERE id = ?");
    st.bindText(1, id);
    if (!st.done()) {
        if (err)
            *err = sqlite3_errmsg(db);
        return false;
    }
    return true;
}

bool Vault::saveForward(PortForward& f, bool isNew, std::string* err) {
    if (!unlocked_) {
        if (err)
            *err = "Vault is locked.";
        return false;
    }
    int64_t now = nowMillis();
    if (isNew || f.id.empty()) {
        f.id = newUuid();
        f.created_at = f.updated_at = now;
        isNew = true;
    } else
        f.updated_at = now;
    if (isNew) {
        Stmt st(db, "INSERT INTO port_forwards "
                    "(id,host_id,name,kind,bind_host,bind_port,target_host,target_port,auto_start,created_at,updated_"
                    "at) VALUES (?,?,?,?,?,?,?,?,?,?,?)");
        st.bindText(1, f.id);
        st.bindText(2, f.host_id);
        st.bindText(3, f.name);
        st.bindText(4, f.kind);
        st.bindText(5, f.bind_host);
        st.bindInt(6, f.bind_port);
        st.bindOptText(7, f.target_host);
        if (f.target_port)
            st.bindInt(8, *f.target_port);
        else
            sqlite3_bind_null(st, 8);
        st.bindInt(9, f.auto_start ? 1 : 0);
        st.bindInt(10, f.created_at);
        st.bindInt(11, f.updated_at);
        if (!st.done()) {
            if (err)
                *err = sqlite3_errmsg(db);
            return false;
        }
    } else {
        Stmt st(db, "UPDATE port_forwards SET "
                    "host_id=?,name=?,kind=?,bind_host=?,bind_port=?,target_host=?,target_port=?,auto_start=?,updated_"
                    "at=? WHERE id=?");
        st.bindText(1, f.host_id);
        st.bindText(2, f.name);
        st.bindText(3, f.kind);
        st.bindText(4, f.bind_host);
        st.bindInt(5, f.bind_port);
        st.bindOptText(6, f.target_host);
        if (f.target_port)
            st.bindInt(7, *f.target_port);
        else
            sqlite3_bind_null(st, 7);
        st.bindInt(8, f.auto_start ? 1 : 0);
        st.bindInt(9, f.updated_at);
        st.bindText(10, f.id);
        if (!st.done()) {
            if (err)
                *err = sqlite3_errmsg(db);
            return false;
        }
    }
    return true;
}

bool Vault::deleteForward(const std::string& id, std::string* err) {
    if (!unlocked_) {
        if (err)
            *err = "Vault is locked.";
        return false;
    }
    Stmt st(db, "DELETE FROM port_forwards WHERE id = ?");
    st.bindText(1, id);
    if (!st.done()) {
        if (err)
            *err = sqlite3_errmsg(db);
        return false;
    }
    return true;
}

bool Vault::getSetting(const std::string& key, std::string& value) {
    if (!db)
        return false;
    Stmt st(db, "SELECT value FROM settings WHERE key = ?");
    st.bindText(1, key);
    if (st.step()) {
        value = st.text(0);
        return true;
    }
    return false;
}

bool Vault::setSetting(const std::string& key, const std::string& value) {
    if (!unlocked_)
        return false;
    Stmt st(db, "INSERT INTO settings (key, value, updated_at) VALUES (?,?,?) ON CONFLICT(key) DO UPDATE SET "
                "value=excluded.value, updated_at=excluded.updated_at");
    st.bindText(1, key);
    st.bindText(2, value);
    st.bindInt(3, nowMillis());
    return st.done();
}

QJsonObject Vault::loadSettingsJson() {
    std::string raw;
    QJsonObject stored;
    if (getSetting("app.settings.v1", raw) && json::decodeSettingsRow(raw, stored))
        return stored;
    return {};
}
bool Vault::saveSettingsJson(const QJsonObject& j) {
    return setSetting("app.settings.v1", json::encodeSettingsRow(j));
}

}  // namespace cppterm
