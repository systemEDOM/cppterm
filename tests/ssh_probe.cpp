#include "core/ssh.h"
#include "persistence/vault.h"
#include <cstdio>
#include <thread>
#include <chrono>
int main() {
    cppterm::SshSession ssh;
    std::string err;
    auto res = ssh.connect("127.0.0.1", 2222, {}, 10000, err);
    std::printf("connect result=%d err=[%s] presented=%s %s\n", (int)res, err.c_str(),
                ssh.presentedKey().key_type.c_str(), ssh.presentedKey().fingerprint.c_str());
    if (res != cppterm::SshSession::ConnectResult::UnknownHostKey && res != cppterm::SshSession::ConnectResult::Ok)
        return 1;
    cppterm::SshAuth auth;
    auth.username = "dev";
    auth.kind = cppterm::SshAuthKind::Password;
    auth.password = "devpass";
    if (!ssh.authenticate(auth, err)) {
        std::printf("auth failed: [%s]\n", err.c_str());
        return 2;
    }
    std::printf("auth ok\n");
    if (!ssh.startShell(100, 30, err)) {
        std::printf("shell failed: [%s]\n", err.c_str());
        return 3;
    }
    std::printf("shell started\n");
    ssh.sendInput("echo hello-libssh2\r");
    std::string out;
    for (int i = 0; i < 60; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        std::string chunk;
        if (ssh.takeOutput(chunk))
            out += chunk;
        if (out.find("hello-libssh2") != std::string::npos)
            break;
    }
    std::printf("output len=%zu closed=%d ioerr=[%s]\n---\n%s\n---\n", out.size(), (int)ssh.isClosed(),
                ssh.takeIoError().c_str(), out.substr(0, 600).c_str());
    // SFTP check on a separate connection.
    cppterm::SshSession s2;
    std::string e2;
    auto r2 = s2.connect("127.0.0.1", 2222, {}, 10000, e2);
    std::printf("sftp connect=%d\n", (int)r2);
    cppterm::SshAuth a2 = auth;
    if (s2.authenticate(a2, e2) && s2.sftpInit(e2)) {
        std::string home;
        bool h = s2.sftpHome(home, e2);
        std::printf("sftp home ok=%d [%s] err=[%s]\n", (int)h, home.c_str(), e2.c_str());
        std::vector<FileEntry> entries;
        bool l = s2.sftpList("/", entries, e2);
        std::printf("sftp list ok=%d count=%zu err=[%s]\n", (int)l, entries.size(), e2.c_str());
        for (auto& x : entries)
            std::printf("  %s %s %llu\n", x.name.c_str(), x.kind == FileKind::Dir ? "DIR" : "FILE",
                        (unsigned long long)x.size);
    } else
        std::printf("sftp init/auth failed: [%s]\n", e2.c_str());
    return 0;
}
