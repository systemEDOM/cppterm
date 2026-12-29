#include "core/net_compat.h"
#include <libssh2.h>
#include <libssh2_sftp.h>
#include "core/ssh.h"
#include "core/text_util.h"
#include "persistence/vault.h"
#include <algorithm>
#include <chrono>
#include <cstring>
#include <fstream>
#include <mutex>
#include <cstdio>

namespace cppterm {

namespace {
std::once_flag g_netOnce;
std::once_flag g_sshOnce;
void initNet() {
    std::call_once(g_netOnce, []() {
        net::globalInit();
        std::call_once(g_sshOnce, []() { libssh2_init(0); });
    });
}
std::string hostKeyTypeName(int t) {
    switch (t) {
        case LIBSSH2_HOSTKEY_TYPE_RSA:
            return "ssh-rsa";
        case LIBSSH2_HOSTKEY_TYPE_DSS:
            return "ssh-dss";
        case LIBSSH2_HOSTKEY_TYPE_ECDSA_256:
            return "ecdsa-sha2-nistp256";
        case LIBSSH2_HOSTKEY_TYPE_ECDSA_384:
            return "ecdsa-sha2-nistp384";
        case LIBSSH2_HOSTKEY_TYPE_ECDSA_521:
            return "ecdsa-sha2-nistp521";
        case LIBSSH2_HOSTKEY_TYPE_ED25519:
            return "ssh-ed25519";
        default:
            return "unknown";
    }
}
std::string sftpErr(LIBSSH2_SFTP* sftp, const char* what) {
    unsigned long e = sftp ? libssh2_sftp_last_error(sftp) : 0;
    const char* msg = "SFTP error";
    switch (e) {
        case LIBSSH2_FX_NO_SUCH_FILE:
            msg = "No such file or directory";
            break;
        case LIBSSH2_FX_PERMISSION_DENIED:
            msg = "Permission denied";
            break;
        case LIBSSH2_FX_FAILURE:
            msg = "The server could not complete the operation";
            break;
        case LIBSSH2_FX_NO_CONNECTION:
            msg = "Connection lost";
            break;
        case LIBSSH2_FX_NO_SPACE_ON_FILESYSTEM:
            msg = "No space left on device";
            break;
        case LIBSSH2_FX_FILE_ALREADY_EXISTS:
            msg = "File already exists";
            break;
        default:
            break;
    }
    return std::string(what) + ": " + msg + " (code " + std::to_string(e) + ")";
}
}  // namespace

SshSession::SshSession() {
    initNet();
}
SshSession::~SshSession() {
    close();
}

unsigned long SshSession::socketHandle() const {
    return (unsigned long)sock_;
}

std::string SshSession::lastErrorText() const {
    if (session_) {
        char* msg = nullptr;
        int len = 0;
        libssh2_session_last_error(session_, &msg, &len, 0);
        if (msg && len > 0)
            return std::string(msg, len);
    }
    return lastError_;
}

std::string SshSession::takeIoError() {
    std::lock_guard<std::mutex> lk(errMutex_);
    std::string e;
    e.swap(ioError_);
    return e;
}

bool SshSession::tcpConnect(const std::string& host, int port, int timeoutMs, std::string& err) {
    struct addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    struct addrinfo* res = nullptr;
    std::string portStr = std::to_string(port);
    if (getaddrinfo(host.c_str(), portStr.c_str(), &hints, &res) != 0 || !res) {
        err = "Could not resolve hostname " + host + ".";
        return false;
    }
    net::socket_t s = net::invalidSocket();
    for (auto* ai = res; ai; ai = ai->ai_next) {
        s = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (s == net::invalidSocket())
            continue;
        net::setNonBlocking(s, true);
        int rc = ::connect(s, ai->ai_addr, (ai->ai_addrlen));
        if (rc != 0) {
            if (net::connectInProgress()) {
                fd_set wf, ef;
                FD_ZERO(&wf);
                FD_ZERO(&ef);
                FD_SET(s, &wf);
                FD_SET(s, &ef);
                timeval tv{timeoutMs / 1000, (timeoutMs % 1000) * 1000};
                int sr = net::selectSockets(nullptr, &wf, &ef, &tv);
                if (sr > 0 && FD_ISSET(s, &wf)) {
                    int soerr = 0;
                    socklen_t sl = sizeof(soerr);
                    getsockopt(s, SOL_SOCKET, SO_ERROR, (char*)&soerr, &sl);
                    if (soerr == 0)
                        rc = 0;
                }
            }
        }
        if (rc == 0) {
            net::setNonBlocking(s, false);
            break;
        }
        net::closeSocket(s);
        s = net::invalidSocket();
    }
    freeaddrinfo(res);
    if (s == net::invalidSocket()) {
        err = "Connection to " + host + ":" + std::to_string(port) + " failed (timed out or refused).";
        return false;
    }
    int one = 1;
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char*)&one, sizeof(one));
    sock_ = (uintptr_t)s;
    return true;
}

