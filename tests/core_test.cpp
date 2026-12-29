// Backend self-test: vault format/crypto roundtrip, VT emulator, export envelope helpers.
#include "persistence/vault.h"
#include "core/vt.h"
#include "core/ssh.h"
#include "core/json.h"
#include "core/updater.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <sodium.h>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>

namespace fs = std::filesystem;
static int failures = 0;
static int utf8ColsCpp(const std::string& s) {
    int cols = 0;
    for (size_t i = 0; i < s.size();) {
        unsigned char c = (unsigned char)s[i];
        uint32_t cp = c;
        size_t len = 1;
        if ((c & 0xE0) == 0xC0) {
            cp = c & 0x1F;
            len = 2;
        } else if ((c & 0xF0) == 0xE0) {
            cp = c & 0x0F;
            len = 3;
        } else if ((c & 0xF8) == 0xF0) {
            cp = c & 0x07;
            len = 4;
        }
        for (size_t k = 1; k < len && i + k < s.size(); ++k)
            cp = (cp << 6) | ((unsigned char)s[i + k] & 0x3F);
        i += len;
        cols += (cp >= 0x1100 && cp <= 0x115F) || (cp >= 0x2E80 && cp <= 0xA4CF) || (cp >= 0xAC00 && cp <= 0xD7A3) ||
                        (cp >= 0x1F300 && cp <= 0x1FAFF)
                    ? 2
                    : 1;
    }
    return cols;
}
#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                 \
        } else {                                                        \
            std::printf("ok   %s\n", #cond);                            \
        }                                                               \
    } while (0)

