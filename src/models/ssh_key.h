#pragma once
#include <cstdint>
#include <string>
#include <vector>

struct SshKey {
    std::string id, name, key_type, fingerprint_sha256, public_key;
    bool has_passphrase = false;
    int64_t created_at = 0, updated_at = 0;
    // live-only sealed material (never displayed; decrypted only on demand)
    std::vector<uint8_t> private_key_sealed, passphrase_sealed;
};