SshSession::ConnectResult SshSession::connect(const std::string& host, int port, const std::vector<KnownHost>& known,
                                              int timeoutMs, std::string& err) {
    close();
    host_ = host;
    port_ = port;
    if (!tcpConnect(host, port, timeoutMs, err))
        return ConnectResult::Failed;
    session_ = libssh2_session_init();
    if (!session_) {
        err = "Could not initialize SSH session.";
        close();
        return ConnectResult::Failed;
    }
    libssh2_session_set_timeout(session_, (long)timeoutMs);
    libssh2_session_set_blocking(session_, 1);
    // Modern-only algorithm policy (mirrors docs/security.md 7.1): reject legacy CBC/3DES/RC4,
    // group1/group14-sha1 KEX, MD5/SHA-1 MACs and SHA-1 ssh-rsa signatures. Lists are intersected
    // with what the OpenSSL-backed libssh2 build supports.
    libssh2_session_method_pref(
        session_, LIBSSH2_METHOD_KEX,
        "curve25519-sha256,curve25519-sha256@libssh.org,ecdh-sha2-nistp256,ecdh-sha2-nistp384,ecdh-sha2-nistp521,"
        "diffie-hellman-group-exchange-sha256,diffie-hellman-group16-sha512,diffie-hellman-group18-sha512,diffie-"
        "hellman-group14-sha256");
    libssh2_session_method_pref(
        session_, LIBSSH2_METHOD_HOSTKEY,
        "ssh-ed25519,ecdsa-sha2-nistp256,ecdsa-sha2-nistp384,ecdsa-sha2-nistp521,rsa-sha2-512,rsa-sha2-256");
    const char* ciphers =
        "chacha20-poly1305@openssh.com,aes256-gcm@openssh.com,aes128-gcm@openssh.com,aes256-ctr,aes192-ctr,aes128-ctr";
    libssh2_session_method_pref(session_, LIBSSH2_METHOD_CRYPT_CS, ciphers);
    libssh2_session_method_pref(session_, LIBSSH2_METHOD_CRYPT_SC, ciphers);
    const char* macs = "hmac-sha2-512-etm@openssh.com,hmac-sha2-256-etm@openssh.com,hmac-sha2-512,hmac-sha2-256";
    libssh2_session_method_pref(session_, LIBSSH2_METHOD_MAC_CS, macs);
    libssh2_session_method_pref(session_, LIBSSH2_METHOD_MAC_SC, macs);
    if (libssh2_session_handshake(session_, (libssh2_socket_t)sock_) != 0) {
        err = "SSH handshake failed: " + lastErrorText();
        close();
        return ConnectResult::Failed;
    }
    size_t keyLen = 0;
    int keyType = 0;
    const char* raw = libssh2_session_hostkey(session_, &keyLen, &keyType);
    if (!raw || keyLen == 0) {
        err = "The server did not present a host key.";
        close();
        return ConnectResult::Failed;
    }
    presented_.key_type = hostKeyTypeName(keyType);
    presented_.fingerprint = sha256FingerprintBase64((const uint8_t*)raw, keyLen);
    presented_.public_key =
        presented_.key_type + " " + QByteArray(raw, static_cast<qsizetype>(keyLen)).toBase64().toStdString();
    std::string norm = normalizeHostname(host);
    const KnownHost* match = nullptr;
    for (auto& k : known) {
        if (k.port == port && normalizeHostname(k.hostname) == norm && k.key_type == presented_.key_type) {
            match = &k;
            break;
        }
    }
    if (!match) {
        err = "Unknown host key";
        return ConnectResult::UnknownHostKey;
    }
    if (match->fingerprint_sha256 != presented_.fingerprint) {
        trustedFp_ = match->fingerprint_sha256;
        err = "Host key mismatch";
        return ConnectResult::Mismatch;
    }
    trustedFp_ = match->fingerprint_sha256;
    hostKeyOk_ = true;
    return ConnectResult::Ok;
}

