#include "persistence/vault_crypto.h"
#include <QByteArray>
#include <sodium.h>

namespace cppterm {

namespace {
bool g_sodium = false;
}  // namespace

void ensureSodium() {
    if (!g_sodium) {
        (void)sodium_init();
        g_sodium = true;
    }
}

// ---------------- crypto primitives ----------------
void randomBytes(uint8_t* out, size_t n) {
    ensureSodium();
    randombytes_buf(out, n);
}

bool deriveKeyArgon2id(const std::string& password, const uint8_t* salt, size_t saltLen, uint32_t memKiB, uint32_t ops,
                       uint32_t parallelism, uint8_t outKey[32]) {
    ensureSodium();
    if (saltLen != crypto_pwhash_SALTBYTES)
        return false;
    if (parallelism != 1) {
        // libsodium's high-level crypto_pwhash is single-lane. Production params are p=1.
        return false;
    }
    if (memKiB < 8 || memKiB > 2097152 || ops < 1 || ops > 64)
        return false;
    unsigned long long memBytes = (unsigned long long)memKiB * 1024ULL;
    int rc = crypto_pwhash(outKey, 32, password.c_str(), (unsigned long long)password.size(), salt,
                           (unsigned long long)ops, (size_t)memBytes, crypto_pwhash_ALG_ARGON2ID13);
    return rc == 0;
}

std::vector<uint8_t> aeadEncrypt(const uint8_t key[32], const uint8_t nonce[24], const std::string& aad,
                                 const uint8_t* pt, size_t ptLen) {
    ensureSodium();
    std::vector<uint8_t> out(ptLen + crypto_aead_xchacha20poly1305_ietf_ABYTES);
    unsigned long long clen = 0;
    static const uint8_t dummy = 0;
    const uint8_t* msg = ptLen ? pt : &dummy;
    const uint8_t* aadPtr = aad.empty() ? &dummy : (const uint8_t*)aad.data();
    crypto_aead_xchacha20poly1305_ietf_encrypt(out.data(), &clen, msg, (unsigned long long)ptLen, aadPtr,
                                               (unsigned long long)aad.size(), nullptr, nonce, key);
    out.resize((size_t)clen);
    return out;
}

bool aeadDecrypt(const uint8_t key[32], const uint8_t nonce[24], const std::string& aad, const uint8_t* ct,
                 size_t ctLen, std::vector<uint8_t>& out) {
    ensureSodium();
    if (ctLen < crypto_aead_xchacha20poly1305_ietf_ABYTES)
        return false;
    out.assign(ctLen - crypto_aead_xchacha20poly1305_ietf_ABYTES, 0);
    unsigned long long mlen = 0;
    static const uint8_t dummy = 0;
    const uint8_t* aadPtr = aad.empty() ? &dummy : (const uint8_t*)aad.data();
    int rc = crypto_aead_xchacha20poly1305_ietf_decrypt(out.empty() ? nullptr : out.data(), &mlen, nullptr, ct,
                                                        (unsigned long long)ctLen, aadPtr,
                                                        (unsigned long long)aad.size(), nonce, key);
    if (rc != 0) {
        out.clear();
        return false;
    }
    out.resize((size_t)mlen);
    return true;
}

std::string sha256FingerprintBase64(const uint8_t* data, size_t len) {
    ensureSodium();
    uint8_t h[crypto_hash_sha256_BYTES];
    crypto_hash_sha256(h, data, (unsigned long long)len);
    const QByteArray b64 = QByteArray(reinterpret_cast<const char*>(h), static_cast<qsizetype>(sizeof(h)))
                               .toBase64(QByteArray::Base64Encoding | QByteArray::OmitTrailingEquals);
    return "SHA256:" + b64.toStdString();
}
bool generateEd25519OpenSshKey(const std::string& name, const std::string& comment, SshKey& outKey,
                               std::string& privateArmor) {
    ensureSodium();
    auto putU32 = [](std::string& s, uint32_t v) {
        s.push_back((char)((v >> 24) & 0xFF));
        s.push_back((char)((v >> 16) & 0xFF));
        s.push_back((char)((v >> 8) & 0xFF));
        s.push_back((char)(v & 0xFF));
    };
    auto putStr = [&](std::string& s, const std::string& v) {
        putU32(s, (uint32_t)v.size());
        s += v;
    };
    uint8_t pk[crypto_sign_PUBLICKEYBYTES], sk[crypto_sign_SECRETKEYBYTES];
    if (crypto_sign_keypair(pk, sk) != 0)
        return false;
    std::string pkStr((const char*)pk, sizeof(pk));
    std::string pubBlob;
    putStr(pubBlob, "ssh-ed25519");
    putStr(pubBlob, pkStr);
    const std::string pubB64 =
        QByteArray(pubBlob.data(), static_cast<qsizetype>(pubBlob.size())).toBase64().toStdString();
    std::string pubLine = "ssh-ed25519 " + pubB64 + " " + comment;
    std::string fp = sha256FingerprintBase64((const uint8_t*)pubBlob.data(), pubBlob.size());
    // openssh-key-v1 private section: checkint x2, keytype, pubkey, privkey(64), comment, 1..N padding to 8 bytes.
    std::string priv;
    uint32_t check = 0;
    randomBytes((uint8_t*)&check, sizeof(check));
    putU32(priv, check);
    putU32(priv, check);
    putStr(priv, "ssh-ed25519");
    putStr(priv, pkStr);
    putStr(priv, std::string((const char*)sk, sizeof(sk)));
    putStr(priv, comment);
    unsigned pad = 1;
    while (priv.size() % 8 != 0)
        priv.push_back((char)pad++);
    std::string inner = "openssh-key-v1";
    inner.push_back('\0');
    putStr(inner, "none");
    putStr(inner, "none");
    putStr(inner, "");
    putU32(inner, 1);
    putStr(inner, pubBlob);
    putStr(inner, priv);
    const std::string b64 = QByteArray(inner.data(), static_cast<qsizetype>(inner.size())).toBase64().toStdString();
    std::string armor = "-----BEGIN OPENSSH PRIVATE KEY-----\n";
    for (size_t i = 0; i < b64.size(); i += 70)
        armor += b64.substr(i, 70) + "\n";
    armor += "-----END OPENSSH PRIVATE KEY-----\n";
    sodium_memzero(sk, sizeof(sk));
    if (!priv.empty())
        sodium_memzero(priv.data(), priv.size());
    if (!inner.empty())
        sodium_memzero(inner.data(), inner.size());
    outKey = SshKey{};
    outKey.name = name;
    outKey.key_type = "ssh-ed25519";
    outKey.fingerprint_sha256 = fp;
    outKey.public_key = pubLine;
    outKey.has_passphrase = false;
    privateArmor = std::move(armor);
    return true;
}

}  // namespace cppterm
