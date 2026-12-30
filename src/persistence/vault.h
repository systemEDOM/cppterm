// Local encrypted vault: SQLite + libsodium (Argon2id + XChaCha20-Poly1305).
// File/schema/crypto format compatible with rustyterm-vault v0.2.1.
#pragma once
#include <string>
#include <vector>
#include <optional>
#include <array>
#include <cstdint>
#include <map>
#include "models/model.h"
#include "core/json.h"
#include "persistence/credential_store.h"
#include "persistence/vault_crypto.h"

struct sqlite3;

namespace cppterm {

struct VaultMeta {
    std::string vault_id;
    std::string kdf_algorithm = "argon2id";
    int kdf_memory_kib = 65536;
    int kdf_iterations = 3;
    int kdf_parallelism = 1;
    std::vector<uint8_t> kdf_salt;
    std::vector<uint8_t> wrapped_dek;
    std::vector<uint8_t> keychain_wrapped_dek;
    bool has_keychain = false;
    bool keychain_enabled = false;
    int64_t created_at = 0, updated_at = 0;
};

struct AppPaths {
    std::string dataDir, vaultDb, workspaceFile, updaterStateFile;
    static AppPaths discover();
};

class Vault {
public:
    Vault();
    ~Vault();
    Vault(const Vault&) = delete;
    Vault& operator=(const Vault&) = delete;

    static bool exists(const std::string& path);

    // Lifecycle. On failure returns false and fills err (never includes secrets).
    bool create(const std::string& path, const std::string& masterPassword, std::string* err = nullptr);
    bool open(const std::string& path, std::string* err = nullptr);  // opens locked
    bool unlock(const std::string& masterPassword, std::string* err = nullptr);
    bool isOpen() const { return db != nullptr; }
    bool isUnlocked() const { return unlocked_; }
    void autoLock();      // zeroizes DEK, keeps remembered-device credential
    void explicitLock();  // zeroizes DEK, keeps remembered-device credential (use forgetKeychain to remove it)
    bool changeMasterPassword(const std::string& currentPw, const std::string& newPw, std::string* err = nullptr);
    bool enableKeychain(const std::string& masterPassword, std::string* err = nullptr);
    bool disableKeychain(const std::string& masterPassword, std::string* err = nullptr);
    bool
    rememberKeychain(std::string* err = nullptr);  // while unlocked: remember this device without re-entering password
    bool forgetKeychain(std::string* err = nullptr);  // forget/remove the stored device credential
    bool unlockWithKeychain(std::string* err = nullptr);
    const VaultMeta& meta() const { return meta_; }
    const std::string& path() const { return path_; }

    // Low-level sealed-field helpers (AAD: vault_id|table|record_id|field).
    std::vector<uint8_t> sealRecord(const std::string& table, const std::string& recordId, const std::string& field,
                                    const std::vector<uint8_t>& plaintext) const;
    bool openRecord(const std::string& table, const std::string& recordId, const std::string& field,
                    const std::vector<uint8_t>& blob, std::vector<uint8_t>& plaintext) const;
    // Decrypt a secret string (host password, private key, key passphrase). Only while unlocked.
    bool openSecretString(const std::string& table, const std::string& recordId, const std::string& field,
                          const std::vector<uint8_t>& blob, std::string& out) const;

    // Data access.
    bool loadAll(DemoData& out, std::string* err = nullptr);
    bool createGroup(const std::string& name, Group& out, std::string* err = nullptr);
    // Saves the host and its full identity list atomically. newIdentityPasswords maps identity id ->
    // plaintext password to seal/replace (only used when auth_method=="password"; empty/absent keeps
    // the existing sealed password for an existing identity; new identity without plaintext has none).
    bool saveHost(Host& host, const std::map<std::string, std::string>& newIdentityPasswords = {},
                  std::string* err = nullptr);
    bool deleteHost(const std::string& id, std::string* err = nullptr);
    bool saveKey(SshKey& key, const std::string& privateKeyOpenSsh, const std::optional<std::string>& passphrasePlain,
                 bool isNew, std::string* err = nullptr);
    bool deleteKey(const std::string& id, std::string* err = nullptr);
    bool addKnownHost(KnownHost& kh, std::string* err = nullptr);
    bool updateKnownHost(KnownHost& kh, std::string* err = nullptr);
    bool deleteKnownHost(const std::string& id, std::string* err = nullptr);
    bool saveSnippet(Snippet& s, bool isNew, std::string* err = nullptr);
    bool deleteSnippet(const std::string& id, std::string* err = nullptr);
    bool saveForward(PortForward& f, bool isNew, std::string* err = nullptr);
    bool deleteForward(const std::string& id, std::string* err = nullptr);

    // Settings key/value (non-secret JSON text).
    bool getSetting(const std::string& key, std::string& value);
    bool setSetting(const std::string& key, const std::string& value);
    void close();

    // Parsed settings helpers.
    QJsonObject loadSettingsJson();
    bool saveSettingsJson(const QJsonObject& j);

    // Info for diagnostics.
    std::string lastError;

private:
    sqlite3* db = nullptr;
    std::string path_;
    VaultMeta meta_;
    std::array<uint8_t, 32> dek_{};
    bool unlocked_ = false;
    bool exec(const char* sql, std::string* err = nullptr);
    bool prepareSchema();
    bool migrateHostsV1ToV2(std::string* err);
    bool loadMeta(std::string* err);
    bool readMetaRow();
    std::string readScalarText(const char* sql);
    bool installKeychain(const uint8_t dek[32], std::string* err);
};

// Workspace layout file (read/write helpers; workspace JSON path is AppPaths::workspaceFile).
QJsonObject loadWorkspaceLayout(const AppPaths& paths);
bool saveWorkspaceLayout(const AppPaths& paths, const QJsonObject& j);

}  // namespace cppterm