bool SshSession::authenticate(const SshAuth& auth, std::string& err) {
    if (!session_) {
        err = "SSH session is not connected.";
        return false;
    }
    libssh2_session_set_blocking(session_, 1);
    int rc = -1;
    if (auth.kind == SshAuthKind::Password) {
        if (auth.password.empty()) {
            err = "No saved password for this host.";
            return false;
        }
        rc = libssh2_userauth_password_ex(session_, auth.username.c_str(), (unsigned)auth.username.size(),
                                          auth.password.c_str(), (unsigned)auth.password.size(), nullptr);
        if (rc != 0)
            err = "The server rejected the password for " + auth.username + ".";
    } else if (auth.kind == SshAuthKind::Key) {
        if (auth.privateKeyOpenSsh.empty()) {
            err = "No private key is stored for this host.";
            return false;
        }
        const char* pass = (auth.keyPassphrase && !auth.keyPassphrase->empty()) ? auth.keyPassphrase->c_str() : nullptr;
        rc = libssh2_userauth_publickey_frommemory(session_, auth.username.c_str(), auth.username.size(),
                                                   auth.publicKeyOpenSsh.c_str(), auth.publicKeyOpenSsh.size(),
                                                   auth.privateKeyOpenSsh.c_str(), auth.privateKeyOpenSsh.size(), pass);
        if (rc != 0)
            err = "The server rejected the SSH key for " + auth.username + ".";
    } else {
        LIBSSH2_AGENT* agent = libssh2_agent_init(session_);
        if (!agent) {
            err = "The SSH agent is unavailable.";
            return false;
        }
        if (libssh2_agent_connect(agent) != 0) {
            libssh2_agent_free(agent);
            err = "The SSH agent is unavailable.";
            return false;
        }
        if (libssh2_agent_list_identities(agent) != 0) {
            libssh2_agent_disconnect(agent);
            libssh2_agent_free(agent);
            err = "The SSH agent returned no identities.";
            return false;
        }
        struct libssh2_agent_publickey *ident = nullptr, *prev = nullptr;
        bool ok = false;
        while (libssh2_agent_get_identity(agent, &ident, prev) == 0) {
            if (libssh2_agent_userauth(agent, auth.username.c_str(), ident) == 0) {
                ok = true;
                break;
            }
            prev = ident;
        }
        libssh2_agent_disconnect(agent);
        libssh2_agent_free(agent);
        if (!ok) {
            err = "Agent authentication failed: no accepted identity.";
            return false;
        }
        return true;
    }
    if (rc != 0) {
        const char* m = nullptr;
        int len = 0;
        libssh2_session_last_error(session_, (char**)&m, &len, 0);
        return false;
    }
    return true;
}

bool SshSession::startShell(int cols, int rows, std::string& err) {
    if (!session_) {
        err = "SSH session is not connected.";
        return false;
    }
    libssh2_session_set_blocking(session_, 1);
    channel_ = libssh2_channel_open_session(session_);
    if (!channel_) {
        err = "Could not open a shell channel: " + lastErrorText();
        return false;
    }
    const char* term = "xterm-256color";
    if (libssh2_channel_request_pty_ex(channel_, term, (unsigned)std::strlen(term), nullptr, 0, cols, rows, 0, 0) !=
        0) {
        err = "The server refused a pseudo-terminal: " + lastErrorText();
        libssh2_channel_free(channel_);
        channel_ = nullptr;
        return false;
    }
    if (libssh2_channel_shell(channel_) != 0) {
        err = "The server refused to start a shell: " + lastErrorText();
        libssh2_channel_free(channel_);
        channel_ = nullptr;
        return false;
    }
    libssh2_session_set_blocking(session_, 0);
    running_ = true;
    closed_ = false;
    {
        std::lock_guard<std::mutex> lk(resizeMutex_);
        newCols_ = cols;
        newRows_ = rows;
        resizePending_ = false;
    }
    ioThread_ = std::thread([this]() { ioLoop(); });
    return true;
}

void SshSession::sendInput(const std::string& data) {
    if (data.empty())
        return;
    std::lock_guard<std::mutex> lk(inMutex_);
    if (pendingIn_.size() < 4 * 1024 * 1024)
        pendingIn_ += data;
}

