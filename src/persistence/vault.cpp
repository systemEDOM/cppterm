#include "persistence/vault.h"
#include "persistence/vault_sql.h"
#include "persistence/credential_store.h"
#include "persistence/vault_crypto.h"
#include "persistence/win_utf8.h"
#include "core/text_util.h"
#include <sodium.h>
#include <sqlite3.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>
#include <cstdlib>
#include <cerrno>
#endif
#include <algorithm>
#include <filesystem>
#include <cstring>
#include <cstdio>
#include <fstream>
#include <ctime>
#include <map>

namespace fs = std::filesystem;

namespace cppterm {

using namespace vault_sql;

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
    group_id        TEXT    NULL REFERENCES groups(id) ON DELETE SET NULL,
    tags            TEXT    NOT NULL DEFAULT '[]',
    favorite        INTEGER NOT NULL DEFAULT 0 CHECK (favorite IN (0, 1)),
    notes           TEXT    NOT NULL DEFAULT '',
    natural_key     TEXT    NOT NULL UNIQUE,
    created_at      INTEGER NOT NULL,
    updated_at      INTEGER NOT NULL
);
CREATE INDEX idx_hosts_group ON hosts(group_id);
CREATE TABLE host_identities (
    id              TEXT    PRIMARY KEY,
    host_id         TEXT    NOT NULL REFERENCES hosts(id) ON DELETE CASCADE,
    username        TEXT    NOT NULL,
    auth_method     TEXT    NOT NULL CHECK (auth_method IN ('password', 'key', 'agent')),
    key_id          TEXT    NULL REFERENCES ssh_keys(id) ON DELETE RESTRICT,
    password_sealed BLOB    NULL CHECK (password_sealed IS NULL OR length(password_sealed) >= 41),
    is_default      INTEGER NOT NULL DEFAULT 0 CHECK (is_default IN (0, 1)),
    natural_key     TEXT    NOT NULL UNIQUE,
    created_at      INTEGER NOT NULL,
    updated_at      INTEGER NOT NULL,
    CHECK ((auth_method = 'key') = (key_id IS NOT NULL)),
    CHECK (password_sealed IS NULL OR auth_method = 'password')
);
CREATE INDEX idx_host_identities_host ON host_identities(host_id);
CREATE INDEX idx_host_identities_key  ON host_identities(key_id);
CREATE UNIQUE INDEX idx_host_identities_default ON host_identities(host_id) WHERE is_default = 1;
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

}  // namespace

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
    return exec("PRAGMA user_version = 2;");
}

