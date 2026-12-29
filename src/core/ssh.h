// libssh2-based SSH/SFTP transport for the C++ rewrite (OpenSSL-backed libssh2; POSIX/Windows via net_compat.h).
#pragma once
#include <string>
#include <vector>
#include <optional>
#include <functional>
#include <atomic>
#include <mutex>
#include <thread>
#include "models/model.h"
#include <libssh2.h>
#include <libssh2_sftp.h>

namespace cppterm {

struct HostKeyInfo {
    std::string key_type;
    std::string fingerprint;  // SHA256:<base64>
    std::string public_key;   // "<type> <base64-blob>"
};

enum class SshAuthKind { Password, Key, Agent };

struct SshAuth {
    std::string username;
    SshAuthKind kind = SshAuthKind::Password;
    std::string password;
    std::string privateKeyOpenSsh;
    std::string publicKeyOpenSsh;
    std::optional<std::string> keyPassphrase;
};

class SshSession {
public:
    enum class ConnectResult { Ok, UnknownHostKey, Mismatch, Failed };

    SshSession();
    ~SshSession();
    SshSession(const SshSession&) = delete;
    SshSession& operator=(const SshSession&) = delete;

    // Connect + host-key verification (no credentials sent yet).
    ConnectResult connect(const std::string& host, int port, const std::vector<KnownHost>& known, int timeoutMs,
                          std::string& err);
    const HostKeyInfo& presentedKey() const { return presented_; }
    const std::string& trustedFingerprint() const { return trustedFp_; }
    const std::string& remoteAddress() const { return host_; }
    int remotePort() const { return port_; }

    // Authenticate after host-key verification succeeded.
    bool authenticate(const SshAuth& auth, std::string& err);

    // Interactive PTY shell. Spawns a background reader/writer loop.
    bool startShell(int cols, int rows, std::string& err);
    void sendInput(const std::string& data);
    void requestResize(int cols, int rows);
    // Moves buffered remote output into out (UTF-8 bytes as received). Returns true if any.
    bool takeOutput(std::string& out);
    bool isClosed() const { return closed_.load(); }
    std::string takeIoError();

    // Blocking SFTP subsystem (call before startShell, or on a dedicated SFTP session).
    bool sftpInit(std::string& err);
    void sftpShutdown();
    bool sftpHome(std::string& home, std::string& err);
    bool sftpList(const std::string& path, std::vector<FileEntry>& out, std::string& err);
    bool sftpMkdir(const std::string& path, std::string& err);
    bool sftpRename(const std::string& from, const std::string& to, std::string& err);
    bool sftpUnlink(const std::string& path, std::string& err);
    bool sftpStat(const std::string& path, bool& exists, uint64_t& size, bool& isDir, std::string& err);
    bool sftpDownload(const std::string& remotePath, const std::string& localPath,
                      const std::function<void(uint64_t done, uint64_t total)>& progress, std::string& err,
                      const std::atomic<bool>* cancel = nullptr);
    bool sftpUpload(const std::string& localPath, const std::string& remotePath,
                    const std::function<void(uint64_t done, uint64_t total)>& progress, std::string& err,
                    const std::atomic<bool>* cancel = nullptr);

    // Direct-tcpip channel over this authenticated session (for forwarders).
    LIBSSH2_CHANNEL* openDirectTcpip(const std::string& targetHost, int targetPort, std::string& err);
    LIBSSH2_SESSION* rawSession() const { return session_; }
    unsigned long socketHandle() const;

    void close();
    std::string lastErrorText() const;

private:
    std::string host_;
    int port_ = 22;
    uintptr_t sock_ = ~0ULL;
    LIBSSH2_SESSION* session_ = nullptr;
    LIBSSH2_CHANNEL* channel_ = nullptr;
    LIBSSH2_SFTP* sftp_ = nullptr;
    HostKeyInfo presented_;
    std::string trustedFp_;
    bool hostKeyOk_ = false;
    std::string lastError_;

    std::thread ioThread_;
    std::atomic<bool> running_{false};
    std::atomic<bool> closed_{false};
    std::mutex inMutex_, outMutex_, errMutex_;
    std::string pendingIn_, pendingOut_, ioError_;
    std::atomic<bool> resizePending_{false};
    int newCols_ = 80, newRows_ = 24;
    std::mutex resizeMutex_;

    void ioLoop();
    bool tcpConnect(const std::string& host, int port, int timeoutMs, std::string& err);
    bool openFileRemote(const std::string& path, bool write, bool& exists, uint64_t& total, std::string& err);
};

// TCP listener for local (-L) forwarding: each accepted client gets its own SSH session + direct-tcpip channel.
class LocalForwarder {
public:
    LocalForwarder();
    ~LocalForwarder();
    bool start(const std::string& bindHost, int bindPort, const std::string& sshHost, int sshPort,
               const std::vector<KnownHost>& known, const SshAuth& auth, const std::string& targetHost, int targetPort,
               std::string& err, std::atomic<int>* connCount = nullptr);
    void stop();
    bool running() const;
    std::string lastError() const;

private:
    struct Impl;
    Impl* d = nullptr;
};

}  // namespace cppterm