void SshSession::requestResize(int cols, int rows) {
    std::lock_guard<std::mutex> lk(resizeMutex_);
    newCols_ = cols;
    newRows_ = rows;
    resizePending_ = true;
}

bool SshSession::takeOutput(std::string& out) {
    std::lock_guard<std::mutex> lk(outMutex_);
    if (pendingOut_.empty())
        return false;
    out.swap(pendingOut_);
    return true;
}

void SshSession::ioLoop() {
    std::string inbuf;
    char buf[65536];
    while (running_.load()) {
        {
            std::lock_guard<std::mutex> lk(inMutex_);
            if (!pendingIn_.empty()) {
                inbuf += pendingIn_;
                pendingIn_.clear();
            }
        }
        // Flush input.
        size_t sent = 0;
        while (sent < inbuf.size()) {
            ssize_t n = libssh2_channel_write_ex(channel_, 0, inbuf.data() + sent, inbuf.size() - sent);
            if (n > 0) {
                sent += (size_t)n;
                continue;
            }
            if (n == LIBSSH2_ERROR_EAGAIN)
                break;
            {
                std::lock_guard<std::mutex> lk(errMutex_);
                ioError_ = "The SSH connection was closed.";
            }
            running_ = false;
            break;
        }
        if (sent > 0)
            inbuf.erase(0, sent);
        if (inbuf.size() > 4 * 1024 * 1024)
            inbuf.clear();
        if (!running_.load())
            break;

        {
            std::lock_guard<std::mutex> lk(resizeMutex_);
            if (resizePending_) {
                int rc = libssh2_channel_request_pty_size_ex(channel_, newCols_, newRows_, 0, 0);
                if (rc == 0)
                    resizePending_ = false;
                else if (rc != LIBSSH2_ERROR_EAGAIN)
                    resizePending_ = false;
            }
        }

        bool backlog = false;
        {
            std::lock_guard<std::mutex> lk(outMutex_);
            backlog = pendingOut_.size() > 2 * 1024 * 1024;
        }
        if (!backlog) {
            for (int stream = 0; stream < 2; ++stream) {
                while (running_.load()) {
                    ssize_t n = libssh2_channel_read_ex(channel_, stream, buf, sizeof(buf));
                    if (n > 0) {
                        std::lock_guard<std::mutex> lk(outMutex_);
                        pendingOut_.append(buf, (size_t)n);
                        if (pendingOut_.size() > 2 * 1024 * 1024)
                            break;
                        continue;
                    }
                    if (n == LIBSSH2_ERROR_EAGAIN)
                        break;
                    if (n == 0) {
                        if (libssh2_channel_eof(channel_)) {
                            running_ = false;
                            closed_ = true;
                        }
                        break;
                    }
                    {
                        std::lock_guard<std::mutex> lk(errMutex_);
                        if (ioError_.empty())
                            ioError_ = "The SSH connection was closed.";
                    }
                    running_ = false;
                    closed_ = true;
                    break;
                }
                if (!running_.load())
                    break;
            }
        }
        if (!running_.load())
            break;
        fd_set rf;
        FD_ZERO(&rf);
        FD_SET((net::socket_t)sock_, &rf);
        timeval tv{0, 15000};
        net::selectSockets(&rf, nullptr, nullptr, &tv);
    }
    closed_ = true;
}

