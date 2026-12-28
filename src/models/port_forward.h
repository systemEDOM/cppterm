#pragma once
#include <cstdint>
#include <optional>
#include <string>

struct PortForward {
    std::string id, host_id, name, kind = "local";  // local | remote | dynamic
    std::string bind_host = "127.0.0.1";
    int bind_port = 0;
    std::optional<std::string> target_host;
    std::optional<int> target_port;
    bool auto_start = false;
    int64_t created_at = 0, updated_at = 0;
};
