// Internal SQLite helpers shared by the Vault translation units (plain SQL, no ORM).
#pragma once
#include <sqlite3.h>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace cppterm::vault_sql {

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
    void bindOptInt(int i, const std::optional<int>& v) {
        if (v)
            bindInt(i, *v);
        else
            sqlite3_bind_null(s, i);
    }
    void bindBool(int i, bool v) { sqlite3_bind_int(s, i, v ? 1 : 0); }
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

bool finish(Stmt& st, sqlite3* db, std::string* err);
bool requireUnlocked(bool unlocked, std::string* err);
std::string tagsJson(const std::vector<std::string>& tags);
std::vector<std::string> parseTags(const std::string& s);
std::string nameKey(const std::string& s);

}  // namespace cppterm::vault_sql