// ---------------- SFTP ----------------
bool SshSession::sftpInit(std::string& err) {
    if (!session_) {
        err = "SSH session is not connected.";
        return false;
    }
    libssh2_session_set_blocking(session_, 1);
    sftp_ = libssh2_sftp_init(session_);
    if (!sftp_) {
        err = "Could not start the SFTP subsystem: " + lastErrorText();
        return false;
    }
    return true;
}
void SshSession::sftpShutdown() {
    if (sftp_) {
        libssh2_sftp_shutdown(sftp_);
        sftp_ = nullptr;
    }
}
bool SshSession::sftpHome(std::string& home, std::string& err) {
    if (!sftp_) {
        err = "SFTP is not connected.";
        return false;
    }
    char buf[4096];
    int n = libssh2_sftp_realpath(sftp_, ".", buf, sizeof(buf) - 1);
    if (n < 0) {
        err = sftpErr(sftp_, "Could not resolve the remote home directory");
        return false;
    }
    buf[std::min(n, (int)sizeof(buf) - 1)] = 0;
    std::string p(buf, strnlen(buf, sizeof(buf)));
    if (p.empty())
        p = ".";
    if (p.size() > 1 && p.back() == '/')
        p.pop_back();
    home = p;
    return true;
}
bool SshSession::sftpList(const std::string& path, std::vector<FileEntry>& out, std::string& err) {
    out.clear();
    if (!sftp_) {
        err = "SFTP is not connected.";
        return false;
    }
    std::string p = path.empty() ? "." : path;
    LIBSSH2_SFTP_HANDLE* h = libssh2_sftp_open_ex(sftp_, p.c_str(), (unsigned)p.size(), 0, 0, LIBSSH2_SFTP_OPENDIR);
    if (!h) {
        err = sftpErr(sftp_, "Couldn't open folder");
        return false;
    }
    char nameBuf[1024], longBuf[4096];
    LIBSSH2_SFTP_ATTRIBUTES attrs{};
    while (true) {
        int rc = libssh2_sftp_readdir_ex(h, nameBuf, sizeof(nameBuf) - 1, longBuf, sizeof(longBuf) - 1, &attrs);
        if (rc == 0)
            break;
        if (rc < 0) {
            libssh2_sftp_close_handle(h);
            err = sftpErr(sftp_, "Couldn't read folder");
            return false;
        }
        nameBuf[std::min(rc, (int)sizeof(nameBuf) - 1)] = 0;
        std::string name(nameBuf);
        if (name == "." || name == "..")
            continue;
        bool isDir = (attrs.flags & LIBSSH2_SFTP_ATTR_PERMISSIONS) && ((attrs.permissions & 0170000) == 0040000);
        FileEntry fe;
        fe.name = name;
        fe.kind = isDir ? FileKind::Dir : kindForName(name);
        fe.size = isDir ? 0 : (uint64_t)attrs.filesize;
        fe.modified = formatDate((int64_t)attrs.mtime * 1000LL);
        out.push_back(std::move(fe));
    }
    libssh2_sftp_close_handle(h);
    std::sort(out.begin(), out.end(), [](const FileEntry& a, const FileEntry& b) {
        if ((a.kind == FileKind::Dir) != (b.kind == FileKind::Dir))
            return a.kind == FileKind::Dir;
        std::string la = lowerAscii(a.name), lb = lowerAscii(b.name);
        return la < lb;
    });
    return true;
}
bool SshSession::sftpMkdir(const std::string& path, std::string& err) {
    if (!sftp_) {
        err = "SFTP is not connected.";
        return false;
    }
    if (libssh2_sftp_mkdir_ex(sftp_, path.c_str(), (unsigned)path.size(), 0755) != 0) {
        err = sftpErr(sftp_, "Could not create folder");
        return false;
    }
    return true;
}
bool SshSession::sftpRename(const std::string& from, const std::string& to, std::string& err) {
    if (!sftp_) {
        err = "SFTP is not connected.";
        return false;
    }
    if (libssh2_sftp_rename_ex(sftp_, from.c_str(), (unsigned)from.size(), to.c_str(), (unsigned)to.size(),
                               LIBSSH2_SFTP_RENAME_OVERWRITE | LIBSSH2_SFTP_RENAME_ATOMIC |
                                   LIBSSH2_SFTP_RENAME_NATIVE) != 0) {
        err = sftpErr(sftp_, "Could not rename");
        return false;
    }
    return true;
}
bool SshSession::sftpUnlink(const std::string& path, std::string& err) {
    if (!sftp_) {
        err = "SFTP is not connected.";
        return false;
    }
    if (libssh2_sftp_unlink_ex(sftp_, path.c_str(), (unsigned)path.size()) != 0) {
        err = sftpErr(sftp_, "Could not delete");
        return false;
    }
    return true;
}
bool SshSession::sftpStat(const std::string& path, bool& exists, uint64_t& size, bool& isDir, std::string& err) {
    exists = false;
    size = 0;
    isDir = false;
    if (!sftp_) {
        err = "SFTP is not connected.";
        return false;
    }
    LIBSSH2_SFTP_ATTRIBUTES attrs{};
    int rc = libssh2_sftp_stat_ex(sftp_, path.c_str(), (unsigned)path.size(), LIBSSH2_SFTP_STAT, &attrs);
    if (rc != 0) {
        if (libssh2_sftp_last_error(sftp_) == LIBSSH2_FX_NO_SUCH_FILE)
            return true;
        err = sftpErr(sftp_, "Could not inspect remote path");
        return false;
    }
    exists = true;
    size = (uint64_t)attrs.filesize;
    isDir = (attrs.flags & LIBSSH2_SFTP_ATTR_PERMISSIONS) && ((attrs.permissions & 0170000) == 0040000);
    return true;
}
bool SshSession::sftpDownload(const std::string& remotePath, const std::string& localPath,
                              const std::function<void(uint64_t, uint64_t)>& progress, std::string& err,
                              const std::atomic<bool>* cancel) {
    if (!sftp_) {
        err = "SFTP is not connected.";
        return false;
    }
    if (cancel && cancel->load()) {
        err = "Cancelled";
        return false;
    }
    bool exists = false;
    uint64_t total = 0;
    bool isDir = false;
    if (!sftpStat(remotePath, exists, total, isDir, err))
        return false;
    if (!exists) {
        err = "No such file or directory";
        return false;
    }
    if (isDir) {
        err = "Folders can't be downloaded";
        return false;
    }
    LIBSSH2_SFTP_HANDLE* h = libssh2_sftp_open_ex(sftp_, remotePath.c_str(), (unsigned)remotePath.size(),
                                                  LIBSSH2_FXF_READ, 0, LIBSSH2_SFTP_OPENFILE);
    if (!h) {
        err = sftpErr(sftp_, "Could not open remote file");
        return false;
    }
    std::ofstream out(localPath, std::ios::binary | std::ios::trunc);
    if (!out) {
        libssh2_sftp_close_handle(h);
        err = "Could not create local file";
        return false;
    }
    std::vector<char> buf(65536);
    uint64_t done = 0;
    bool ok = true;
    while (true) {
        if (cancel && cancel->load()) {
            err = "Cancelled";
            ok = false;
            break;
        }
        ssize_t n = libssh2_sftp_read(h, buf.data(), buf.size());
        if (n > 0) {
            if (cancel && cancel->load()) {
                err = "Cancelled";
                ok = false;
                break;
            }
            out.write(buf.data(), n);
            if (!out) {
                err = "Could not write local file";
                ok = false;
                break;
            }
            done += (uint64_t)n;
            if (progress)
                progress(done, total);
            continue;
        }
        if (n == 0)
            break;
        err = sftpErr(sftp_, "Download failed");
        ok = false;
        break;
    }
    if (ok && cancel && cancel->load()) {
        err = "Cancelled";
        ok = false;
    }
    out.close();
    libssh2_sftp_close_handle(h);
    return ok;
}
bool SshSession::sftpUpload(const std::string& localPath, const std::string& remotePath,
                            const std::function<void(uint64_t, uint64_t)>& progress, std::string& err,
                            const std::atomic<bool>* cancel) {
    if (!sftp_) {
        err = "SFTP is not connected.";
        return false;
    }
    if (cancel && cancel->load()) {
        err = "Cancelled";
        return false;
    }
    std::ifstream in(localPath, std::ios::binary);
    if (!in) {
        err = "Could not open local file";
        return false;
    }
    in.seekg(0, std::ios::end);
    uint64_t total = (uint64_t)in.tellg();
    in.seekg(0, std::ios::beg);
    LIBSSH2_SFTP_HANDLE* h =
        libssh2_sftp_open_ex(sftp_, remotePath.c_str(), (unsigned)remotePath.size(),
                             LIBSSH2_FXF_WRITE | LIBSSH2_FXF_CREAT | LIBSSH2_FXF_TRUNC, 0644, LIBSSH2_SFTP_OPENFILE);
    if (!h) {
        err = sftpErr(sftp_, "Could not open remote file for writing");
        return false;
    }
    std::vector<char> buf(65536);
    uint64_t done = 0;
    bool ok = true;
    while (in) {
        if (cancel && cancel->load()) {
            err = "Cancelled";
            ok = false;
            break;
        }
        in.read(buf.data(), (std::streamsize)buf.size());
        std::streamsize got = in.gcount();
        if (got <= 0)
            break;
        size_t off = 0;
        while (off < (size_t)got) {
            if (cancel && cancel->load()) {
                err = "Cancelled";
                ok = false;
                break;
            }
            ssize_t n = libssh2_sftp_write(h, buf.data() + off, (size_t)got - off);
            if (n > 0) {
                off += (size_t)n;
                continue;
            }
            if (n == LIBSSH2_ERROR_EAGAIN)
                continue;
            err = sftpErr(sftp_, "Upload failed");
            ok = false;
            break;
        }
        if (!ok)
            break;
        done += (uint64_t)got;
        if (progress)
            progress(done, total);
    }
    if (ok && cancel && cancel->load()) {
        err = "Cancelled";
        ok = false;
    }
    libssh2_sftp_close_handle(h);
    return ok;
}

