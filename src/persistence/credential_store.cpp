#include "persistence/credential_store.h"
#include "persistence/vault.h"
#include "persistence/win_utf8.h"
#include <filesystem>
#ifdef _WIN32
#include <windows.h>
#include <wincred.h>
#else
#include <fcntl.h>
#include <unistd.h>
#include <cerrno>
#include <fstream>
#endif

namespace fs = std::filesystem;

namespace cppterm {

// ---------------- Credential Manager ----------------
#ifdef _WIN32
bool credWrite(const std::string& target, const std::string& userName, const std::vector<uint8_t>& secret) {
    std::wstring wt = utf8ToWide(target), wu = utf8ToWide(userName);
    CREDENTIALW cred{};
    cred.Type = CRED_TYPE_GENERIC;
    cred.TargetName = wt.data();
    cred.UserName = wu.data();
    cred.CredentialBlobSize = (DWORD)secret.size();
    cred.CredentialBlob = (LPBYTE)secret.data();
    cred.Persist = CRED_PERSIST_LOCAL_MACHINE;
    return CredWriteW(&cred, 0) != FALSE;
}
bool credRead(const std::string& target, std::vector<uint8_t>& out) {
    std::wstring wt = utf8ToWide(target);
    PCREDENTIALW cred = nullptr;
    if (!CredReadW(wt.c_str(), CRED_TYPE_GENERIC, 0, &cred))
        return false;
    out.assign(cred->CredentialBlob, cred->CredentialBlob + cred->CredentialBlobSize);
    CredFree(cred);
    return true;
}
bool credDelete(const std::string& target) {
    std::wstring wt = utf8ToWide(target);
    if (CredDeleteW(wt.c_str(), CRED_TYPE_GENERIC, 0))
        return true;
    return GetLastError() == ERROR_NOT_FOUND;
}
#else
// POSIX fallback: the wrapped vault key lives in a user-only (0600) file inside the
// application data directory. It is never world-readable and is removed on disable/lock.
std::string credPath(const std::string& target) {
    AppPaths p = AppPaths::discover();
    std::error_code ec;
    std::string dir = p.dataDir + "/credentials";
    fs::create_directories(dir, ec);
    fs::permissions(p.dataDir, fs::perms::owner_all, fs::perm_options::replace, ec);
    fs::permissions(dir, fs::perms::owner_all, fs::perm_options::replace, ec);
    std::string safe;
    for (char c : target) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' ||
            c == '.')
            safe.push_back(c);
        else
            safe.push_back('_');
    }
    return dir + "/" + safe;
}
bool credWrite(const std::string& target, const std::string&, const std::vector<uint8_t>& secret) {
    std::string path = credPath(target);
    int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0)
        return false;
    size_t off = 0;
    while (off < secret.size()) {
        ssize_t n = ::write(fd, secret.data() + off, secret.size() - off);
        if (n <= 0) {
            if (errno == EINTR)
                continue;
            ::close(fd);
            return false;
        }
        off += (size_t)n;
    }
    ::close(fd);
    return true;
}
bool credRead(const std::string& target, std::vector<uint8_t>& out) {
    std::string path = credPath(target);
    std::ifstream f(path, std::ios::binary);
    if (!f)
        return false;
    out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return true;
}
bool credDelete(const std::string& target) {
    std::string path = credPath(target);
    if (::unlink(path.c_str()) == 0)
        return true;
    return errno == ENOENT;
}
#endif

}  // namespace cppterm
