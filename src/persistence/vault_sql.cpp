#include "persistence/vault_sql.h"
#include "core/json.h"
#include "core/text_util.h"

namespace cppterm::vault_sql {

// Shared write/readiness helpers for Vault methods.
bool finish(Stmt& st, sqlite3* db, std::string* err) {
    if (st.done())
        return true;
    if (err)
        *err = sqlite3_errmsg(db);
    return false;
}

bool requireUnlocked(bool unlocked, std::string* err) {
    if (unlocked)
        return true;
    if (err)
        *err = "Vault is locked.";
    return false;
}

std::string tagsJson(const std::vector<std::string>& tags) {
    QJsonArray a;
    for (const auto& t : tags)
        a.append(json::qs(t));
    return json::dumpString(a);
}
std::vector<std::string> parseTags(const std::string& s) {
    std::vector<std::string> out;
    const QJsonDocument doc = json::parse(s);
    if (doc.isArray())
        for (const QJsonValue& v : doc.array())
            if (v.isString())
                out.push_back(json::us(v.toString()));
    return out;
}
std::string nameKey(const std::string& s) {
    std::string out;  // ASCII lowercase (Unicode lower for non-ASCII approximated by bytes)
    for (unsigned char c : s)
        out.push_back((char)std::tolower(c));
    return out;
}

}  // namespace cppterm::vault_sql
