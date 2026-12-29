#include "persistence/vault.h"
#include "persistence/vault_sql.h"
#include "core/text_util.h"
#include <sqlite3.h>
#include <sodium.h>

namespace cppterm {

using namespace vault_sql;

bool Vault::saveKey(SshKey& key, const std::string& privateKeyOpenSsh,
                    const std::optional<std::string>& passphrasePlain, bool isNew, std::string* err) {
    if (!requireUnlocked(unlocked_, err))
        return false;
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
        st.bindBool(6, hasPass);
        st.bindBlob(7, privSealed);
        st.bindOptBlob(8, passSealed, hasPass);
        st.bindInt(9, key.created_at);
        st.bindInt(10, key.updated_at);
        if (!finish(st, db, err))
            return false;
    } else {
        Stmt st(db, "UPDATE ssh_keys SET "
                    "name=?,key_type=?,fingerprint_sha256=?,public_key=?,has_passphrase=?,private_key_sealed=?,"
                    "passphrase_sealed=?,updated_at=? WHERE id=?");
        st.bindText(1, key.name);
        st.bindText(2, key.key_type);
        st.bindText(3, key.fingerprint_sha256);
        st.bindText(4, key.public_key);
        st.bindBool(5, hasPass);
        st.bindBlob(6, privSealed);
        st.bindOptBlob(7, passSealed, hasPass);
        st.bindInt(8, key.updated_at);
        st.bindText(9, key.id);
        if (!finish(st, db, err))
            return false;
    }
    return true;
}

bool Vault::deleteKey(const std::string& id, std::string* err) {
    if (!requireUnlocked(unlocked_, err))
        return false;
    Stmt st(db, "DELETE FROM ssh_keys WHERE id = ?");
    st.bindText(1, id);
    if (!finish(st, db, err))
        return false;
    return true;
}

bool Vault::addKnownHost(KnownHost& kh, std::string* err) {
    if (!requireUnlocked(unlocked_, err))
        return false;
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
    if (!finish(st, db, err))
        return false;
    return true;
}

bool Vault::updateKnownHost(KnownHost& kh, std::string* err) {
    if (!requireUnlocked(unlocked_, err))
        return false;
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
    if (!finish(st, db, err))
        return false;
    return true;
}

bool Vault::deleteKnownHost(const std::string& id, std::string* err) {
    if (!requireUnlocked(unlocked_, err))
        return false;
    Stmt st(db, "DELETE FROM known_hosts WHERE id = ?");
    st.bindText(1, id);
    if (!finish(st, db, err))
        return false;
    return true;
}

}  // namespace cppterm
