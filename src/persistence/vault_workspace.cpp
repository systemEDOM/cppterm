#include "persistence/vault.h"
#include "persistence/win_utf8.h"
#include <filesystem>
#include <fstream>
#ifdef _WIN32
#include <windows.h>
#else
#include <cstdlib>
#endif

namespace fs = std::filesystem;

namespace cppterm {

// ---------------- AppPaths / workspace ----------------
namespace {
// One-time copy of a pre-rename RustyTerm data directory (vault, workspace, updater state) when
// CppTerm's default directory has no vault yet. An explicit CPPTERM_DATA_DIR is never migrated.
void migrateLegacyData(const std::string& newDir, const std::string& legacyDir) {
    if (legacyDir.empty())
        return;
    std::error_code ec;
    fs::path nd = fs::u8path(newDir), ld = fs::u8path(legacyDir);
    if (fs::exists(nd / "vault.db", ec))
        return;
    if (!fs::exists(ld / "vault.db", ec))
        return;
    fs::create_directories(nd, ec);
    if (ec)
        return;
    for (const char* name : {"vault.db", "vault.db-wal", "vault.db-shm", "workspace.json", "updater-state.json"}) {
        std::error_code e2;
        if (fs::exists(ld / name, e2) && !fs::exists(nd / name, e2))
            fs::copy_file(ld / name, nd / name, fs::copy_options::skip_existing, e2);
    }
}
}  // namespace

AppPaths AppPaths::discover() {
    AppPaths p;
#ifdef _WIN32
    wchar_t buf[32768];
    DWORD n = GetEnvironmentVariableW(L"CPPTERM_DATA_DIR", buf, 32768);
    std::wstring dir, legacyDir;
    const bool custom = n > 0 && n < 32768;
    if (custom)
        dir.assign(buf, n);
    else {
        n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, 32768);
        if (n > 0 && n < 32768) {
            std::wstring base(buf, n);
            dir = base + L"\\CppTerm";
            legacyDir = base + L"\\RustyTerm";  // pre-rename data directory, copied once if present
        } else {
            dir = L".\\CppTerm";
            legacyDir = L".\\RustyTerm";
        }
    }
    p.dataDir = wideToUtf8(dir);
    p.vaultDb = p.dataDir + "\\vault.db";
    p.workspaceFile = p.dataDir + "\\workspace.json";
    p.updaterStateFile = p.dataDir + "\\updater-state.json";
    if (!custom)
        migrateLegacyData(p.dataDir, wideToUtf8(legacyDir));
#else
    std::string dir, legacyDir;
    bool custom = false;
    if (const char* d = std::getenv("CPPTERM_DATA_DIR"); d && *d) {
        dir = d;
        custom = true;
    } else {
        std::string base;
        if (const char* x = std::getenv("XDG_DATA_HOME"); x && *x)
            base = x;
#ifdef __APPLE__
        else if (const char* h = std::getenv("HOME"); h && *h)
            base = std::string(h) + "/Library/Application Support";
#else
        else if (const char* h = std::getenv("HOME"); h && *h)
            base = std::string(h) + "/.local/share";
#endif
        else
            base = ".";
        dir = base + "/CppTerm";
        legacyDir = base + "/RustyTerm";  // pre-rename data directory
    }
    p.dataDir = dir;
    p.vaultDb = p.dataDir + "/vault.db";
    p.workspaceFile = p.dataDir + "/workspace.json";
    p.updaterStateFile = p.dataDir + "/updater-state.json";
    if (!custom)
        migrateLegacyData(p.dataDir, legacyDir);
#endif
    return p;
}

QJsonObject loadWorkspaceLayout(const AppPaths& paths) {
    QJsonObject empty;
    empty.insert("version", 1);
    empty.insert("tabs", QJsonArray());
    empty.insert("active", QJsonValue::Null);
    empty.insert("secondary", QJsonValue::Null);
    empty.insert("split", false);
    std::ifstream f(paths.workspaceFile, std::ios::binary);
    if (!f)
        return empty;
    std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    const QJsonDocument doc = json::parse(text);
    if (!doc.isObject())
        return empty;
    return doc.object();
}

bool saveWorkspaceLayout(const AppPaths& paths, const QJsonObject& j) {
    std::error_code ec;
    fs::create_directories(fs::path(paths.dataDir), ec);
    std::string tmp = paths.workspaceFile + ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f)
            return false;
        std::string d = json::dumpString(j);
        f.write(d.data(), (std::streamsize)d.size());
    }
    std::error_code ec2;
    fs::rename(fs::u8path(tmp), fs::u8path(paths.workspaceFile), ec2);
    if (ec2) {
        fs::remove(fs::u8path(paths.workspaceFile), ec2);
        fs::rename(fs::u8path(tmp), fs::u8path(paths.workspaceFile), ec2);
    }
    return !ec2;
}

}  // namespace cppterm