LIBSSH2_CHANNEL* SshSession::openDirectTcpip(const std::string& targetHost, int targetPort, std::string& err) {
    if (!session_) {
        err = "SSH session is not connected.";
        return nullptr;
    }
    LIBSSH2_CHANNEL* ch = libssh2_channel_direct_tcpip_ex(session_, targetHost.c_str(), targetPort, "127.0.0.1", 0);
    if (!ch)
        err = "Could not open forwarded channel: " + lastErrorText();
    return ch;
}

void SshSession::close() {
    if (ioThread_.joinable()) {
        running_ = false;
        ioThread_.join();
    }
    if (session_)
        libssh2_session_set_blocking(session_, 1);
    if (sftp_) {
        libssh2_sftp_shutdown(sftp_);
        sftp_ = nullptr;
    }
    if (channel_) {
        libssh2_channel_close(channel_);
        libssh2_channel_free(channel_);
        channel_ = nullptr;
    }
    if (session_) {
        libssh2_session_disconnect(session_, "Closing");
        libssh2_session_free(session_);
        session_ = nullptr;
    }
    if (sock_ != ~0ULL) {
        net::closeSocket((net::socket_t)sock_);
        sock_ = ~0ULL;
    }
    closed_ = true;
    running_ = false;
    {
        std::lock_guard<std::mutex> lk(inMutex_);
        pendingIn_.clear();
    }
}

