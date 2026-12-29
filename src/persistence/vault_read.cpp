#include "persistence/vault.h"
#include "persistence/vault_sql.h"
#include "core/text_util.h"
#include <sqlite3.h>

namespace cppterm {

using namespace vault_sql;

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

}  // namespace cppterm
