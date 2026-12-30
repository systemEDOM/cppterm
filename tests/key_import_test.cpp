// Self-test: OpenSSH private key import parsing and ~/.ssh candidate scanning.
#include "core/key_import.h"
#include <QByteArray>
#include <QCryptographicHash>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

namespace fs = std::filesystem;
static int failures = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                 \
        } else {                                                        \
            std::printf("ok   %s\n", #cond);                            \
        }                                                               \
    } while (0)

namespace {

constexpr const char* kArmorBegin = "-----BEGIN OPENSSH PRIVATE KEY-----";
constexpr const char* kArmorEnd = "-----END OPENSSH PRIVATE KEY-----";

fs::path toPath(const std::string& utf8) {
    const auto* data = reinterpret_cast<const char8_t*>(utf8.data());
    return fs::path(std::u8string(data, utf8.size()));
}

std::string pathToUtf8(const fs::path& p) {
    const auto u = p.u8string();
    return std::string(reinterpret_cast<const char*>(u.data()), u.size());
}

void putU32(std::string& s, uint32_t v) {
    s.push_back(static_cast<char>((v >> 24) & 0xFF));
    s.push_back(static_cast<char>((v >> 16) & 0xFF));
    s.push_back(static_cast<char>((v >> 8) & 0xFF));
    s.push_back(static_cast<char>(v & 0xFF));
}

void putStr(std::string& s, const std::string& v) {
    putU32(s, static_cast<uint32_t>(v.size()));
    s += v;
}

std::string makePubBlob(const std::string& type, const std::string& keyBytes) {
    std::string blob;
    putStr(blob, type);
    blob += keyBytes;
    return blob;
}

std::string makeEnvelope(const std::string& pubBlob, const std::string& cipher, const std::string& kdf,
                         const std::string& kdfOptions, const std::string& privateSection, uint32_t nkeys = 1) {
    std::string inner = "openssh-key-v1";
    inner.push_back('\0');
    putStr(inner, cipher);
    putStr(inner, kdf);
    putStr(inner, kdfOptions);
    putU32(inner, nkeys);
    putStr(inner, pubBlob);
    putStr(inner, privateSection);
    return inner;
}

std::string armor(const std::string& raw, const std::string& eol = "\n") {
    const QByteArray b64 = QByteArray(raw.data(), static_cast<qsizetype>(raw.size())).toBase64();
    const std::string body(b64.constData(), static_cast<size_t>(b64.size()));
    std::string out = std::string(kArmorBegin) + eol;
    for (size_t i = 0; i < body.size(); i += 70)
        out += body.substr(i, 70) + eol;
    out += std::string(kArmorEnd) + eol;
    return out;
}

std::string b64Of(const std::string& bytes) {
    return QByteArray(bytes.data(), static_cast<qsizetype>(bytes.size())).toBase64().toStdString();
}

std::string stripArmorBody(const std::string& text) {
    const size_t begin = text.find(kArmorBegin);
    const size_t end = text.find(kArmorEnd);
    if (begin == std::string::npos || end == std::string::npos || end <= begin)
        return {};
    std::string out;
    for (size_t i = begin + std::string(kArmorBegin).size(); i < end; ++i) {
        const char c = text[i];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r')
            continue;
        out.push_back(c);
    }
    return out;
}

bool bodyLinesAtMost(const std::string& text, size_t maxWidth) {
    const size_t firstNl = text.find('\n');
    if (firstNl == std::string::npos)
        return false;
    const size_t start = firstNl + 1;
    const size_t end = text.find(kArmorEnd, start);
    if (end == std::string::npos)
        return false;
    size_t lineStart = start;
    for (size_t i = start; i < end; ++i) {
        if (text[i] == '\n') {
            if (i == lineStart || i - lineStart > maxWidth)
                return false;
            lineStart = i + 1;
        }
    }
    return lineStart == end;
}

std::string expectedFingerprint(const std::string& pubBlob) {
    const QByteArray blob(pubBlob.data(), static_cast<qsizetype>(pubBlob.size()));
    const QByteArray hash = QCryptographicHash::hash(blob, QCryptographicHash::Sha256);
    return "SHA256:" + hash.toBase64(QByteArray::Base64Encoding | QByteArray::OmitTrailingEquals).toStdString();
}

std::string expectedPublicKey(const std::string& type, const std::string& pubBlob) {
    return type + " " + b64Of(pubBlob);
}

bool contains(const std::string& s, const std::string& needle) {
    return s.find(needle) != std::string::npos;
}

bool writeFile(const fs::path& p, const std::string& content) {
    std::ofstream f(p, std::ios::binary);
    if (!f)
        return false;
    f.write(content.data(), static_cast<std::streamsize>(content.size()));
    return static_cast<bool>(f);
}

}  // namespace