// ---------------- Local forwarding ----------------
struct LocalForwarder::Impl {
    std::atomic<bool> running{false};
    net::socket_t listenSock = net::invalidSocket();
    std::thread acceptThread;
    std::string bindHost, sshHost, targetHost;
    int bindPort = 0, sshPort = 22, targetPort = 0;
    std::vector<KnownHost> known;
    SshAuth auth;
    std::atomic<int>* connCount = nullptr;
    mutable std::mutex errMutex;
    std::string err;

    void setErr(const std::string& e) {
        std::lock_guard<std::mutex> lk(errMutex);
        err = e;
    }

    void handleClient(net::socket_t client) {
        if (connCount)
            ++(*connCount);
        auto dec = [&]() {
            if (connCount)
                --(*connCount);
        };
        SshSession ssh;
        std::string error;
        auto res = ssh.connect(sshHost, sshPort, known, 10000, error);
        if (res != SshSession::ConnectResult::Ok) {
            net::closeSocket(client);
            dec();
            return;
        }
        if (!ssh.authenticate(auth, error)) {
            net::closeSocket(client);
            dec();
            return;
        }
        libssh2_session_set_blocking(ssh.rawSession(), 1);
        LIBSSH2_SESSION* sess = ssh.rawSession();
        LIBSSH2_CHANNEL* ch = libssh2_channel_direct_tcpip_ex(sess, targetHost.c_str(), targetPort, "127.0.0.1", 0);
        if (!ch) {
            net::closeSocket(client);
            ssh.close();
            dec();
            return;
        }
        libssh2_session_set_blocking(sess, 0);
        net::setNonBlocking(client, true);
        std::string toChannel, toClient;
        char buf[65536];
        bool alive = true;
        while (running.load() && alive) {
            // client -> channel
            if (toChannel.size() < 2 * 1024 * 1024) {
                int n = recv(client, buf, sizeof(buf), 0);
                if (n > 0)
                    toChannel.append(buf, (size_t)n);
                else if (n == 0)
                    alive = false;
                else if (!net::wouldBlock())
                    alive = false;
            }
            size_t sent = 0;
            while (sent < toChannel.size()) {
                ssize_t n = libssh2_channel_write_ex(ch, 0, toChannel.data() + sent, toChannel.size() - sent);
                if (n > 0) {
                    sent += (size_t)n;
                    continue;
                }
                if (n == LIBSSH2_ERROR_EAGAIN)
                    break;
                alive = false;
                break;
            }
            if (sent)
                toChannel.erase(0, sent);
            // channel -> client
            while (alive) {
                ssize_t n = libssh2_channel_read_ex(ch, 0, buf, sizeof(buf));
                if (n > 0) {
                    size_t off = 0;
                    while (off < (size_t)n) {
                        int s = send(client, buf + off, (int)(n - off), 0);
                        if (s > 0)
                            off += (size_t)s;
                        else
                            break;
                    }
                    if (toClient.size() > 4 * 1024 * 1024) {
                        alive = false;
                    }
                    continue;
                }
                if (n == 0) {
                    if (libssh2_channel_eof(ch))
                        alive = false;
                    break;
                }
                if (n == LIBSSH2_ERROR_EAGAIN)
                    break;
                alive = false;
                break;
            }
            fd_set rf;
            FD_ZERO(&rf);
            FD_SET((net::socket_t)ssh.socketHandle(), &rf);
            FD_SET(client, &rf);
            timeval tv{0, 15000};
            net::selectSockets(&rf, nullptr, nullptr, &tv);
        }
        libssh2_session_set_blocking(sess, 1);
        libssh2_channel_close(ch);
        libssh2_channel_free(ch);
        net::closeSocket(client);
        ssh.close();
        dec();
    }

