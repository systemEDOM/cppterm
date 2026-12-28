// Domain model + demo data for the CppTerm C++ rewrite.
#pragma once
#include <string>
#include <vector>
#include <map>
#include <optional>
#include <cstdint>
#include <algorithm>

struct Group {
    std::string id, name;
    int sort_order = 0;
    int64_t created_at = 0, updated_at = 0;
};

struct SshKey {
    std::string id, name, key_type, fingerprint_sha256, public_key;
    bool has_passphrase = false;
    int64_t created_at = 0, updated_at = 0;
    // live-only sealed material (never displayed; decrypted only on demand)
    std::vector<uint8_t> private_key_sealed, passphrase_sealed;
};

struct Host {
    std::string id, label, hostname;
    int port = 22;
    std::string username;
    std::string auth_method = "password";  // password | key | agent
    std::optional<std::string> key_id, group_id;
    std::vector<std::string> tags;
    bool favorite = false;
    std::string notes;
    int64_t created_at = 0, updated_at = 0;
    std::vector<uint8_t> password_sealed;
};

struct KnownHost {
    std::string id, hostname;
    int port = 22;
    std::string key_type, public_key, fingerprint_sha256;
    int64_t added_at = 0;
};

struct Snippet {
    std::string id, name, command, description;
    int64_t created_at = 0, updated_at = 0;
};

struct PortForward {
    std::string id, host_id, name, kind = "local";  // local | remote | dynamic
    std::string bind_host = "127.0.0.1";
    int bind_port = 0;
    std::optional<std::string> target_host;
    std::optional<int> target_port;
    bool auto_start = false;
    int64_t created_at = 0, updated_at = 0;
};

enum class FileKind { Dir, File, Config, Script, Markdown, Archive, Image, Binary };

struct FileEntry {
    std::string name;
    FileKind kind = FileKind::File;
    uint64_t size = 0;
    std::string modified;
};

struct DemoData {
    std::vector<Group> groups;
    std::vector<Host> hosts;
    std::vector<SshKey> keys;
    std::vector<KnownHost> known_hosts;
    std::vector<Snippet> snippets;
    std::vector<PortForward> forwards;
    std::vector<std::string> mismatch_hosts;

    static DemoData seed();
    static DemoData empty() { return DemoData{}; }
    const Group* groupById(const std::string& id) const;
    const SshKey* keyById(const std::string& id) const;
    const Host* hostById(const std::string& id) const;
    Host* hostById(const std::string& id);
    const Host* hostByLabel(const std::string& label) const;
    std::string groupName(const std::optional<std::string>& id) const;
    std::string keyName(const std::optional<std::string>& id) const;
    const KnownHost* knownFor(const std::string& hostname, int port) const;
    // (key_type, fingerprint, public_key)
    struct PresentedKey {
        std::string key_type, fingerprint, public_key;
    };
    PresentedKey presentedKey(const std::string& label, const std::string& hostname, int port) const;
};

namespace demo_ids {
inline const std::string T_NOV_18 = "2026-11-18T00:00:00Z";
}

namespace fps {
inline const char* PROD_WEB_01 = "SHA256:9Yb3kQ2mXr7vNp4tLc8wZf1sHd6jFgEu0iAoK5nR2xB";
inline const char* PROD_WEB_02 = "SHA256:4Tg8mWq1sKz6xNc3vPb9rLf2yHd7jEuAa0iXoM5nR1qC";
inline const char* DB_PRIMARY = "SHA256:Kp2vR7xN4mQ9tYb1cWz8sHd3jF6aGuE0iXoK5rM2nBvQ";
inline const char* STAGING_API = "SHA256:2Wq9mXr4kTz7xNc1vPb6sLf3yHd8jEuAa0iXoM2nR5qD";
inline const char* BASTION = "SHA256:Lc7vNp2xQr9mTb4tYw8sHd1jF3aGuE5iXoK6rM2nBzR";
inline const char* CI_RUNNER = "SHA256:6Hz3mVq8sKz2xNc9vPb5rLf1yHd4jEuAa7iXoM9nR3qF";
inline const char* CI_RUNNER_CHANGED = "SHA256:7hV1pQzR0mNc5xTg8kLb2yWs4dJf6aEu9iXoK3rM1nC";
inline const char* KEY_PROD_DEPLOY = "SHA256:0dPq7xR2mVk9sTb4tYw1sHd8jF3aGuE6iXoK2rM5nLc";
inline const char* KEY_STAGING_CI = "SHA256:8mWq3xNz6kTb1sYw9rHd4jF2aGuE7iXoK5rM3nPv";
inline const char* KEY_OPS = "SHA256:5rVp8xQm2kTz4sNb7wHd9jF1aGuE3iXoK6rM8nLc";
inline const char* KEY_LEGACY_RSA = "SHA256:1xKz6mVq9sTb3tYw5rHd2jF7aGuE8iXoK4rM1nPv";
inline const char* KEY_LAPTOP = "SHA256:3pQm7xRz2kVb9sNc4wHd6jF1aGuE5iXoK8rM3nTb";
inline const char* KEY_BACKUP = "SHA256:8tWq2xNz5kMb7sYc1rHd3jF6aGuE9iXoK2rM4nVc";
}  // namespace fps

std::string synthFingerprint(const std::string& seed);
std::string synthPublicKey(const std::string& key_type, const std::string& seed, const std::string& comment);
std::string keyPublic(const std::string& blob, const std::string& comment);
FileKind kindForName(const std::string& name);
std::map<std::string, std::vector<FileEntry>> localDirs();
std::map<std::string, std::vector<FileEntry>> remoteDirs();
std::string formatSize(uint64_t bytes);
std::string formatDate(int64_t epochMs);
int64_t nowMillis();
std::string newUuid();
std::string hostTarget(const std::string& hostname, int port, const std::string& username);
std::string hostTargetFull(const std::string& hostname, int port, const std::string& username);
std::string normalizeHostname(const std::string& h);
std::string hostNaturalKey(const std::string& hostname, int port, const std::string& username);
std::string authMethodName(const std::string& m);
