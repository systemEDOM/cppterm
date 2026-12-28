// Crypto primitives shared by the vault and export/import (libsodium).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "models/ssh_key.h"

namespace cppterm {

void ensureSodium();

bool deriveKeyArgon2id(const std::string& password, const uint8_t* salt, size_t saltLen, uint32_t memKiB, uint32_t ops,
                       uint32_t parallelism, uint8_t outKey[32]);
std::vector<uint8_t> aeadEncrypt(const uint8_t key[32], const uint8_t nonce[24], const std::string& aad,
                                 const uint8_t* pt, size_t ptLen);
bool aeadDecrypt(const uint8_t key[32], const uint8_t nonce[24], const std::string& aad, const uint8_t* ct,
                 size_t ctLen, std::vector<uint8_t>& out);
void randomBytes(uint8_t* out, size_t n);
std::string sha256FingerprintBase64(const uint8_t* data, size_t len);
// Generates a fresh Ed25519 key pair and its unencrypted OpenSSH private-key armor.
bool generateEd25519OpenSshKey(const std::string& name, const std::string& comment, SshKey& outKey,
                               std::string& privateArmor);

}  // namespace cppterm