    void acceptLoop() {
        while (running.load()) {
            fd_set rf;
            FD_ZERO(&rf);
            FD_SET(listenSock, &rf);
            timeval tv{0, 100000};
            int sr = net::selectSockets(&rf, nullptr, nullptr, &tv);
            if (sr <= 0)
                continue;
            if (!running.load())
                break;
            net::socket_t c = accept(listenSock, nullptr, nullptr);
            if (c == net::invalidSocket())
                continue;
            std::thread([this, c]() { handleClient(c); }).detach();
        }
    }
};

LocalForwarder::LocalForwarder() : d(new Impl()) {}
LocalForwarder::~LocalForwarder() {
    stop();
    delete d;
}

bool LocalForwarder::start(const std::string& bindHost, int bindPort, const std::string& sshHost, int sshPort,
                           const std::vector<KnownHost>& known, const SshAuth& auth, const std::string& targetHost,
                           int targetPort, std::string& err, std::atomic<int>* connCount) {
    stop();
    initNet();
    d->bindHost = bindHost;
    d->bindPort = bindPort;
    d->sshHost = sshHost;
    d->sshPort = sshPort;
    d->targetHost = targetHost;
    d->targetPort = targetPort;
    d->known = known;
    d->auth = auth;
    d->connCount = connCount;
    struct addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    hints.ai_flags = AI_PASSIVE;
    struct addrinfo* res = nullptr;
    std::string ps = std::to_string(bindPort);
    if (getaddrinfo(bindHost.empty() ? nullptr : bindHost.c_str(), ps.c_str(), &hints, &res) != 0 || !res) {
        err = "Could not resolve bind address " + bindHost + ".";
        return false;
    }
    net::socket_t s = net::invalidSocket();
    for (auto* ai = res; ai; ai = ai->ai_next) {
        s = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (s == net::invalidSocket())
            continue;
        int one = 1;
        setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char*)&one, sizeof(one));
        if (bind(s, ai->ai_addr, (socklen_t)ai->ai_addrlen) == 0 && listen(s, SOMAXCONN) == 0)
            break;
        net::closeSocket(s);
        s = net::invalidSocket();
    }
    freeaddrinfo(res);
    if (s == net::invalidSocket()) {
        err =
            "Could not listen on " + bindHost + ":" + std::to_string(bindPort) + " (port in use or permission denied).";
        return false;
    }
    d->listenSock = s;
    d->running = true;
    d->acceptThread = std::thread([this]() { d->acceptLoop(); });
    return true;
}

void LocalForwarder::stop() {
    if (!d)
        return;
    d->running = false;
    if (d->listenSock != net::invalidSocket()) {
        net::closeSocket(d->listenSock);
        d->listenSock = net::invalidSocket();
    }
    if (d->acceptThread.joinable())
        d->acceptThread.join();
}

bool LocalForwarder::running() const {
    return d && d->running.load();
}
std::string LocalForwarder::lastError() const {
    std::lock_guard<std::mutex> lk(d->errMutex);
    return d->err;
}

}  // namespace cppterm
