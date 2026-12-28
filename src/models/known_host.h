#pragma once
#include <cstdint>
#include <string>

struct KnownHost {
    std::string id, hostname;
    int port = 22;
    std::string key_type, public_key, fingerprint_sha256;
    int64_t added_at = 0;
};
