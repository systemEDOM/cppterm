#include "persistence/vault.h"
#include "persistence/vault_sql.h"
#include "core/text_util.h"
#include <sqlite3.h>

namespace cppterm {

using namespace vault_sql;

bool Vault::saveSnippet(Snippet& s, bool isNew, std::string* err) {
    if (!requireUnlocked(unlocked_, err))
        return false;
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
        if (!finish(st, db, err))
            return false;
    } else {
        Stmt st(db, "UPDATE snippets SET name=?,name_key=?,command=?,description=?,updated_at=? WHERE id=?");
        st.bindText(1, s.name);
        st.bindText(2, nameKey(s.name));
        st.bindText(3, s.command);
        st.bindText(4, s.description);
        st.bindInt(5, s.updated_at);
        st.bindText(6, s.id);
        if (!finish(st, db, err))
            return false;
    }
    return true;
}

bool Vault::deleteSnippet(const std::string& id, std::string* err) {
    if (!requireUnlocked(unlocked_, err))
        return false;
    Stmt st(db, "DELETE FROM snippets WHERE id = ?");
    st.bindText(1, id);
    if (!finish(st, db, err))
        return false;
    return true;
}

bool Vault::saveForward(PortForward& f, bool isNew, std::string* err) {
    if (!requireUnlocked(unlocked_, err))
        return false;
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
        st.bindOptInt(8, f.target_port);
        st.bindBool(9, f.auto_start);
        st.bindInt(10, f.created_at);
        st.bindInt(11, f.updated_at);
        if (!finish(st, db, err))
            return false;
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
        st.bindOptInt(7, f.target_port);
        st.bindBool(8, f.auto_start);
        st.bindInt(9, f.updated_at);
        st.bindText(10, f.id);
        if (!finish(st, db, err))
            return false;
    }
    return true;
}

bool Vault::deleteForward(const std::string& id, std::string* err) {
    if (!requireUnlocked(unlocked_, err))
        return false;
    Stmt st(db, "DELETE FROM port_forwards WHERE id = ?");
    st.bindText(1, id);
    if (!finish(st, db, err))
        return false;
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
