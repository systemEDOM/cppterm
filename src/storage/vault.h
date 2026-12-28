// Local encrypted vault: SQLite + libsodium (Argon2id + XChaCha20-Poly1305).
// File/schema/crypto format compatible with rustyterm-vault v0.2.1.
#pragma once
#include <string>
#include <vector>
#include <optional>
#include <array>
#include <cstdint>
#include "models/model.h"
#include "core/json.h"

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
    void autoLock();      // zeroizes DEK, keeps keychain credential
    void explicitLock();  // zeroizes DEK + removes keychain credential + clears keychain columns
    bool changeMasterPassword(const std::string& currentPw, const std::string& newPw, std::string* err = nullptr);
    bool enableKeychain(const std::string& masterPassword, std::string* err = nullptr);
    bool disableKeychain(const std::string& masterPassword, std::string* err = nullptr);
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
    bool saveHost(Host& host, const std::optional<std::string>& newPasswordPlain, std::string* err = nullptr);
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
    bool loadMeta(std::string* err);
    bool readMetaRow();
    std::string readScalarText(const char* sql);
};

// Crypto primitives shared with export/import (libsodium).
bool deriveKeyArgon2id(const std::string& password, const uint8_t* salt, size_t saltLen, uint32_t memKiB, uint32_t ops,
                       uint32_t parallelism, uint8_t outKey[32]);
std::vector<uint8_t> aeadEncrypt(const uint8_t key[32], const uint8_t nonce[24], const std::string& aad,
                                 const uint8_t* pt, size_t ptLen);
bool aeadDecrypt(const uint8_t key[32], const uint8_t nonce[24], const std::string& aad, const uint8_t* ct,
                 size_t ctLen, std::vector<uint8_t>& out);
void randomBytes(uint8_t* out, size_t n);
std::string sha256FingerprintBase64(const uint8_t* data, size_t len);
// Generates a fresh Ed25519 key pair and its unencrypted OpenSSH private-key armor.
bool generateEd25519OpenSshKey(const std::string& name, const std::string& comment, SshKey& outKey,
                               std::string& privateArmor);

// Windows Credential Manager helper (generic credential target "RustyTerm:vault:<id>").
bool credWrite(const std::string& target, const std::string& userName, const std::vector<uint8_t>& secret);
bool credRead(const std::string& target, std::vector<uint8_t>& out);
bool credDelete(const std::string& target);

// Workspace layout file (read/write helpers; workspace JSON path is AppPaths::workspaceFile).
QJsonObject loadWorkspaceLayout(const AppPaths& paths);
bool saveWorkspaceLayout(const AppPaths& paths, const QJsonObject& j);

}  // namespace cppterm
