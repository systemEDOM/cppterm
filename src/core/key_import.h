// OpenSSH private key import helpers: parse existing armor without decrypting it and scan
// a directory (normally ~/.ssh) for importable private keys.
#pragma once
#include <string>
#include <vector>

namespace cppterm {

struct ImportedKeyInfo {
    std::string key_type;             // e.g. "ssh-ed25519", "ssh-rsa", "ecdsa-sha2-nistp256"
    std::string fingerprint_sha256;   // "SHA256:<unpadded base64>"
    std::string public_key;           // "type <base64 pubblob>[ comment]"
    std::string private_key_openssh;  // normalized OpenSSH armor text (LF endings, trailing newline)
    bool encrypted = false;           // ciphername != "none" / kdfname != "none"
};

struct KeyFileCandidate {
    std::string path;  // full path to private key file
    std::string name;  // filename (e.g. "id_ed25519")
    std::string key_type;
    std::string fingerprint_sha256;
    bool encrypted = false;
    bool already_imported = false;  // fingerprint exists in existing_fingerprints
};

// Parse an OpenSSH private key (openssh-key-v1 armor). Derives type, SHA256 fingerprint and
// public key line from the clear-text public key blob in the envelope. Rejects public-only
// files/malformed/unsupported legacy PEM with actionable errors. Does not need the passphrase.
bool parseOpenSshPrivateKey(const std::string& text, ImportedKeyInfo& out, std::string& err);

// Read a key file from disk and parse it. If path ends in .pub or contains a public key line
// instead of a private key, err explains that a private key file is required and returns false.
// If a sibling "<path>.pub" exists, uses its comment for public_key when its blob matches
// (mismatching siblings are ignored).
bool readOpenSshPrivateKey(const std::string& path, ImportedKeyInfo& out, std::string& err);

// Scan a directory (normally ~/.ssh) for candidate private keys. Skips directories, *.pub,
// config, known_hosts*, authorized_keys*, environment/rc and files that do not parse as
// supported OpenSSH private keys. Results sorted by filename; already_imported set when the
// candidate fingerprint appears in existing_fingerprints. Missing directory -> empty result.
std::vector<KeyFileCandidate> scanSshDirectory(const std::string& dir,
                                               const std::vector<std::string>& existing_fingerprints);

}  // namespace cppterm
