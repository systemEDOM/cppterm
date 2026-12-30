#include "persistence/vault.h"
#include "persistence/vault_sql.h"
#include "core/text_util.h"
#include <sqlite3.h>
#include <sodium.h>
#include <map>
#include <set>

namespace cppterm {

using namespace vault_sql;

bool Vault::createGroup(const std::string& name, Group& out, std::string* err) {
    if (!requireUnlocked(unlocked_, err))
        return false;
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
    if (!finish(st, db, err))
        return false;
    return true;
}

namespace {
struct ExistingIdentity {
    int64_t created_at = 0;
    std::vector<uint8_t> password_sealed;
};
}  // namespace

bool Vault::saveHost(Host& host, const std::map<std::string, std::string>& newIdentityPasswords, std::string* err) {
    if (!requireUnlocked(unlocked_, err))
        return false;

    if (host.identities.empty()) {
        if (err)
            *err = "A host needs at least one user.";
        return false;
    }

    bool isNew = true;
    int64_t existingHostCreatedAt = 0;
    if (!host.id.empty()) {
        Stmt q(db, "SELECT created_at FROM hosts WHERE id = ?");
        if (!q.ok()) {
            if (err)
                *err = sqlite3_errmsg(db);
            return false;
        }
        q.bindText(1, host.id);
        if (q.step()) {
            isNew = false;
            existingHostCreatedAt = sqlite3_column_int64(q, 0);
        }
    }
    if (host.id.empty())
        host.id = newUuid();

    // Validate and normalize every identity before touching the database.
    std::set<std::string> seenUsernames;
    for (auto& ident : host.identities) {
        if (ident.id.empty())
            ident.id = newUuid();
        ident.host_id = host.id;
        ident.username = trim(ident.username);
        if (ident.username.empty()) {
            if (err)
                *err = "Enter the SSH username.";
            return false;
        }
        if (!seenUsernames.insert(lowerAscii(ident.username)).second) {
            if (err)
                *err = "Each user can appear only once on a host.";
            return false;
        }
        if (ident.auth_method != "password" && ident.auth_method != "key" && ident.auth_method != "agent") {
            if (err)
                *err = "Choose a valid authentication method.";
            return false;
        }
        if (ident.auth_method == "key") {
            if (!ident.key_id || ident.key_id->empty()) {
                if (err)
                    *err = "Choose a key, or generate one in the keychain.";
                return false;
            }
        } else {
            ident.key_id.reset();
        }
    }

    // One host per normalized hostname + port.
    std::string nat = hostNaturalKey(host.hostname, host.port);
    {
        Stmt q(db, "SELECT id FROM hosts WHERE natural_key = ? AND id <> ?");
        if (!q.ok()) {
            if (err)
                *err = sqlite3_errmsg(db);
            return false;
        }
        q.bindText(1, nat);
        q.bindText(2, host.id);
        if (q.step()) {
            if (err)
                *err = "A host with this address already exists. Edit that host to add another user.";
            return false;
        }
    }

    int64_t now = nowMillis();
    if (isNew) {
        host.created_at = host.updated_at = now;
    } else {
        host.created_at = existingHostCreatedAt;
        host.updated_at = now;
    }

    // Existing identity rows for this host: preserve creation times and sealed password blobs.
    std::map<std::string, ExistingIdentity> existing;
    if (!isNew) {
        Stmt q(db, "SELECT id, password_sealed, created_at FROM host_identities WHERE host_id = ?");
        if (!q.ok()) {
            if (err)
                *err = sqlite3_errmsg(db);
            return false;
        }
        q.bindText(1, host.id);
        while (q.step()) {
            ExistingIdentity e;
            e.created_at = sqlite3_column_int64(q, 2);
            if (sqlite3_column_type(q, 1) != SQLITE_NULL)
                e.password_sealed = q.blob(1);
            existing.emplace(q.text(0), std::move(e));
        }
    }

    // Exactly one default identity: keep the first flagged one, otherwise flag the first.
    size_t defaultIdx = 0;
    bool haveDefault = false;
    for (size_t i = 0; i < host.identities.size(); ++i) {
        if (host.identities[i].is_default) {
            defaultIdx = i;
            haveDefault = true;
            break;
        }
    }
    for (size_t i = 0; i < host.identities.size(); ++i)
        host.identities[i].is_default = haveDefault ? i == defaultIdx : i == 0;

    // Seal new passwords; keep existing blobs when no new plaintext is given; clear for non-password auth.
    // AAD stays ("hosts", identity.id, "password") for legacy compatibility.
    for (auto& ident : host.identities) {
        auto itExist = existing.find(ident.id);
        if (itExist != existing.end())
            ident.created_at = itExist->second.created_at;
        else if (ident.created_at == 0)
            ident.created_at = now;
        ident.updated_at = now;

        if (ident.auth_method == "password") {
            auto pw = newIdentityPasswords.find(ident.id);
            if (pw != newIdentityPasswords.end() && !pw->second.empty()) {
                std::vector<uint8_t> pt(pw->second.begin(), pw->second.end());
                ident.password_sealed = sealRecord("hosts", ident.id, "password", pt);
                if (!pt.empty())
                    sodium_memzero(pt.data(), pt.size());
            } else if (itExist != existing.end()) {
                ident.password_sealed = itExist->second.password_sealed;
            } else {
                ident.password_sealed.clear();
            }
        } else {
            ident.password_sealed.clear();
        }
    }

    if (!exec("BEGIN IMMEDIATE;")) {
        if (err)
            *err = lastError;
        return false;
    }
    bool inTxn = true;
    auto fail = [&](const std::string& msg) -> bool {
        if (inTxn) {
            sqlite3_exec(db, "ROLLBACK;", nullptr, nullptr, nullptr);
            inTxn = false;
        }
        if (err)
            *err = msg.empty() ? "Could not save the host." : msg;
        return false;
    };

    if (isNew) {
        Stmt st(db, "INSERT INTO hosts (id,label,hostname,port,group_id,tags,favorite,notes,natural_key,created_at,"
                    "updated_at) VALUES (?,?,?,?,?,?,?,?,?,?,?)");
        st.bindText(1, host.id);
        st.bindText(2, host.label);
        st.bindText(3, host.hostname);
        st.bindInt(4, host.port);
        st.bindOptText(5, host.group_id);
        st.bindText(6, tagsJson(host.tags));
        st.bindBool(7, host.favorite);
        st.bindText(8, host.notes);
        st.bindText(9, nat);
        st.bindInt(10, host.created_at);
        st.bindInt(11, host.updated_at);
        std::string e;
        if (!finish(st, db, &e))
            return fail(e);
    } else {
        Stmt st(db, "UPDATE hosts SET label=?,hostname=?,port=?,group_id=?,tags=?,favorite=?,notes=?,natural_key=?,"
                    "updated_at=? WHERE id=?");
        st.bindText(1, host.label);
        st.bindText(2, host.hostname);
        st.bindInt(3, host.port);
        st.bindOptText(4, host.group_id);
        st.bindText(5, tagsJson(host.tags));
        st.bindBool(6, host.favorite);
        st.bindText(7, host.notes);
        st.bindText(8, nat);
        st.bindInt(9, host.updated_at);
        st.bindText(10, host.id);
        std::string e;
        if (!finish(st, db, &e))
            return fail(e);
    }

    // Clear defaults first so the partial unique index never sees two flagged rows.
    {
        Stmt st(db, "UPDATE host_identities SET is_default = 0 WHERE host_id = ?");
        st.bindText(1, host.id);
        std::string e;
        if (!finish(st, db, &e))
            return fail(e);
    }

    // Delete identities that are no longer part of this host.
    for (const auto& entry : existing) {
        bool present = false;
        for (const auto& ident : host.identities) {
            if (ident.id == entry.first) {
                present = true;
                break;
            }
        }
        if (!present) {
            Stmt st(db, "DELETE FROM host_identities WHERE id = ? AND host_id = ?");
            st.bindText(1, entry.first);
            st.bindText(2, host.id);
            std::string e;
            if (!finish(st, db, &e))
                return fail(e);
        }
    }

    // Upsert each identity.
    for (const auto& ident : host.identities) {
        auto itExist = existing.find(ident.id);
        std::string e;
        if (itExist != existing.end()) {
            Stmt st(db, "UPDATE host_identities SET username=?,auth_method=?,key_id=?,password_sealed=?,is_default=?,"
                        "natural_key=?,updated_at=? WHERE id=? AND host_id=?");
            st.bindText(1, ident.username);
            st.bindText(2, ident.auth_method);
            st.bindOptText(3, ident.key_id);
            st.bindOptBlob(4, ident.password_sealed, !ident.password_sealed.empty());
            st.bindBool(5, ident.is_default);
            st.bindText(6, hostIdentityNaturalKey(host.id, ident.username));
            st.bindInt(7, ident.updated_at);
            st.bindText(8, ident.id);
            st.bindText(9, host.id);
            if (!finish(st, db, &e))
                return fail(e);
        } else {
            Stmt st(db, "INSERT INTO host_identities (id,host_id,username,auth_method,key_id,password_sealed,"
                        "is_default,natural_key,created_at,updated_at) VALUES (?,?,?,?,?,?,?,?,?,?)");
            st.bindText(1, ident.id);
            st.bindText(2, host.id);
            st.bindText(3, ident.username);
            st.bindText(4, ident.auth_method);
            st.bindOptText(5, ident.key_id);
            st.bindOptBlob(6, ident.password_sealed, !ident.password_sealed.empty());
            st.bindBool(7, ident.is_default);
            st.bindText(8, hostIdentityNaturalKey(host.id, ident.username));
            st.bindInt(9, ident.created_at);
            st.bindInt(10, ident.updated_at);
            if (!finish(st, db, &e))
                return fail(e);
        }
    }

    if (!exec("COMMIT;")) {
        std::string e = lastError;
        return fail(e);
    }
    inTxn = false;
    return true;
}

bool Vault::deleteHost(const std::string& id, std::string* err) {
    if (!requireUnlocked(unlocked_, err))
        return false;
    Stmt st(db, "DELETE FROM hosts WHERE id = ?");
    st.bindText(1, id);
    if (!finish(st, db, err))
        return false;
    return true;
}

}  // namespace cppterm
