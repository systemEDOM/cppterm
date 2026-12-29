#include "persistence/vault.h"
#include "persistence/vault_sql.h"
#include "core/text_util.h"
#include <sqlite3.h>
#include <sodium.h>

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

bool Vault::saveHost(Host& host, const std::optional<std::string>& newPasswordPlain, std::string* err) {
    if (!requireUnlocked(unlocked_, err))
        return false;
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
        st.bindBool(10, host.favorite);
        st.bindText(11, host.notes);
        st.bindOptBlob(12, pwSealed, hasPw);
        st.bindText(13, nat);
        st.bindInt(14, host.created_at);
        st.bindInt(15, host.updated_at);
        if (!finish(st, db, err))
            return false;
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
        st.bindBool(9, host.favorite);
        st.bindText(10, host.notes);
        st.bindOptBlob(11, pwSealed, hasPw);
        st.bindText(12, nat);
        st.bindInt(13, host.updated_at);
        st.bindText(14, host.id);
        if (!finish(st, db, err))
            return false;
    }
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
