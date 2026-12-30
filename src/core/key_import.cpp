#include "core/key_import.h"
#include <QByteArray>
#include <QCryptographicHash>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string_view>
#include <system_error>
#include <utility>

namespace fs = std::filesystem;

namespace cppterm {

namespace {

constexpr size_t kMaxKeyBytes = 16u * 1024u * 1024u;
constexpr size_t kMaxScanFileBytes = 1u * 1024u * 1024u;
constexpr size_t kMaxPubFileBytes = 64u * 1024u;
constexpr const char* kArmorBegin = "-----BEGIN OPENSSH PRIVATE KEY-----";
constexpr const char* kArmorEnd = "-----END OPENSSH PRIVATE KEY-----";
constexpr const char* kPublicKeyErr = "That is a public key. Choose the matching private key file.";
constexpr const char* kLegacyPemErr = "Only OpenSSH private keys are supported. Convert the key with ssh-keygen first.";
constexpr const char* kNotOpenSshErr = "Not an OpenSSH private key file.";
constexpr const char* kTruncatedErr = "Truncated or invalid OpenSSH private key.";

fs::path toPath(const std::string& utf8) {
    const auto* data = reinterpret_cast<const char8_t*>(utf8.data());
    return fs::path(std::u8string(data, utf8.size()));
}

std::string pathToUtf8(const fs::path& p) {
    const auto u = p.u8string();
    return std::string(reinterpret_cast<const char*>(u.data()), u.size());
}

bool startsWith(const std::string& s, std::string_view prefix) {
    return s.size() >= prefix.size() && s.compare(0, prefix.size(), prefix.data(), prefix.size()) == 0;
}

bool endsWithIgnoreCaseAscii(const std::string& s, std::string_view suffix) {
    if (s.size() < suffix.size())
        return false;
    const size_t off = s.size() - suffix.size();
    for (size_t i = 0; i < suffix.size(); ++i) {
        char a = s[off + i];
        char b = suffix[i];
        if (a >= 'A' && a <= 'Z')
            a = static_cast<char>(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z')
            b = static_cast<char>(b - 'A' + 'a');
        if (a != b)
            return false;
    }
    return true;
}

bool isAsciiSpace(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

std::string trimAscii(const std::string& s) {
    size_t begin = 0;
    size_t end = s.size();
    while (begin < end && isAsciiSpace(s[begin]))
        ++begin;
    while (end > begin && isAsciiSpace(s[end - 1]))
        --end;
    return s.substr(begin, end - begin);
}

std::string normalizeNewlines(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\r') {
            if (i + 1 < s.size() && s[i + 1] == '\n')
                ++i;
            out.push_back('\n');
        } else {
            out.push_back(s[i]);
        }
    }
    return out;
}

bool isBase64DataChar(char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '+' || c == '/';
}

bool decodeBase64Strict(const std::string& body, QByteArray& out) {
    if (body.empty() || body.size() % 4 != 0)
        return false;
    size_t padCount = 0;
    bool seenPad = false;
    for (char c : body) {
        if (c == '=') {
            seenPad = true;
            if (++padCount > 2)
                return false;
            continue;
        }
        if (seenPad || !isBase64DataChar(c))
            return false;
    }
    const QByteArray raw = QByteArray::fromRawData(body.data(), static_cast<qsizetype>(body.size()));
    out = QByteArray::fromBase64(raw, QByteArray::AbortOnBase64DecodingErrors);
    return !out.isEmpty();
}

std::string buildArmor(const std::string& body) {
    std::string armor;
    armor.reserve(body.size() + (body.size() / 70 + 1) * 2 + 80);
    armor += kArmorBegin;
    armor.push_back('\n');
    for (size_t i = 0; i < body.size(); i += 70) {
        armor.append(body, i, std::min<size_t>(70, body.size() - i));
        armor.push_back('\n');
    }
    armor += kArmorEnd;
    armor.push_back('\n');
    return armor;
}

class BlobReader {
public:
    BlobReader(const unsigned char* data, size_t size) : data_(data), size_(size) {}

    bool readU32(uint32_t& out) {
        if (size_ - pos_ < 4)
            return false;
        out = (static_cast<uint32_t>(data_[pos_]) << 24) | (static_cast<uint32_t>(data_[pos_ + 1]) << 16) |
              (static_cast<uint32_t>(data_[pos_ + 2]) << 8) | static_cast<uint32_t>(data_[pos_ + 3]);
        pos_ += 4;
        return true;
    }