int main() {
    const auto tempDirU8 = (fs::temp_directory_path() / "cppterm_core_test").u8string();
    std::string dir(reinterpret_cast<const char*>(tempDirU8.data()), tempDirU8.size());
    std::error_code ec;
    fs::remove_all(fs::u8path(dir), ec);
    fs::create_directories(fs::u8path(dir), ec);
    std::string dbPath = dir + "/vault.db";

    // ---------- Vault ----------
    {
        cppterm::Vault v;
        std::string err;
        CHECK(v.create(dbPath, "correct horse battery", &err));
        if (!err.empty())
            std::printf("create err: %s\n", err.c_str());
        CHECK(v.isUnlocked());
        CHECK(v.meta().vault_id.size() == 36);
        CHECK(v.meta().kdf_memory_kib == 65536 && v.meta().kdf_iterations == 3 && v.meta().kdf_parallelism == 1);
        Group g;
        CHECK(v.createGroup("Production", g, &err));
        Host h;
        h.label = "web-1";
        h.hostname = "web1.example.com";
        h.port = 22;
        h.username = "deploy";
        h.auth_method = "password";
        h.group_id = g.id;
        h.tags = {"web", "prod"};
        h.favorite = true;
        h.notes = "hello";
        CHECK(v.saveHost(h, std::optional<std::string>("s3cret-pass"), &err));
        Host h2;
        h2.label = "web-2";
        h2.hostname = "web2.example.com";
        h2.port = 2222;
        h2.username = "deploy";
        h2.auth_method = "password";
        CHECK(v.saveHost(h2, std::nullopt, &err));
        CHECK(v.saveHost(h2, std::optional<std::string>("another-pass"), &err));
        Snippet s;
        s.name = "Disk usage";
        s.command = "df -h";
        s.description = "Free space";
        CHECK(v.saveSnippet(s, true, &err));
        PortForward f;
        f.host_id = h.id;
        f.name = "postgres";
        f.kind = "local";
        f.bind_host = "127.0.0.1";
        f.bind_port = 15432;
        f.target_host = "db.internal";
        f.target_port = 5432;
        f.auto_start = true;
        CHECK(v.saveForward(f, true, &err));
        KnownHost kh;
        kh.hostname = "web1.example.com";
        kh.port = 22;
        kh.key_type = "ssh-ed25519";
        kh.public_key = "ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA";
        kh.fingerprint_sha256 = "SHA256:test-fp";
        CHECK(v.addKnownHost(kh, &err));
        QJsonObject st;
        st.insert("theme", cppterm::json::str("dark"));
        st.insert("scrollback_lines", 12345);
        CHECK(v.saveSettingsJson(st));
        v.close();
    }
    {
        cppterm::Vault v;
        std::string err;
        CHECK(v.open(dbPath, &err));
        CHECK(!v.isUnlocked());
        CHECK(!v.unlock("wrong password!!", &err));
        CHECK(v.unlock("correct horse battery", &err));
        DemoData d;
        CHECK(v.loadAll(d, &err));
        CHECK(d.groups.size() == 1 && d.hosts.size() == 2 && d.snippets.size() == 1 && d.forwards.size() == 1 &&
              d.known_hosts.size() == 1);
        const Host* web1 = d.hostByLabel("web-1");
        CHECK(web1 != nullptr);
        if (web1) {
            CHECK(web1->tags.size() == 2 && web1->favorite && web1->notes == "hello");
            std::string pw;
            CHECK(v.openSecretString("hosts", web1->id, "password", web1->password_sealed, pw));
            CHECK(pw == "s3cret-pass");
            // Tamper AAD binding: decrypting with wrong record ID must fail.
            std::string bad;
            CHECK(!v.openSecretString("hosts", "wrong-record", "password", web1->password_sealed, bad));
        }
        const QJsonObject st2 = v.loadSettingsJson();
        CHECK(cppterm::json::strOr(st2, "theme") == "dark" && cppterm::json::intOr(st2, "scrollback_lines") == 12345);
        // master password change
        CHECK(v.changeMasterPassword("correct horse battery", "new master password", &err));
        v.close();
        CHECK(v.open(dbPath, &err));
        CHECK(!v.unlock("correct horse battery", &err));
        CHECK(v.unlock("new master password", &err));
        // keychain: remembered device survives auto/manual lock; forget/remember toggle works.
        CHECK(v.enableKeychain("new master password", &err));
        v.autoLock();
        CHECK(!v.isUnlocked());
        CHECK(v.unlockWithKeychain(&err));
        CHECK(v.isUnlocked());
        v.explicitLock();
        CHECK(!v.isUnlocked());
        CHECK(v.meta().keychain_enabled);
        CHECK(v.unlockWithKeychain(&err));
        CHECK(v.forgetKeychain(&err));
        CHECK(!v.meta().keychain_enabled);
        v.autoLock();
        CHECK(!v.unlockWithKeychain(&err));
        CHECK(v.unlock("new master password", &err));
        CHECK(v.rememberKeychain(&err));
        CHECK(v.meta().keychain_enabled);
        v.autoLock();
        CHECK(v.unlockWithKeychain(&err));
        v.close();
        CHECK(v.open(dbPath, &err));
        CHECK(v.meta().keychain_enabled);
        CHECK(v.forgetKeychain(&err));
        CHECK(!v.meta().keychain_enabled);
        v.close();
    }

    // ---------- Generated Ed25519 OpenSSH key ----------
    {
        SshKey gk;
        std::string armor;
        CHECK(cppterm::generateEd25519OpenSshKey("test-key", "test-key@cppterm", gk, armor));
        CHECK(gk.public_key.rfind("ssh-ed25519 ", 0) == 0);
        CHECK(gk.fingerprint_sha256.rfind("SHA256:", 0) == 0);
        CHECK(armor.rfind("-----BEGIN OPENSSH PRIVATE KEY-----", 0) == 0);
        std::ofstream kf(fs::u8path(dir + "/test_key_ed25519"), std::ios::binary | std::ios::trunc);
        kf.write(armor.data(), (std::streamsize)armor.size());
        kf.close();
        std::ofstream pf(fs::u8path(dir + "/test_key_ed25519.pub"), std::ios::binary | std::ios::trunc);
        pf << gk.public_key << "\n";
        pf.close();
    }

    // ---------- JSON/base64 (Qt) ----------
    {
        const QJsonDocument doc = cppterm::json::parse("{\"a\":1,\"b\":[true,null,\"x\\n\\u00e9\"],\"c\":{\"d\":2.5}}");
        CHECK(doc.isObject());
        const QJsonObject j = doc.object();
        CHECK(cppterm::json::intOr(j, "a") == 1 && j.value("b").toArray().size() == 3 &&
              j.value("c").toObject().value("d").toDouble() == 2.5);
        const QByteArray raw = QByteArray::fromHex("000102fafbfcfdfeff");
        const QByteArray b64 = raw.toBase64();
        const auto decoded =
            QByteArray::fromBase64Encoding(b64, QByteArray::Base64Encoding | QByteArray::AbortOnBase64DecodingErrors);
        CHECK(decoded && decoded.decoded == raw);
        // Settings rows are a JSON string containing an object (data-formats.md 2.6).
        QJsonObject original;
        original.insert("theme", cppterm::json::str("light"));
        original.insert("scrollback_lines", 20000);
        QJsonObject restored;
        CHECK(cppterm::json::decodeSettingsRow(cppterm::json::encodeSettingsRow(original), restored));
        CHECK(cppterm::json::strOr(restored, "theme") == "light" &&
              cppterm::json::intOr(restored, "scrollback_lines") == 20000);
        // Directly stored object (older writer) is accepted too.
        CHECK(cppterm::json::decodeSettingsRow(cppterm::json::dumpString(original), restored));
        CHECK(cppterm::json::strOr(restored, "theme") == "light");
    }

    // ---------- VT emulator ----------
    {
        VtTerminal vt(20, 5, 100);
        std::string seq = "hello \x1b[1;31mred\x1b[0m\r\nline2\x1b[38;2;10;20;30mX\x1b[0m";
        vt.feed(seq.data(), seq.size());
        auto snap = vt.snapshot();
        CHECK(snap.lines.size() == 5);
        std::string row0;
        for (auto& sp : snap.lines[0])
            row0 += sp.text;
        CHECK(row0.rfind("hello red", 0) == 0);
        bool foundRed = false, foundRgb = false;
        for (auto& sp : snap.lines[0])
            if (sp.text == "red" && sp.style.fg.kind == VtColorKind::Indexed && sp.style.fg.r == 1 && sp.style.bold)
                foundRed = true;
        for (auto& sp : snap.lines[1])
            if (sp.text == "X" && sp.style.fg.kind == VtColorKind::Rgb && sp.style.fg.r == 10 && sp.style.fg.b == 30)
                foundRgb = true;
        CHECK(foundRed);
        CHECK(foundRgb);
        // cursor position: after X on row1 col6 (len "line2"=5 then X at col5 -> cursor col 6)
        CHECK(snap.cursorRow == 1 && snap.cursorCol == 6);
        // alternate screen keeps main content and restores it
        std::string alt = "\x1b[?1049h\x1b[2J\x1b[HALT";
        vt.feed(alt.data(), alt.size());
        auto s2 = vt.snapshot();
        CHECK(s2.altScreen);
        std::printf("alt debug: sb=%d off=%d cursor=%d,%d lines=%zu l0spans=%zu\n", s2.scrollbackLen, s2.displayOffset,
                    s2.cursorRow, s2.cursorCol, s2.lines.size(), s2.lines[0].size());
        std::string r0;
        for (auto& sp : s2.lines[0])
            r0 += sp.text;
        std::printf("ALT r0=[%s]\n", r0.c_str());
        CHECK(r0 == "ALT");
        std::string back = "\x1b[?1049l";
        vt.feed(back.data(), back.size());
        auto s3 = vt.snapshot();
        std::string r0b;
        for (auto& sp : s3.lines[0])
            r0b += sp.text;
        CHECK(r0b.rfind("hello red", 0) == 0);
        // scrollback
        for (int i = 0; i < 10; ++i) {
            std::string l = "\r\nrow" + std::to_string(i);
            vt.feed(l.data(), l.size());
        }
        CHECK(vt.scrollbackCount() > 0);
        vt.scroll(5);
        CHECK(vt.snapshot().displayOffset == 5);
        // input encoding
        CHECK(vt.encodeKey(VtKey::Up, 0) == "\x1b[A");
        CHECK(vt.encodeKey(VtKey::Enter, 0) == "\r");
        CHECK(vt.encodeKey(VtKey::Char, 4, 'c') == std::string(1, '\x03'));
        std::string pbp = "\x1b[?2004h";
        vt.feed(pbp.data(), pbp.size());
        std::string paste = vt.encodePaste("a\nb\r\nc");
        CHECK(paste == "\x1b[200~a\rb\rc\x1b[201~");
        // OSC 52 ignored, title set (sanitized)
        std::string osc = "\x1b]52;c;AAAA\x07\x1b]0;My Title\x07";
        vt.feed(osc.data(), osc.size());
        CHECK(vt.title() == "My Title");
        // wide chars
        VtTerminal w(10, 2, 10);
        std::string wseq = "a\xE4\xB8\xADz";
        w.feed(wseq.data(), wseq.size());
        auto ws = w.snapshot();
        int dispCols = 0;
        for (auto& sp : ws.lines[0])
            dispCols += utf8ColsCpp(sp.text);
        CHECK(ws.cursorCol == 4);  // a=1 + wide=2 + z=1
    }

    // ---------- Updater: versions, URLs, checksums, transport args, text ----------
    {
        using namespace cppterm::updater;
        auto v21 = Version::parse("0.2.1");
        auto v22 = Version::parse("v0.2.2");
        auto rc = Version::parse("0.2.2-rc.1");
        CHECK(v21.ok() && v22.ok() && rc.ok());
        CHECK(v21.value < v22.value && rc.value < v22.value);
        CHECK(v22.value.toString() == "0.2.2" && rc.value.toString() == "0.2.2-rc.1");
        CHECK(!Version::parse("0.2").ok() && !Version::parse("v0.2.x").ok() && !Version::parse("0.02.1").ok());
        CHECK(versionsMatch("0.2.2", "v0.2.2") && !versionsMatch("0.2.1", "0.2.2"));
        CHECK(isAllowedGithubUrl("https://api.github.com/repos/systemEDOM/cppterm/releases/latest"));
        CHECK(isAllowedGithubUrl("https://github.com/systemEDOM/cppterm/releases/download/v0.2.2/a.exe"));
        CHECK(isAllowedReleaseUrl("https://github.com/systemEDOM/cppterm/releases/tag/v0.2.2"));
        CHECK(!isAllowedGithubUrl("http://api.github.com/x"));
        CHECK(!isAllowedGithubUrl("https://user@github.com/x"));
        CHECK(!isAllowedGithubUrl("https://github.com:8443/x"));
        CHECK(!isAllowedGithubUrl("https://evil.example/x"));
        CHECK(!isAllowedReleaseUrl("https://github.com/other/cppterm/releases/tag/v1"));
        auto args =
            curlArguments("https://api.github.com/x", "application/vnd.github+json", 1024, 60, "CppTerm-Updater/0.2.1");
        CHECK(args.first() == "-q" && args.last() == "https://api.github.com/x");
        CHECK(args.indexOf("--proto") >= 0 && args.indexOf("=https") == args.indexOf("--proto") + 1);
        CHECK(args.indexOf("--proto-redir") >= 0 && args.indexOf("--speed-limit") < 0);
        CHECK(args[args.size() - 2] == "--");
        auto assetArgs =
            curlArguments("https://github.com/x", "application/octet-stream", 2048, 600, "CppTerm-Updater/0.2.1");
        CHECK(assetArgs.contains("--speed-limit") && assetArgs.indexOf("1024") > assetArgs.indexOf("--speed-limit"));
        CHECK(cleanText("line1\r\nline2\x07\tend", 64, true) == "line1\nline2\tend");
        CHECK(cleanText("curl: \x1b[31mfailed\nplease retry", 64, false) == "curl: [31mfailed please retry");
        CHECK(truncateUtf8("h\xC3\xA9llo", 2) == "h" && truncateUtf8("h\xC3\xA9llo", 3) == "h\xC3\xA9");
        auto parsed = parseChecksums(std::string(64, 'a') + "  file.exe\r\n" + std::string(64, 'b') + " *other.bin\n");
        CHECK(parsed.ok() && parsed.value.size() == 2 && parsed.value[0].filename == "file.exe" &&
              parsed.value[1].filename == "other.bin" && parsed.value[0].digestHex == std::string(64, 'a'));
        CHECK(!parseChecksums(std::string(64, 'A') + "  file.exe\n").ok());
        CHECK(!parseChecksums(std::string(64, 'a') + " file.exe\n").ok());
        CHECK(!parseChecksums(std::string(64, 'a') + "  file.exe\n" + std::string(64, 'a') + "  file.exe\n").ok());
    }

    // ---------- Updater: release check, signature verification, state ----------
    {
        using namespace cppterm::updater;
        struct MockHttp : HttpTransport {
            struct Route {
                std::string url;
                QByteArray body;
            };
            struct Call {
                std::string url, accept;
                size_t maxBytes = 0;
                uint64_t timeoutSecs = 0;
            };
            std::vector<Route> routes;
            std::vector<Call> calls;
            void add(const std::string& url, const QByteArray& body) { routes.push_back({url, body}); }
            Result<QByteArray> get(const std::string& url, const std::string& accept, size_t maxBytes,
                                   uint64_t timeoutSecs) override {
                calls.push_back({url, accept, maxBytes, timeoutSecs});
                for (const auto& r : routes) {
                    if (r.url != url)
                        continue;
                    if (static_cast<uint64_t>(r.body.size()) > maxBytes) {
                        Result<QByteArray> res;
                        res.error.kind = ErrorKind::TooLarge;
                        res.error.message = "update payload exceeds the allowed size limit";
                        return res;
                    }
                    Result<QByteArray> res;
                    res.value = r.body;
                    return res;
                }
                Result<QByteArray> res;
                res.error.kind = ErrorKind::Transport;
                res.error.message = "mock: unexpected URL " + url;
                return res;
            }
        };
        const std::string tag = "v0.2.2";
        const std::string assetNameExpected = "cppterm-0.2.2-windows-x64-updater-payload.bin";
        const std::string base = "https://github.com/systemEDOM/cppterm/releases/download/v0.2.2/";
        auto assetObj = [&](const std::string& name, uint64_t size) {
            QJsonObject a;
            a.insert("name", QString::fromStdString(name));
            a.insert("browser_download_url", QString::fromStdString(base + name));
            a.insert("size", static_cast<qint64>(size));
            return a;
        };
        auto releaseJson = [&](const std::string& tagText, bool draft, bool prerelease, const QJsonArray& assets) {
            QJsonObject o;
            o.insert("tag_name", QString::fromStdString(tagText));
            o.insert("body", "line1\r\nline2\x07\tend");
            o.insert("html_url",
                     "https://github.com/systemEDOM/cppterm/releases/tag/" + QString::fromStdString(tagText));
            o.insert("draft", draft);
            o.insert("prerelease", prerelease);
            o.insert("assets", assets);
            return QJsonDocument(o).toJson(QJsonDocument::Compact);
        };
        QJsonArray fullAssets;
        fullAssets.append(assetObj(assetNameExpected, 3));
        fullAssets.append(assetObj("SHA256SUMS.txt", 100));
        fullAssets.append(assetObj("SHA256SUMS.txt.sig", 64));

        MockHttp http;
        http.add(kApiUrl, releaseJson(tag, false, false, fullAssets));
        if (currentPlatformSupported()) {
            auto checked = checkForUpdate("0.2.1", http);
            CHECK(checked.ok() && checked.value.candidate.has_value());
            if (checked.ok() && checked.value.candidate) {
                const Candidate& c = *checked.value.candidate;
                CHECK(c.version == "0.2.2" && c.tag == tag && c.notes == "line1\nline2\tend");
                CHECK(c.htmlUrl == "https://github.com/systemEDOM/cppterm/releases/tag/v0.2.2");
                CHECK(c.assetName == assetNameExpected && c.assetUrl == base + assetNameExpected);
                CHECK(c.checksumsUrl == base + "SHA256SUMS.txt" &&
                      c.checksumsSignatureUrl == base + "SHA256SUMS.txt.sig");
                CHECK(c.size && *c.size == 3);
            }
            CHECK(!http.calls.empty() && http.calls[0].accept == "application/vnd.github+json" &&
                  http.calls[0].maxBytes == kApiMaxBytes && http.calls[0].timeoutSecs == kMetadataTimeoutSecs);
            auto same = checkForUpdate("0.2.2", http);
            CHECK(same.ok() && !same.value.candidate.has_value());
            MockHttp httpDraft;
            httpDraft.add(kApiUrl, releaseJson(tag, true, false, fullAssets));
            auto draftRes = checkForUpdate("0.2.1", httpDraft);
            CHECK(draftRes.ok() && !draftRes.value.candidate.has_value());
            MockHttp httpPre;
            httpPre.add(kApiUrl, releaseJson("v0.2.2-rc.1", false, false, fullAssets));
            auto preRes = checkForUpdate("0.2.1", httpPre);
            CHECK(!preRes.ok() && preRes.error.kind == ErrorKind::InvalidRelease);
            MockHttp httpMissingSig;
            QJsonArray noSig;
            noSig.append(assetObj(assetNameExpected, 3));
            noSig.append(assetObj("SHA256SUMS.txt", 100));
            httpMissingSig.add(kApiUrl, releaseJson(tag, false, false, noSig));
            auto noSigRes = checkForUpdate("0.2.1", httpMissingSig);
            CHECK(!noSigRes.ok() && noSigRes.error.kind == ErrorKind::AssetNotFound);
        } else {
            // Self-update is Windows x64 only; other platforms must fail before any request.
            auto unsupported = checkForUpdate("0.2.1", http);
            CHECK(!unsupported.ok() && unsupported.error.kind == ErrorKind::UnsupportedPlatform);
            CHECK(http.calls.empty());
        }

        // Signed checksums with a synthetic Ed25519 key.
        CHECK(sodium_init() >= 0);
        unsigned char pk[32], sk[64];
        CHECK(crypto_sign_keypair(pk, sk) == 0);
        auto hexOf = [](const unsigned char* p, size_t n) {
            static const char* d = "0123456789abcdef";
            std::string out;
            for (size_t i = 0; i < n; ++i) {
                out.push_back(d[p[i] >> 4]);
                out.push_back(d[p[i] & 15]);
            }
            return out;
        };
        const std::string pubHex = hexOf(pk, sizeof(pk));
        const QByteArray payload("abc", 3);
        const std::string sums = sha256Hex(payload) + "  " + assetNameExpected + "\n";
        const QByteArray sumsBytes(sums.data(), static_cast<qsizetype>(sums.size()));
        unsigned char sig[64];
        unsigned long long sigLen = 0;
        CHECK(crypto_sign_detached(sig, &sigLen, reinterpret_cast<const unsigned char*>(sumsBytes.constData()),
                                   static_cast<unsigned long long>(sumsBytes.size()), sk) == 0 &&
              sigLen == 64);
        MockHttp dl;
        dl.add(base + "SHA256SUMS.txt", sumsBytes);
        dl.add(base + "SHA256SUMS.txt.sig", QByteArray(reinterpret_cast<const char*>(sig), 64));
        dl.add(base + assetNameExpected, payload);
        Candidate cand;
        cand.version = "0.2.2";
        cand.tag = tag;
        cand.htmlUrl = "https://github.com/systemEDOM/cppterm/releases/tag/v0.2.2";
        cand.assetName = assetNameExpected;
        cand.assetUrl = base + assetNameExpected;
        cand.checksumsUrl = base + "SHA256SUMS.txt";
        cand.checksumsSignatureUrl = base + "SHA256SUMS.txt.sig";
        cand.size = 3;
        auto got = downloadAndVerifyWithKey(cand, dl, pubHex);
        CHECK(got.ok() && got.value == payload && dl.calls.size() == 3);
        CHECK(dl.calls[0].timeoutSecs == kMetadataTimeoutSecs && dl.calls[2].timeoutSecs == kAssetTimeoutSecs);
        // Wrong key / tampered signature stop before payload fetch.
        MockHttp tampered;
        tampered.add(cand.checksumsUrl, sumsBytes);
        QByteArray badSig(reinterpret_cast<const char*>(sig), 64);
        badSig[0] = static_cast<char>(badSig[0] ^ 0x40);
        tampered.add(cand.checksumsSignatureUrl, badSig);
        tampered.add(cand.assetUrl, payload);
        auto badKey = downloadAndVerifyWithKey(cand, tampered, std::string(64, '0'));
        CHECK(!badKey.ok() && badKey.error.kind == ErrorKind::InvalidSignature && tampered.calls.size() == 2);
        // Checksum mismatch after valid signature.
        MockHttp mismatch;
        mismatch.add(cand.checksumsUrl, sumsBytes);
        mismatch.add(cand.checksumsSignatureUrl, QByteArray(reinterpret_cast<const char*>(sig), 64));
        mismatch.add(cand.assetUrl, QByteArray("abd", 3));
        auto mismatchRes = downloadAndVerifyWithKey(cand, mismatch, pubHex);
        CHECK(!mismatchRes.ok() && mismatchRes.error.kind == ErrorKind::ChecksumMismatch);

        // State round-trip, throttle, corruption.
        const std::string updaterDir = dir + "/updater";
        fs::create_directories(fs::u8path(updaterDir), ec);
        const std::string statePath = updaterDir + "/updater-state.json";
        UpdateState st;
        CHECK(loadState(statePath).lastCheckedUnix == std::nullopt);
        CHECK(checkDue(st, 1000));
        recordChecked(st, 1000);
        CHECK(!checkDue(st, 1000 + 86399) && checkDue(st, 1000 + 86400) && !checkDue(st, 999));
        st.stagedVersion = "0.2.2";
        st.failedVersion = "0.2.1";
        st.appliedVersion = "0.2.0";
        st.pendingVersion = "0.2.2";
        st.pendingLaunches = 1;
        CHECK(saveState(statePath, st).ok());
        UpdateState loaded = loadState(statePath);
        CHECK(loaded.lastCheckedUnix == 1000 && loaded.stagedVersion == "0.2.2" && loaded.failedVersion == "0.2.1" &&
              loaded.appliedVersion == "0.2.0" && loaded.pendingVersion == "0.2.2" && loaded.pendingLaunches == 1);
        {
            std::ofstream bad(statePath, std::ios::binary | std::ios::trunc);
            bad << "{not json";
        }
        CHECK(loadState(statePath).lastCheckedUnix == std::nullopt && loadState(statePath).pendingLaunches == 0);
    }

    // ---------- Updater: staging, apply, pending rollback, confirm, seams ----------
    {
        using namespace cppterm::updater;
        auto writeFile = [](const std::string& path, const std::string& data) {
            std::ofstream f(fs::u8path(path), std::ios::binary | std::ios::trunc);
            f.write(data.data(), static_cast<std::streamsize>(data.size()));
        };
        auto readFile = [](const std::string& path) {
            std::ifstream f(fs::u8path(path), std::ios::binary);
            return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        };
        const std::string baseDir = dir + "/updater_stage";
        fs::create_directories(fs::u8path(baseDir), ec);
        const std::string exe = baseDir + "/CppTerm.exe";
        const std::string statePath = baseDir + "/state.json";
        const QByteArray oldBytes("old-0.2.1-exe", 13);
        const QByteArray newBytes("new-0.2.2-exe", 13);
        writeFile(exe, std::string(oldBytes.constData(), static_cast<size_t>(oldBytes.size())));
        CHECK(ensureWritable(exe).ok());
        CHECK(!fs::exists(fs::u8path(partialPath(exe))));

        auto v22 = Version::parse("0.2.2").value;
        CHECK(!stageUpdate(exe, v22, "nothex", newBytes).ok());
        CHECK(stageUpdate(exe, v22, std::string(64, '0'), newBytes).error.kind == ErrorKind::ChecksumMismatch);
        CHECK(!fs::exists(fs::u8path(stagingPath(exe))));
        CHECK(stageUpdate(exe, v22, sha256Hex(newBytes), newBytes).ok());
        CHECK(isRegularFile(stagingPath(exe)) && isRegularFile(metaPath(exe)));
        CHECK(stagedVersionOnDisk(exe) == "0.2.2");
        // Tampered .new is rejected and deleted.
        {
            std::string tampered = readFile(stagingPath(exe));
            tampered[0] ^= 0x01;
            writeFile(stagingPath(exe), tampered);
            auto rej = applyStaged(exe, "0.2.1");
            CHECK(rej.ok() && rej.value.kind == ApplyKind::Rejected &&
                  rej.value.reason == "staged update checksum mismatch");
            CHECK(!fs::exists(fs::u8path(stagingPath(exe))) && !fs::exists(fs::u8path(metaPath(exe))));
            CHECK(readFile(exe) == std::string(oldBytes.constData(), static_cast<size_t>(oldBytes.size())));
        }
        // Stage older/equal version rejected.
        CHECK(stageUpdate(exe, Version::parse("0.2.1").value, sha256Hex(newBytes), newBytes).ok());
        auto older = applyStaged(exe, "0.2.1");
        CHECK(older.ok() && older.value.kind == ApplyKind::Rejected &&
              older.value.reason == "staged version is not newer");
        CHECK(!fs::exists(fs::u8path(stagingPath(exe))));

        // Startup apply + confirm healthy.
        CHECK(stageUpdate(exe, v22, sha256Hex(newBytes), newBytes).ok());
        auto applied = applyOnStartup(exe, "0.2.1", statePath);
        CHECK(applied.kind == ApplyKind::Applied && applied.version == "0.2.2");
        CHECK(readFile(exe) == std::string(newBytes.constData(), static_cast<size_t>(newBytes.size())));
        CHECK(readFile(oldPath(exe)) == std::string(oldBytes.constData(), static_cast<size_t>(oldBytes.size())));
        UpdateState st = loadState(statePath);
        CHECK(st.appliedVersion == "0.2.2" && st.pendingVersion == "0.2.2" && st.pendingLaunches == 0 &&
              !st.stagedVersion && !st.failedVersion);
        confirmHealthy(exe, "0.2.2", statePath);
        CHECK(!fs::exists(fs::u8path(oldPath(exe))));
        st = loadState(statePath);
        CHECK(!st.pendingVersion && !st.failedVersion);

        // Two unconfirmed launches increment; the third rolls back.
        writeFile(exe, std::string(newBytes.constData(), static_cast<size_t>(newBytes.size())));
        writeFile(oldPath(exe), std::string(oldBytes.constData(), static_cast<size_t>(oldBytes.size())));
        st = {};
        st.pendingVersion = "0.2.2";
        st.pendingLaunches = 0;
        CHECK(saveState(statePath, st).ok());
        CHECK(applyOnStartup(exe, "0.2.2", statePath).kind == ApplyKind::NoPending);
        CHECK(loadState(statePath).pendingLaunches == 1);
        CHECK(applyOnStartup(exe, "0.2.2", statePath).kind == ApplyKind::NoPending);
        CHECK(loadState(statePath).pendingLaunches == 2);
        auto rb = applyOnStartup(exe, "0.2.2", statePath);
        CHECK(rb.kind == ApplyKind::RolledBack && rb.version == "0.2.2");
        CHECK(readFile(exe) == std::string(oldBytes.constData(), static_cast<size_t>(oldBytes.size())));
        CHECK(!fs::exists(fs::u8path(oldPath(exe))) && !fs::exists(fs::u8path(brokenPath(exe))));
        st = loadState(statePath);
        CHECK(st.failedVersion == "0.2.2" && !st.pendingVersion && !st.appliedVersion && !st.stagedVersion);

        // Failed-version loop guard keeps the staged files and rejects startup apply.
        CHECK(stageUpdate(exe, v22, sha256Hex(newBytes), newBytes).ok());
        auto guarded = applyOnStartup(exe, "0.2.1", statePath);
        CHECK(guarded.kind == ApplyKind::Rejected &&
              guarded.reason == "a previous attempt failed; choose Restart now to retry");
        CHECK(isRegularFile(stagingPath(exe)) && isRegularFile(metaPath(exe)));

        // Rename failures: three retries with 50/150/400 ms backoff, rollback restores previous exe.
        const std::string seamDir = dir + "/updater_seams";
        fs::create_directories(fs::u8path(seamDir), ec);
        const std::string seamExe = seamDir + "/CppTerm.exe";
        writeFile(seamExe, std::string(oldBytes.constData(), static_cast<size_t>(oldBytes.size())));
        CHECK(stageUpdate(seamExe, v22, sha256Hex(newBytes), newBytes).ok());
        StageSeams failing;
        std::vector<int> slept;
        failing.sleepMs = [&](int ms) {
            slept.push_back(ms);
        };
        failing.rename = [&](const std::string& from, const std::string& to, std::error_code& e) {
            if (from == stagingPath(seamExe) && to == seamExe) {
                e = std::make_error_code(std::errc::permission_denied);
                return false;
            }
            fs::rename(fs::u8path(from), fs::u8path(to), e);
            return !e;
        };
        auto failedInstall = applyStaged(seamExe, "0.2.1", &failing);
        CHECK(!failedInstall.ok() && failedInstall.error.kind == ErrorKind::Io);
        CHECK(failedInstall.error.message.find("previous executable restored") != std::string::npos);
        CHECK((slept == std::vector<int>{50, 150, 400}));
        CHECK(readFile(seamExe) == std::string(oldBytes.constData(), static_cast<size_t>(oldBytes.size())));
        CHECK(isRegularFile(stagingPath(seamExe)) && isRegularFile(metaPath(seamExe)));
        // Retry succeeds on the second attempt for exe -> .old.
        StageSeams retry;
        std::vector<int> slept2;
        retry.sleepMs = [&](int ms) {
            slept2.push_back(ms);
        };
        int moveAttempts = 0;
        retry.rename = [&](const std::string& from, const std::string& to, std::error_code& e) {
            if (from == seamExe && to == oldPath(seamExe)) {
                if (++moveAttempts == 1) {
                    e = std::make_error_code(std::errc::permission_denied);
                    return false;
                }
            }
            fs::rename(fs::u8path(from), fs::u8path(to), e);
            return !e;
        };
        auto retried = applyStaged(seamExe, "0.2.1", &retry);
        CHECK(retried.ok() && retried.value.kind == ApplyKind::Applied && (slept2 == std::vector<int>{50}));
        CHECK(readFile(seamExe) == std::string(newBytes.constData(), static_cast<size_t>(newBytes.size())));
    }

    std::printf("\n%s (%d failures)\n", failures == 0 ? "ALL PASSED" : "FAILURES", failures);
    return failures == 0 ? 0 : 1;
}
