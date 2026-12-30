#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

struct HostIdentity {
    std::string id;
    std::string host_id;
    std::string username;
    std::string auth_method = "password";  // password | key | agent
    std::optional<std::string> key_id;
    std::vector<uint8_t> password_sealed;
    bool is_default = false;
    int64_t created_at = 0, updated_at = 0;
};

struct Host {
    std::string id, label, hostname;
    int port = 22;
    std::optional<std::string> group_id;
    std::vector<std::string> tags;
    bool favorite = false;
    std::string notes;
    int64_t created_at = 0, updated_at = 0;
    std::vector<HostIdentity> identities;

    // Default identity: the one flagged is_default, otherwise the first identity (nullptr when none).
    const HostIdentity* defaultIdentity() const;
    HostIdentity* defaultIdentity();
    const HostIdentity* identityById(const std::string& id) const;
    HostIdentity* identityById(const std::string& id);
    // Case-insensitive, trimmed username comparison.
    const HostIdentity* identityByUsername(const std::string& username) const;
    HostIdentity* identityByUsername(const std::string& username);
};