    bool readString(std::string& out) {
        uint32_t len = 0;
        if (!readU32(len))
            return false;
        if (static_cast<size_t>(len) > size_ - pos_)
            return false;
        out.assign(reinterpret_cast<const char*>(data_ + pos_), len);
        pos_ += len;
        return true;
    }

    size_t remaining() const { return size_ - pos_; }

private:
    const unsigned char* data_;
    size_t size_;
    size_t pos_ = 0;
};

bool parseOpenSshKeyImpl(const std::string& text, ImportedKeyInfo& out, std::string& pubBlobOut, std::string& err) {
    err.clear();
    const std::string normalized = normalizeNewlines(text);
    const std::string trimmed = trimAscii(normalized);
    if (trimmed.empty()) {
        err = kNotOpenSshErr;
        return false;
    }

    // Public-only input saved under a non-.pub name.
    if (startsWith(trimmed, "ssh-") || startsWith(trimmed, "ecdsa-") || startsWith(trimmed, "sk-") ||
        startsWith(trimmed, "-----BEGIN PUBLIC KEY-----") || startsWith(trimmed, "---- BEGIN SSH2 PUBLIC KEY ----")) {
        err = kPublicKeyErr;
        return false;
    }

    // Legacy PEM private keys are not supported by libssh2's OpenSSH loader.
    static constexpr const char* kLegacyPrefixes[] = {
        "-----BEGIN RSA PRIVATE KEY-----", "-----BEGIN DSA PRIVATE KEY-----",       "-----BEGIN EC PRIVATE KEY-----",
        "-----BEGIN PRIVATE KEY-----",     "-----BEGIN ENCRYPTED PRIVATE KEY-----",
    };
    for (const char* prefix : kLegacyPrefixes) {
        if (startsWith(trimmed, prefix)) {
            err = kLegacyPemErr;
            return false;
        }
    }

    if (!startsWith(trimmed, kArmorBegin)) {
        err = kNotOpenSshErr;
        return false;
    }
    size_t bodyStart = std::strlen(kArmorBegin);
    if (bodyStart >= trimmed.size() || trimmed[bodyStart] != '\n') {
        err = kNotOpenSshErr;
        return false;
    }
    ++bodyStart;

    const size_t endPos = trimmed.find(kArmorEnd, bodyStart);
    if (endPos == std::string::npos) {
        err = "Truncated OpenSSH private key (missing END line).";
        return false;
    }
    const size_t afterEnd = endPos + std::strlen(kArmorEnd);
    if (afterEnd != trimmed.size()) {
        err = "Malformed OpenSSH private key: unexpected data after END line.";
        return false;
    }

    std::string body;
    body.reserve(endPos - bodyStart);
    for (size_t i = bodyStart; i < endPos; ++i) {
        if (!isAsciiSpace(trimmed[i]))
            body.push_back(trimmed[i]);
    }
    if (body.empty()) {
        err = kTruncatedErr;
        return false;
    }
    if (body.size() > (kMaxKeyBytes / 3 + 1) * 4) {
        err = "OpenSSH private key is too large.";
        return false;
    }

    QByteArray decoded;
    if (!decodeBase64Strict(body, decoded)) {
        err = "Invalid OpenSSH private key: bad base64.";
        return false;
    }
    if (static_cast<size_t>(decoded.size()) > kMaxKeyBytes) {
        err = "OpenSSH private key is too large.";
        return false;
    }

    const unsigned char* data = reinterpret_cast<const unsigned char*>(decoded.constData());
    const size_t dataSize = static_cast<size_t>(decoded.size());
    static constexpr char kMagic[] = "openssh-key-v1";
    constexpr size_t kMagicLen = sizeof(kMagic);  // 15 bytes including the trailing NUL
    if (dataSize < kMagicLen || std::memcmp(data, kMagic, kMagicLen) != 0) {
        err = kNotOpenSshErr;
        return false;
    }

    BlobReader reader(data + kMagicLen, dataSize - kMagicLen);
    std::string cipherName;
    std::string kdfName;
    std::string kdfOptions;
    uint32_t nkeys = 0;
    std::string pubBlob;
    std::string privateSection;
    if (!reader.readString(cipherName) || !reader.readString(kdfName) || !reader.readString(kdfOptions) ||
        !reader.readU32(nkeys) || !reader.readString(pubBlob) || !reader.readString(privateSection)) {
        err = kTruncatedErr;
        return false;
    }
    if (reader.remaining() != 0) {
        err = "Malformed OpenSSH private key: trailing data.";
        return false;
    }
    if (nkeys != 1) {
        err = "Unsupported OpenSSH private key: expected exactly one key.";
        return false;
    }
    if (cipherName.empty() || kdfName.empty()) {
        err = "Malformed OpenSSH private key: missing cipher or KDF.";
        return false;
    }
    if (pubBlob.empty()) {
        err = "Malformed OpenSSH private key: missing public key.";
        return false;
    }
    if (privateSection.empty()) {
        err = "Malformed OpenSSH private key: missing private section.";
        return false;
    }

    std::string keyType;
    {
        BlobReader pubReader(reinterpret_cast<const unsigned char*>(pubBlob.data()), pubBlob.size());
        if (!pubReader.readString(keyType)) {
            err = "Malformed OpenSSH private key: invalid public key blob.";
            return false;
        }
    }
    if (keyType.empty() || keyType.size() > 128) {
        err = "Malformed OpenSSH private key: invalid key type.";
        return false;
    }
    for (char c : keyType) {
        const unsigned char uc = static_cast<unsigned char>(c);
        if (uc < 0x21 || uc > 0x7E) {
            err = "Malformed OpenSSH private key: invalid key type.";
            return false;
        }
    }

    const QByteArray blobBytes = QByteArray::fromRawData(pubBlob.data(), static_cast<qsizetype>(pubBlob.size()));
    const QByteArray digest = QCryptographicHash::hash(blobBytes, QCryptographicHash::Sha256);

    ImportedKeyInfo info;
    info.key_type = keyType;
    info.fingerprint_sha256 =
        "SHA256:" + digest.toBase64(QByteArray::Base64Encoding | QByteArray::OmitTrailingEquals).toStdString();
    info.public_key = keyType + " " + blobBytes.toBase64().toStdString();
    info.private_key_openssh = buildArmor(body);
    info.encrypted = (cipherName != "none") || (kdfName != "none");

    out = std::move(info);
    pubBlobOut = std::move(pubBlob);
    err.clear();
    return true;
}

struct PublicKeyLine {
    std::string type;
    std::string blobB64;
    std::string comment;
};

// Parses the first non-empty line of a .pub file: "<type> <base64> [comment]".
bool parsePublicKeyLine(const std::string& text, PublicKeyLine& out) {
    std::string line;
    size_t start = 0;
    while (start <= text.size()) {
        const size_t nl = text.find('\n', start);
        std::string raw = nl == std::string::npos ? text.substr(start) : text.substr(start, nl - start);
        if (!raw.empty() && raw.back() == '\r')
            raw.pop_back();
        const std::string candidate = trimAscii(raw);
        if (!candidate.empty()) {
            line = candidate;
            break;
        }
        if (nl == std::string::npos)
            break;
        start = nl + 1;
    }
    if (line.empty())
        return false;

    size_t pos = 0;
    auto nextToken = [&](std::string& token) -> bool {
        while (pos < line.size() && isAsciiSpace(line[pos]))
            ++pos;
        const size_t begin = pos;
        while (pos < line.size() && !isAsciiSpace(line[pos]))
            ++pos;
        if (pos == begin)
            return false;
        token = line.substr(begin, pos - begin);
        return true;
    };
    if (!nextToken(out.type) || !nextToken(out.blobB64))
        return false;
    while (pos < line.size() && isAsciiSpace(line[pos]))
        ++pos;
    std::string comment = pos < line.size() ? line.substr(pos) : std::string();
    while (!comment.empty() && isAsciiSpace(comment.back()))
        comment.pop_back();
    out.comment = comment;
    return true;
}

}  // namespace

bool parseOpenSshPrivateKey(const std::string& text, ImportedKeyInfo& out, std::string& err) {
    std::string pubBlob;
    return parseOpenSshKeyImpl(text, out, pubBlob, err);
}

bool readOpenSshPrivateKey(const std::string& path, ImportedKeyInfo& out, std::string& err) {
    err.clear();
    if (endsWithIgnoreCaseAscii(path, ".pub")) {
        err = kPublicKeyErr;
        return false;
    }
    const fs::path filePath = toPath(path);
    std::error_code ec;
    const bool exists = fs::exists(filePath, ec);
    if (ec || !exists) {
        err = "Key file not found: " + path;
        return false;
    }
    const bool regular = fs::is_regular_file(filePath, ec);
    if (ec || !regular) {
        err = "Not a regular key file: " + path;
        return false;
    }
    const auto size = fs::file_size(filePath, ec);
    if (ec) {
        err = "Could not read key file: " + path;
        return false;
    }
    if (size > kMaxKeyBytes) {
        err = "OpenSSH private key is too large.";
        return false;
    }
    std::ifstream file(filePath, std::ios::binary);
    if (!file) {
        err = "Could not open key file: " + path;
        return false;
    }
    std::string text(static_cast<size_t>(size), '\0');
    if (size > 0 && !file.read(text.data(), static_cast<std::streamsize>(size))) {
        err = "Could not read key file: " + path;
        return false;
    }

    ImportedKeyInfo info;
    std::string pubBlob;
    if (!parseOpenSshKeyImpl(text, info, pubBlob, err))
        return false;

    // Pick up the comment from a matching sibling .pub file; ignore mismatches or read errors.
    const fs::path pubPath = toPath(path + ".pub");
    const bool pubIsFile = fs::is_regular_file(pubPath, ec);
    if (!ec && pubIsFile) {
        const auto pubSize = fs::file_size(pubPath, ec);
        if (!ec && pubSize <= kMaxPubFileBytes) {
            std::ifstream pubFile(pubPath, std::ios::binary);
            if (pubFile) {
                std::string pubText(static_cast<size_t>(pubSize), '\0');
                if (pubSize == 0 || pubFile.read(pubText.data(), static_cast<std::streamsize>(pubSize))) {
                    PublicKeyLine line;
                    if (parsePublicKeyLine(pubText, line) && line.type == info.key_type) {
                        QByteArray siblingBlob;
                        if (decodeBase64Strict(line.blobB64, siblingBlob) &&
                            static_cast<size_t>(siblingBlob.size()) == pubBlob.size() &&
                            std::memcmp(siblingBlob.constData(), pubBlob.data(), pubBlob.size()) == 0 &&
                            !line.comment.empty()) {
                            info.public_key += " " + line.comment;
                        }
                    }
                }
            }
        }
    }

    out = std::move(info);
    err.clear();
    return true;
}

std::vector<KeyFileCandidate> scanSshDirectory(const std::string& dir,
                                               const std::vector<std::string>& existing_fingerprints) {
    std::vector<KeyFileCandidate> result;
    const fs::path dirPath = toPath(dir);
    std::error_code ec;
    const bool isDir = fs::is_directory(dirPath, ec);
    if (ec || !isDir)
        return result;

    fs::directory_iterator it(dirPath, fs::directory_options::skip_permission_denied, ec);
    if (ec)
        return result;
    for (; !ec && it != fs::directory_iterator(); it.increment(ec)) {
        const fs::directory_entry& entry = *it;
        std::error_code entryEc;
        if (!entry.is_regular_file(entryEc) || entryEc)
            continue;
        const fs::path entryPath = entry.path();
        const std::string name = pathToUtf8(entryPath.filename());
        if (name.empty() || name == ".DS_Store")
            continue;
        if (endsWithIgnoreCaseAscii(name, ".pub"))
            continue;
        if (name == "config" || startsWith(name, "config.") || startsWith(name, "known_hosts") ||
            startsWith(name, "authorized_keys") || name == "environment" || name == "rc")
            continue;

        const auto size = fs::file_size(entryPath, entryEc);
        if (entryEc || size > kMaxScanFileBytes)
            continue;

        fs::path absPath = fs::absolute(entryPath, entryEc);
        if (entryEc)
            absPath = entryPath;
        const std::string path = pathToUtf8(absPath);

        ImportedKeyInfo info;
        std::string err;
        if (!readOpenSshPrivateKey(path, info, err))
            continue;

        KeyFileCandidate candidate;
        candidate.path = path;
        candidate.name = name;
        candidate.key_type = info.key_type;
        candidate.fingerprint_sha256 = info.fingerprint_sha256;
        candidate.encrypted = info.encrypted;
        candidate.already_imported = std::find(existing_fingerprints.begin(), existing_fingerprints.end(),
                                               candidate.fingerprint_sha256) != existing_fingerprints.end();
        result.push_back(std::move(candidate));
    }

    std::sort(result.begin(), result.end(), [](const KeyFileCandidate& a, const KeyFileCandidate& b) {
        const size_t n = std::min(a.name.size(), b.name.size());
        for (size_t i = 0; i < n; ++i) {
            unsigned char ca = static_cast<unsigned char>(a.name[i]);
            unsigned char cb = static_cast<unsigned char>(b.name[i]);
            if (ca >= 'A' && ca <= 'Z')
                ca = static_cast<unsigned char>(ca - 'A' + 'a');
            if (cb >= 'A' && cb <= 'Z')
                cb = static_cast<unsigned char>(cb - 'A' + 'a');
            if (ca != cb)
                return ca < cb;
        }
        if (a.name.size() != b.name.size())
            return a.name.size() < b.name.size();
        return a.name < b.name;
    });
    return result;
}

}  // namespace cppterm