int main() {
    const std::string edKeyBytes = "0123456789abcdef0123456789abcdef";
    const std::string edPub = makePubBlob("ssh-ed25519", edKeyBytes);
    std::string opaquePriv;
    putU32(opaquePriv, 0x12345678);
    putU32(opaquePriv, 0x12345678);
    putStr(opaquePriv, "ssh-ed25519");
    putStr(opaquePriv, edKeyBytes);
    putStr(opaquePriv, std::string(64, 'S'));
    putStr(opaquePriv, "test@example.com");
    const std::string edEnvelope = makeEnvelope(edPub, "none", "none", "", opaquePriv);
    const std::string edArmor = armor(edEnvelope);

    std::string rsaKeyBytes("\x01\x00\x01", 3);
    rsaKeyBytes.append(256, '\x7f');
    const std::string rsaPub = makePubBlob("ssh-rsa", rsaKeyBytes);
    std::string bcryptOpts;
    putStr(bcryptOpts, std::string(16, '\x5a'));
    putU32(bcryptOpts, 16);
    std::string encPriv = "opaque-encrypted-private-section";
    encPriv.push_back('\0');
    for (int i = 0; i < 96; ++i)
        encPriv.push_back(static_cast<char>((i * 37 + 11) & 0xFF));
    const std::string rsaEnvelope = makeEnvelope(rsaPub, "aes256-ctr", "bcrypt", bcryptOpts, encPriv);
    const std::string rsaArmor = armor(rsaEnvelope);

    // ---------- Unencrypted OpenSSH key parsing ----------
    {
        cppterm::ImportedKeyInfo info;
        std::string err;
        CHECK(cppterm::parseOpenSshPrivateKey(edArmor, info, err));
        CHECK(err.empty());
        CHECK(info.key_type == "ssh-ed25519");
        CHECK(info.fingerprint_sha256 == expectedFingerprint(edPub));
        CHECK(info.fingerprint_sha256.rfind("SHA256:", 0) == 0);
        CHECK(info.fingerprint_sha256.size() == 7 + 43);
        CHECK(info.public_key == expectedPublicKey("ssh-ed25519", edPub));
        CHECK(!info.encrypted);
        CHECK(info.private_key_openssh.rfind("-----BEGIN OPENSSH PRIVATE KEY-----\n", 0) == 0);
        const std::string footer = "-----END OPENSSH PRIVATE KEY-----\n";
        CHECK(info.private_key_openssh.size() >= footer.size() &&
              info.private_key_openssh.compare(info.private_key_openssh.size() - footer.size(), footer.size(),
                                               footer) == 0);
        CHECK(info.private_key_openssh.find('\r') == std::string::npos);
        CHECK(stripArmorBody(info.private_key_openssh) == stripArmorBody(edArmor));
        CHECK(bodyLinesAtMost(info.private_key_openssh, 70));
        CHECK(info.private_key_openssh == edArmor);

        cppterm::ImportedKeyInfo reparsed;
        std::string rerr;
        CHECK(cppterm::parseOpenSshPrivateKey(info.private_key_openssh, reparsed, rerr));
        CHECK(rerr.empty());
        CHECK(reparsed.fingerprint_sha256 == info.fingerprint_sha256);
        CHECK(reparsed.private_key_openssh == info.private_key_openssh);
    }

    // ---------- Encrypted key detection (cipher and/or KDF) ----------
    {
        cppterm::ImportedKeyInfo info;
        std::string err;
        CHECK(cppterm::parseOpenSshPrivateKey(rsaArmor, info, err));
        CHECK(err.empty());
        CHECK(info.key_type == "ssh-rsa");
        CHECK(info.fingerprint_sha256 == expectedFingerprint(rsaPub));
        CHECK(info.public_key == expectedPublicKey("ssh-rsa", rsaPub));
        CHECK(info.encrypted);
        CHECK(info.private_key_openssh == rsaArmor);

        cppterm::ImportedKeyInfo kdfOnly;
        err.clear();
        CHECK(cppterm::parseOpenSshPrivateKey(armor(makeEnvelope(edPub, "none", "bcrypt", bcryptOpts, opaquePriv)),
                                              kdfOnly, err));
        CHECK(kdfOnly.encrypted);

        cppterm::ImportedKeyInfo cipherOnly;
        err.clear();
        CHECK(cppterm::parseOpenSshPrivateKey(armor(makeEnvelope(edPub, "aes256-ctr", "none", "", opaquePriv)),
                                              cipherOnly, err));
        CHECK(cipherOnly.encrypted);

        // Other supported key types (ECDSA, FIDO sk-*).
        cppterm::ImportedKeyInfo ecdsa;
        const std::string ecdsaPub =
            makePubBlob("ecdsa-sha2-nistp256", std::string(17, '\x04') + std::string(65, '\x01'));
        err.clear();
        CHECK(
            cppterm::parseOpenSshPrivateKey(armor(makeEnvelope(ecdsaPub, "none", "none", "", opaquePriv)), ecdsa, err));
        CHECK(ecdsa.key_type == "ecdsa-sha2-nistp256");
        CHECK(ecdsa.fingerprint_sha256 == expectedFingerprint(ecdsaPub));

        cppterm::ImportedKeyInfo sk;
        const std::string skPub = makePubBlob("sk-ssh-ed25519@openssh.com", edKeyBytes + std::string(1, '\x01'));
        err.clear();
        CHECK(cppterm::parseOpenSshPrivateKey(armor(makeEnvelope(skPub, "none", "none", "", opaquePriv)), sk, err));
        CHECK(sk.key_type == "sk-ssh-ed25519@openssh.com");
    }

    // ---------- CRLF and surrounding whitespace ----------
    {
        cppterm::ImportedKeyInfo info;
        std::string err;
        const std::string crlfInput = "\r\n \t\n" + armor(edEnvelope, "\r\n") + "\r\n  \n";
        CHECK(cppterm::parseOpenSshPrivateKey(crlfInput, info, err));
        CHECK(err.empty());
        CHECK(info.key_type == "ssh-ed25519");
        CHECK(info.fingerprint_sha256 == expectedFingerprint(edPub));
        CHECK(info.private_key_openssh.find('\r') == std::string::npos);
        CHECK(info.private_key_openssh == edArmor);
    }

    // ---------- Public-only input rejected ----------
    {
        cppterm::ImportedKeyInfo info;
        std::string err;
        const std::string pubLine = "ssh-ed25519 " + b64Of(edPub) + " alice@example.com\n";
        CHECK(!cppterm::parseOpenSshPrivateKey(pubLine, info, err));
        CHECK(contains(err, "public key"));

        err.clear();
        CHECK(!cppterm::parseOpenSshPrivateKey("ecdsa-sha2-nistp256 AAAAE2VjZHNh alice@example.com\n", info, err));
        CHECK(contains(err, "public key"));

        err.clear();
        CHECK(!cppterm::parseOpenSshPrivateKey("sk-ssh-ed25519@openssh.com AAAAGnNrLXNzaC1lZDI alice@example.com\n",
                                               info, err));
        CHECK(contains(err, "public key"));

        err.clear();
        CHECK(!cppterm::parseOpenSshPrivateKey("-----BEGIN PUBLIC KEY-----\nAAAA\n-----END PUBLIC KEY-----\n", info,
                                               err));
        CHECK(contains(err, "public key"));
    }

    // ---------- Legacy PEM rejected ----------
    {
        cppterm::ImportedKeyInfo info;
        std::string err;
        CHECK(!cppterm::parseOpenSshPrivateKey(
            "-----BEGIN RSA PRIVATE KEY-----\nMIIEowIBAAKCAQEA\n-----END RSA PRIVATE KEY-----\n", info, err));
        CHECK(contains(err, "OpenSSH"));
        err.clear();
        CHECK(!cppterm::parseOpenSshPrivateKey(
            "-----BEGIN PRIVATE KEY-----\nMIIEvQIBADANBgkq\n-----END PRIVATE KEY-----\n", info, err));
        CHECK(contains(err, "OpenSSH"));
        err.clear();
        CHECK(!cppterm::parseOpenSshPrivateKey(
            "-----BEGIN EC PRIVATE KEY-----\nMHcCAQEE\n-----END EC PRIVATE KEY-----\n", info, err));
        CHECK(contains(err, "OpenSSH"));
    }

    // ---------- Garbage / truncated / malformed rejected ----------
    {
        cppterm::ImportedKeyInfo info;
        std::string err;
        CHECK(!cppterm::parseOpenSshPrivateKey("", info, err));
        CHECK(!err.empty());

        err.clear();
        CHECK(!cppterm::parseOpenSshPrivateKey("hello world\n", info, err));
        CHECK(contains(err, "OpenSSH"));

        err.clear();
        CHECK(!cppterm::parseOpenSshPrivateKey(
            "-----BEGIN OPENSSH PRIVATE KEY-----\nnot base64!!!\n-----END OPENSSH PRIVATE KEY-----\n", info, err));
        CHECK(!err.empty());

        err.clear();
        std::string badMagic = edEnvelope;
        badMagic[0] = 'X';
        CHECK(!cppterm::parseOpenSshPrivateKey(armor(badMagic), info, err));
        CHECK(contains(err, "OpenSSH"));

        err.clear();
        CHECK(!cppterm::parseOpenSshPrivateKey(armor(edEnvelope.substr(0, 25)), info, err));
        CHECK(!err.empty());

        err.clear();
        CHECK(!cppterm::parseOpenSshPrivateKey(armor(edEnvelope.substr(0, edEnvelope.size() - 4)), info, err));
        CHECK(!err.empty());

        err.clear();
        std::string missingEnd = edArmor;
        const std::string footer = "-----END OPENSSH PRIVATE KEY-----\n";
        missingEnd.erase(missingEnd.size() - footer.size());
        CHECK(!cppterm::parseOpenSshPrivateKey(missingEnd, info, err));
        CHECK(!err.empty());

        err.clear();
        CHECK(!cppterm::parseOpenSshPrivateKey(armor(makeEnvelope(edPub, "none", "none", "", opaquePriv, /*nkeys=*/2)),
                                               info, err));
        CHECK(!err.empty());

        err.clear();
        CHECK(!cppterm::parseOpenSshPrivateKey(armor(makeEnvelope(edPub, "", "none", "", opaquePriv)), info, err));
        CHECK(!err.empty());

        err.clear();
        CHECK(!cppterm::parseOpenSshPrivateKey(armor(makeEnvelope(edPub, "none", "", "", opaquePriv)), info, err));
        CHECK(!err.empty());

        err.clear();
        CHECK(!cppterm::parseOpenSshPrivateKey(armor(makeEnvelope("", "none", "none", "", opaquePriv)), info, err));
        CHECK(!err.empty());

        err.clear();
        std::string badPub;
        putStr(badPub, std::string("ssh-\x01"
                                   "bad",
                                   8));
        badPub += std::string(8, 'x');
        CHECK(!cppterm::parseOpenSshPrivateKey(armor(makeEnvelope(badPub, "none", "none", "", opaquePriv)), info, err));
        CHECK(!err.empty());

        err.clear();
        std::string truncatedPub = std::string("\x00\x00\x00\x20"
                                               "ssh",
                                               7);
        CHECK(!cppterm::parseOpenSshPrivateKey(armor(makeEnvelope(truncatedPub, "none", "none", "", opaquePriv)), info,
                                               err));
        CHECK(!err.empty());
    }

    // ---------- Temp files: readOpenSshPrivateKey + sibling .pub ----------
    const fs::path testDir = fs::temp_directory_path() / "cppterm_key_import_test";
    std::error_code ec;
    fs::remove_all(testDir, ec);
    fs::create_directories(testDir, ec);

    {
        const fs::path privPath = testDir / "id_test";
        const fs::path pubPath = testDir / "id_test.pub";
        const std::string pubB64 = b64Of(edPub);
        CHECK(writeFile(privPath, edArmor));
        CHECK(writeFile(pubPath, "ssh-ed25519 " + pubB64 + " alice@example.com\n"));

        cppterm::ImportedKeyInfo info;
        std::string err;
        CHECK(cppterm::readOpenSshPrivateKey(pathToUtf8(privPath), info, err));
        CHECK(err.empty());
        CHECK(info.key_type == "ssh-ed25519");
        CHECK(info.fingerprint_sha256 == expectedFingerprint(edPub));
        CHECK(info.public_key == "ssh-ed25519 " + pubB64 + " alice@example.com");
        CHECK(!info.encrypted);

        // Mismatching sibling .pub is ignored (no comment and no error).
        const fs::path mismatchPriv = testDir / "id_mismatch";
        CHECK(writeFile(mismatchPriv, edArmor));
        const std::string wrongPub = makePubBlob("ssh-ed25519", std::string(32, 'Z'));
        CHECK(writeFile(toPath(pathToUtf8(mismatchPriv) + ".pub"),
                        "ssh-ed25519 " + b64Of(wrongPub) + " wrong@example.com\n"));
        cppterm::ImportedKeyInfo mismatchInfo;
        err.clear();
        CHECK(cppterm::readOpenSshPrivateKey(pathToUtf8(mismatchPriv), mismatchInfo, err));
        CHECK(err.empty());
        CHECK(mismatchInfo.public_key == expectedPublicKey("ssh-ed25519", edPub));

        // .pub path is rejected with a public-key hint.
        cppterm::ImportedKeyInfo rejected;
        err.clear();
        CHECK(!cppterm::readOpenSshPrivateKey(pathToUtf8(pubPath), rejected, err));
        CHECK(contains(err, "public key"));

        // Public key content stored in a non-.pub file is also rejected.
        const fs::path pubNoExt = testDir / "public_key_file";
        CHECK(writeFile(pubNoExt, "ssh-ed25519 " + pubB64 + " bob@example.com\n"));
        err.clear();
        CHECK(!cppterm::readOpenSshPrivateKey(pathToUtf8(pubNoExt), rejected, err));
        CHECK(contains(err, "public key"));

        // Missing file.
        err.clear();
        CHECK(!cppterm::readOpenSshPrivateKey(pathToUtf8(testDir / "does_not_exist"), rejected, err));
        CHECK(!err.empty());

        // Directory path.
        err.clear();
        CHECK(!cppterm::readOpenSshPrivateKey(pathToUtf8(testDir), rejected, err));
        CHECK(!err.empty());
    }

    // ---------- Directory scan ----------
    {
        const fs::path scanDir = testDir / "sshdir";
        fs::create_directories(scanDir, ec);
        const std::string edPubLine = "ssh-ed25519 " + b64Of(edPub) + " alice@example.com\n";
        CHECK(writeFile(scanDir / "id_ed25519", edArmor));
        CHECK(writeFile(scanDir / "work_rsa", rsaArmor));
        CHECK(writeFile(scanDir / "id_ed25519.pub", edPubLine));
        CHECK(writeFile(scanDir / "config", edArmor));  // valid armor, skipped by name
        CHECK(writeFile(scanDir / "known_hosts", "github.com ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAA\n"));
        CHECK(writeFile(scanDir / "authorized_keys", edPubLine));
        CHECK(writeFile(scanDir / "environment", "SSH_AUTH_SOCK=/tmp/agent.sock\n"));
        CHECK(writeFile(scanDir / "rc", "echo not a key\n"));
        CHECK(writeFile(scanDir / ".DS_Store", "junk"));
        CHECK(writeFile(scanDir / "random_junk.txt", "not a key\n"));
        fs::create_directories(scanDir / "nested", ec);
        CHECK(writeFile(scanDir / "nested" / "id_inside", edArmor));

        const std::vector<std::string> existing = {expectedFingerprint(edPub)};
        const auto candidates = cppterm::scanSshDirectory(pathToUtf8(scanDir), existing);
        CHECK(candidates.size() == 2);
        if (candidates.size() == 2) {
            CHECK(candidates[0].name == "id_ed25519");
            CHECK(candidates[0].path == pathToUtf8(scanDir / "id_ed25519"));
            CHECK(candidates[0].key_type == "ssh-ed25519");
            CHECK(candidates[0].fingerprint_sha256 == expectedFingerprint(edPub));
            CHECK(!candidates[0].encrypted);
            CHECK(candidates[0].already_imported);

            CHECK(candidates[1].name == "work_rsa");
            CHECK(candidates[1].path == pathToUtf8(scanDir / "work_rsa"));
            CHECK(candidates[1].key_type == "ssh-rsa");
            CHECK(candidates[1].fingerprint_sha256 == expectedFingerprint(rsaPub));
            CHECK(candidates[1].encrypted);
            CHECK(!candidates[1].already_imported);
        }

        const auto noExisting = cppterm::scanSshDirectory(pathToUtf8(scanDir), {});
        CHECK(noExisting.size() == 2);
        if (noExisting.size() == 2) {
            CHECK(!noExisting[0].already_imported);
            CHECK(!noExisting[1].already_imported);
        }

        // Missing directory yields an empty list, not an error.
        CHECK(cppterm::scanSshDirectory(pathToUtf8(testDir / "no_such_dir"), existing).empty());
    }

    fs::remove_all(testDir, ec);
    CHECK(!fs::exists(testDir));

    std::printf("\n%s (%d failures)\n", failures == 0 ? "ALL PASSED" : "FAILURES", failures);
    return failures == 0 ? 0 : 1;
}