bool Vault::migrateHostsV1ToV2(std::string* err) {
    struct OldHost {
        std::string id, label, hostname, username, auth_method, tags, notes;
        std::optional<std::string> key_id, group_id;
        int port = 22;
        bool favorite = false;
        std::vector<uint8_t> password_sealed;
        int64_t created_at = 0, updated_at = 0;
    };
    struct CanonicalHost {
        std::string id, label, hostname, natural_key, notes;
        std::optional<std::string> group_id;
        std::vector<std::string> tags, notes_seen;
        int port = 22;
        bool favorite = false;
        int64_t created_at = 0, updated_at = 0;
    };

    std::vector<OldHost> old;
    {
        Stmt st(db, "SELECT id,label,hostname,port,username,auth_method,key_id,group_id,tags,favorite,notes,"
                    "password_sealed,created_at,updated_at FROM hosts ORDER BY created_at,id");
        if (!st.ok()) {
            if (err)
                *err = sqlite3_errmsg(db);
            return false;
        }
        int rc = SQLITE_ROW;
        while ((rc = sqlite3_step(st)) == SQLITE_ROW) {
            OldHost o;
            o.id = st.text(0);
            o.label = st.text(1);
            o.hostname = st.text(2);
            o.port = (int)sqlite3_column_int64(st, 3);
            o.username = st.text(4);
            o.auth_method = st.text(5);
            if (sqlite3_column_type(st, 6) != SQLITE_NULL)
                o.key_id = st.text(6);
            if (sqlite3_column_type(st, 7) != SQLITE_NULL)
                o.group_id = st.text(7);
            o.tags = st.text(8);
            o.favorite = sqlite3_column_int64(st, 9) != 0;
            o.notes = st.text(10);
            o.password_sealed = st.blob(11);
            o.created_at = sqlite3_column_int64(st, 12);
            o.updated_at = sqlite3_column_int64(st, 13);
            old.push_back(std::move(o));
        }
        if (rc != SQLITE_DONE) {
            if (err)
                *err = sqlite3_errmsg(db);
            return false;
        }
    }

    auto contains = [](const std::vector<std::string>& v, const std::string& s) {
        return std::find(v.begin(), v.end(), s) != v.end();
    };
    auto addTag = [&](CanonicalHost& c, const std::string& t) {
        if (!contains(c.tags, t))
            c.tags.push_back(t);
    };
    auto addNote = [&](CanonicalHost& c, const std::string& n) {
        if (n.empty() || contains(c.notes_seen, n))
            return;
        c.notes_seen.push_back(n);
        if (c.notes.empty())
            c.notes = n;
        else
            c.notes += "\n" + n;
    };

    // Merge legacy duplicates that share a normalized hostname + port into one canonical host,
    // keeping every old row as a HostIdentity under it (preserving old row IDs for password AAD).
    std::vector<CanonicalHost> hosts;
    std::map<std::string, size_t> byKey;
    std::vector<std::vector<size_t>> groupRows;
    for (size_t i = 0; i < old.size(); ++i) {
        const OldHost& o = old[i];
        std::string key = hostNaturalKey(o.hostname, o.port);
        auto it = byKey.find(key);
        if (it == byKey.end()) {
            CanonicalHost c;
            c.id = o.id;
            c.label = o.label;
            c.hostname = o.hostname;
            c.port = o.port;
            c.natural_key = key;
            c.group_id = o.group_id;
            c.favorite = o.favorite;
            c.created_at = o.created_at;
            c.updated_at = o.updated_at;
            for (const auto& t : parseTags(o.tags))
                addTag(c, t);
            addNote(c, o.notes);
            byKey.emplace(key, hosts.size());
            hosts.push_back(std::move(c));
            groupRows.push_back({i});
        } else {
            CanonicalHost& c = hosts[it->second];
            for (const auto& t : parseTags(o.tags))
                addTag(c, t);
            c.favorite = c.favorite || o.favorite;
            if (!c.group_id && o.group_id)
                c.group_id = o.group_id;
            addNote(c, o.notes);
            c.created_at = std::min(c.created_at, o.created_at);
            c.updated_at = std::max(c.updated_at, o.updated_at);
            groupRows[it->second].push_back(i);
        }
    }

    if (!exec("PRAGMA foreign_keys = OFF;")) {
        if (err)
            *err = lastError;
        return false;
    }
    if (!exec("BEGIN IMMEDIATE;")) {
        std::string m = lastError;
        sqlite3_exec(db, "PRAGMA foreign_keys = ON;", nullptr, nullptr, nullptr);
        if (err)
            *err = m.empty() ? "Could not upgrade the vault." : m;
        return false;
    }
    bool inTxn = true;
    auto fail = [&](const std::string& msg) -> bool {
        if (inTxn) {
            sqlite3_exec(db, "ROLLBACK;", nullptr, nullptr, nullptr);
            inTxn = false;
        }
        sqlite3_exec(db, "PRAGMA foreign_keys = ON;", nullptr, nullptr, nullptr);
        if (err)
            *err = msg.empty() ? "Could not upgrade the vault." : msg;
        return false;
    };

    const char* createSql = R"SQL(
CREATE TABLE hosts_new (
    id              TEXT    PRIMARY KEY,
    label           TEXT    NOT NULL,
    hostname        TEXT    NOT NULL,
    port            INTEGER NOT NULL CHECK (port BETWEEN 1 AND 65535),
    group_id        TEXT    NULL REFERENCES groups(id) ON DELETE SET NULL,
    tags            TEXT    NOT NULL DEFAULT '[]',
    favorite        INTEGER NOT NULL DEFAULT 0 CHECK (favorite IN (0, 1)),
    notes           TEXT    NOT NULL DEFAULT '',
    natural_key     TEXT    NOT NULL UNIQUE,
    created_at      INTEGER NOT NULL,
    updated_at      INTEGER NOT NULL
);
CREATE TABLE host_identities (
    id              TEXT    PRIMARY KEY,
    host_id         TEXT    NOT NULL REFERENCES hosts(id) ON DELETE CASCADE,
    username        TEXT    NOT NULL,
    auth_method     TEXT    NOT NULL CHECK (auth_method IN ('password', 'key', 'agent')),
    key_id          TEXT    NULL REFERENCES ssh_keys(id) ON DELETE RESTRICT,
    password_sealed BLOB    NULL CHECK (password_sealed IS NULL OR length(password_sealed) >= 41),
    is_default      INTEGER NOT NULL DEFAULT 0 CHECK (is_default IN (0, 1)),
    natural_key     TEXT    NOT NULL UNIQUE,
    created_at      INTEGER NOT NULL,
    updated_at      INTEGER NOT NULL,
    CHECK ((auth_method = 'key') = (key_id IS NOT NULL)),
    CHECK (password_sealed IS NULL OR auth_method = 'password')
);
CREATE INDEX idx_host_identities_host ON host_identities(host_id);
CREATE INDEX idx_host_identities_key  ON host_identities(key_id);
CREATE UNIQUE INDEX idx_host_identities_default ON host_identities(host_id) WHERE is_default = 1;
)SQL";
    if (!exec(createSql))
        return fail(lastError);

    for (const auto& c : hosts) {
        Stmt st(db, "INSERT INTO hosts_new (id,label,hostname,port,group_id,tags,favorite,notes,natural_key,"
                    "created_at,updated_at) VALUES (?,?,?,?,?,?,?,?,?,?,?)");
        st.bindText(1, c.id);
        st.bindText(2, c.label);
        st.bindText(3, c.hostname);
        st.bindInt(4, c.port);
        st.bindOptText(5, c.group_id);
        st.bindText(6, tagsJson(c.tags));
        st.bindBool(7, c.favorite);
        st.bindText(8, c.notes);
        st.bindText(9, c.natural_key);
        st.bindInt(10, c.created_at);
        st.bindInt(11, c.updated_at);
        std::string e;
        if (!finish(st, db, &e))
            return fail(e);
    }

    std::map<std::string, std::string> remap;
    for (size_t ci = 0; ci < hosts.size(); ++ci) {
        const CanonicalHost& c = hosts[ci];
        const auto& rowIdxs = groupRows[ci];
        for (size_t k = 0; k < rowIdxs.size(); ++k) {
            const OldHost& o = old[rowIdxs[k]];
            if (o.id != c.id)
                remap[o.id] = c.id;
            Stmt st(db, "INSERT INTO host_identities (id,host_id,username,auth_method,key_id,password_sealed,"
                        "is_default,natural_key,created_at,updated_at) VALUES (?,?,?,?,?,?,?,?,?,?)");
            st.bindText(1, o.id);
            st.bindText(2, c.id);
            st.bindText(3, o.username);
            st.bindText(4, o.auth_method);
            st.bindOptText(5, o.key_id);
            st.bindOptBlob(6, o.password_sealed, !o.password_sealed.empty());
            st.bindBool(7, k == 0);
            st.bindText(8, hostIdentityNaturalKey(c.id, o.username));
            st.bindInt(9, o.created_at);
            st.bindInt(10, o.updated_at);
            std::string e;
            if (!finish(st, db, &e))
                return fail(e);
        }
    }

    if (!exec("DROP TABLE hosts;") || !exec("ALTER TABLE hosts_new RENAME TO hosts;") ||
        !exec("CREATE INDEX idx_hosts_group ON hosts(group_id);"))
        return fail(lastError);

    for (const auto& [oldId, newId] : remap) {
        Stmt st(db, "UPDATE port_forwards SET host_id = ? WHERE host_id = ?");
        st.bindText(1, newId);
        st.bindText(2, oldId);
        std::string e;
        if (!finish(st, db, &e))
            return fail(e);
    }

    bool fkClean = false;
    {
        Stmt fc(db, "PRAGMA foreign_key_check;");
        fkClean = fc.ok() && !fc.step();
    }
    if (!fkClean)
        return fail("Vault upgrade failed a foreign key check.");

    if (!exec("PRAGMA user_version = 2;"))
        return fail(lastError);
    if (!exec("COMMIT;")) {
        std::string m = lastError;
        return fail(m);
    }
    inTxn = false;
    if (!exec("PRAGMA foreign_keys = ON;")) {
        if (err)
            *err = lastError;
        return false;
    }
    return true;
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
    if (version > 2) {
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
    if (version == 1) {
        if (!migrateHostsV1ToV2(err)) {
            close();
            return false;
        }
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
    // Manual locking zeroizes the DEK but keeps the remembered-device credential; forgetting
    // this device is an explicit separate action (Settings toggle / forgetKeychain).
    autoLock();
}

bool Vault::changeMasterPassword(const std::string& currentPw, const std::string& newPw, std::string* err) {
    if (!requireUnlocked(unlocked_, err))
        return false;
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
    if (!finish(st, db, err))
        return false;
    meta_.kdf_memory_kib = 65536;
    meta_.kdf_iterations = 3;
    meta_.kdf_parallelism = 1;
    meta_.kdf_salt = saltV;
    meta_.wrapped_dek = wrapped;
    size_t pn = pt.size();
    sodium_memzero(pt.data(), pn);
    return true;
}

bool Vault::installKeychain(const uint8_t dek[32], std::string* err) {
    if (!db) {
        if (err)
            *err = "Vault is not open.";
        return false;
    }
    uint8_t kc[32];
    randomBytes(kc, 32);
    uint8_t nonce[24];
    randomBytes(nonce, 24);
    std::string aadKc = meta_.vault_id + "|vault_meta|1|keychain_wrapped_dek";
    std::vector<uint8_t> ct = aeadEncrypt(kc, nonce, aadKc, dek, 32);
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
    const bool installed = installKeychain(pt.data(), err);
    sodium_memzero(pt.data(), pt.size());
    return installed;
}

bool Vault::rememberKeychain(std::string* err) {
    if (!requireUnlocked(unlocked_, err))
        return false;
    return installKeychain(dek_.data(), err);
}

bool Vault::forgetKeychain(std::string* err) {
    if (!db) {
        if (err)
            *err = "Vault is not open.";
        return false;
    }
    credDelete("RustyTerm:vault:" + meta_.vault_id);
    if (!exec(("UPDATE vault_meta SET keychain_wrapped_dek = NULL, keychain_enabled = 0, updated_at = " +
               std::to_string(nowMillis()) + " WHERE id = 1;")
                  .c_str())) {
        if (err)
            *err = lastError;
        return false;
    }
    meta_.keychain_enabled = false;
    meta_.has_keychain = false;
    meta_.keychain_wrapped_dek.clear();
    return true;
}

bool Vault::disableKeychain(const std::string& masterPassword, std::string* err) {
    if (!requireUnlocked(unlocked_, err))
        return false;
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
    sodium_memzero(pt.data(), pt.size());
    return forgetKeychain(err);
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

// ---------------- CRUD ----------------
}  // namespace cppterm
