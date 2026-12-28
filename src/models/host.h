#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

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
