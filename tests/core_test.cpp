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
#include <sqlite3.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>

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

        // Key referenced by key-auth identities below.
        SshKey hostKey;
        std::string hostKeyArmor;
        CHECK(cppterm::generateEd25519OpenSshKey("host-key", "host-key@cppterm", hostKey, hostKeyArmor));
        CHECK(v.saveKey(hostKey, hostKeyArmor, std::nullopt, true, &err));

        Host h;
        h.label = "web-1";
        h.hostname = "web1.example.com";
        h.port = 22;
        h.group_id = g.id;
        h.tags = {"web", "prod"};
        h.favorite = true;
        h.notes = "hello";
        HostIdentity deploy;
        deploy.id = "id-web1-deploy";
        deploy.username = "deploy";
        deploy.auth_method = "password";
        h.identities.push_back(deploy);
        std::map<std::string, std::string> web1Passwords;
        web1Passwords["id-web1-deploy"] = "s3cret-pass";
        CHECK(v.saveHost(h, web1Passwords, &err));
        CHECK(!h.id.empty() && h.identities.size() == 1 && h.identities[0].id == "id-web1-deploy" &&
              h.identities[0].host_id == h.id && h.identities[0].is_default);

        Host h2;
        h2.label = "web-2";
        h2.hostname = "web2.example.com";
        h2.port = 2222;
        HostIdentity deploy2;
        deploy2.id = "id-web2-deploy";
        deploy2.username = "deploy";
        deploy2.auth_method = "password";
        h2.identities.push_back(deploy2);
        CHECK(v.saveHost(h2, std::map<std::string, std::string>{}, &err));  // no password yet
        CHECK(h2.identities[0].password_sealed.empty());
        std::map<std::string, std::string> web2Passwords;
        web2Passwords["id-web2-deploy"] = "another-pass";
        CHECK(v.saveHost(h2, web2Passwords, &err));
        CHECK(!h2.identities[0].password_sealed.empty());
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
              d.known_hosts.size() == 1 && d.keys.size() == 1);
        const Host* web1 = d.hostByLabel("web-1");
        CHECK(web1 != nullptr);
        if (web1) {
            CHECK(web1->tags.size() == 2 && web1->favorite && web1->notes == "hello");
            CHECK(web1->identities.size() == 1);
            const HostIdentity* def = web1->defaultIdentity();
            CHECK(def != nullptr && def->id == "id-web1-deploy" && def->username == "deploy" && def->is_default &&
                  def->auth_method == "password" && !def->key_id.has_value());
            if (def) {
                std::string pw;
                CHECK(v.openSecretString("hosts", def->id, "password", def->password_sealed, pw));
                CHECK(pw == "s3cret-pass");
                // Tamper AAD binding: decrypting with wrong record ID must fail.
                std::string bad;
                CHECK(!v.openSecretString("hosts", "wrong-record", "password", def->password_sealed, bad));
            }
        }
        const Host* web2 = d.hostByLabel("web-2");
        CHECK(web2 != nullptr);
        if (web2) {
            const HostIdentity* def2 = web2->defaultIdentity();
            CHECK(web2->identities.size() == 1 && def2 != nullptr && def2->username == "deploy");
            if (def2) {
                std::string pw2;
                CHECK(v.openSecretString("hosts", def2->id, "password", def2->password_sealed, pw2));
                CHECK(pw2 == "another-pass");
            }
        }
        const std::string web1Id = web1 ? web1->id : std::string();
        const std::string hostKeyId = d.keys.empty() ? std::string() : d.keys[0].id;

        // ---------- Multi-identity hosts ----------
        {
            DemoData d2;
            CHECK(v.loadAll(d2, &err));
            Host* cur = d2.hostById(web1Id);
            CHECK(cur != nullptr && cur->identities.size() == 1);
            if (cur) {
                std::vector<uint8_t> deployBlob = cur->identities[0].password_sealed;
                HostIdentity root;
                root.id = "id-web1-root";
                root.username = "root";
                root.auth_method = "key";
                root.key_id = hostKeyId;
                cur->identities.push_back(root);
                CHECK(v.saveHost(*cur, std::map<std::string, std::string>{}, &err));
                // Existing sealed password is preserved byte-for-byte when no new password is supplied.
                CHECK(cur->identities[0].password_sealed == deployBlob);
                CHECK(cur->identities[1].password_sealed.empty());
                CHECK(cur->identities[0].is_default && !cur->identities[1].is_default);
            }
            DemoData d3;
            CHECK(v.loadAll(d3, &err));
            const Host* w3 = d3.hostById(web1Id);
            CHECK(w3 != nullptr && w3->identities.size() == 2);
            if (w3) {
                CHECK(w3->defaultIdentity() != nullptr && w3->defaultIdentity()->username == "deploy");
                const HostIdentity* dep = w3->identityByUsername("deploy");
                const HostIdentity* rt = w3->identityByUsername("root");
                CHECK(dep != nullptr && rt != nullptr);
                if (dep) {
                    std::string pw;
                    CHECK(v.openSecretString("hosts", dep->id, "password", dep->password_sealed, pw));
                    CHECK(pw == "s3cret-pass");
                }
                if (rt) {
                    CHECK(rt->auth_method == "key" && rt->key_id.has_value() && *rt->key_id == hostKeyId &&
                          !rt->is_default && rt->password_sealed.empty());
                }
            }
        }
        // Switching the default identity round-trips.
        {
            DemoData d4;
            CHECK(v.loadAll(d4, &err));
            Host* cur = d4.hostById(web1Id);
            CHECK(cur != nullptr && cur->identities.size() == 2);
            if (cur) {
                for (auto& ident : cur->identities)
                    ident.is_default = ident.username == "root";
                CHECK(v.saveHost(*cur, std::map<std::string, std::string>{}, &err));
            }
            DemoData d5;
            CHECK(v.loadAll(d5, &err));
            const Host* w5 = d5.hostById(web1Id);
            CHECK(w5 != nullptr && w5->defaultIdentity() != nullptr && w5->defaultIdentity()->username == "root");
            CHECK(w5 != nullptr && w5->identityByUsername("deploy") != nullptr &&
                  !w5->identityByUsername("deploy")->is_default);
        }
        // Multiple flagged defaults: the first flagged identity wins, the rest are cleared.
        {
            DemoData d6;
            CHECK(v.loadAll(d6, &err));
            Host* cur = d6.hostById(web1Id);
            CHECK(cur != nullptr && cur->identities.size() == 2);
            if (cur) {
                for (auto& ident : cur->identities)
                    ident.is_default = true;
                CHECK(v.saveHost(*cur, std::map<std::string, std::string>{}, &err));
                CHECK(cur->identities[0].username == "deploy" && cur->identities[0].is_default &&
                      !cur->identities[1].is_default);
            }
            DemoData d7;
            CHECK(v.loadAll(d7, &err));
            const Host* w7 = d7.hostById(web1Id);
            CHECK(w7 != nullptr && w7->identities.size() == 2 && w7->identities[0].username == "deploy" &&
                  w7->identities[0].is_default && !w7->identities[1].is_default);
        }
        // No flagged default: the first identity becomes the default.
        {
            DemoData d8;
            CHECK(v.loadAll(d8, &err));
            Host* cur = d8.hostById(web1Id);
            CHECK(cur != nullptr && cur->identities.size() == 2);
            if (cur) {
                for (auto& ident : cur->identities)
                    ident.is_default = false;
                CHECK(v.saveHost(*cur, std::map<std::string, std::string>{}, &err));
                CHECK(cur->identities[0].is_default && !cur->identities[1].is_default);
            }
            DemoData d9;
            CHECK(v.loadAll(d9, &err));
            const Host* w9 = d9.hostById(web1Id);
            CHECK(w9 != nullptr && w9->identities.size() == 2 && w9->defaultIdentity() != nullptr &&
                  w9->defaultIdentity()->username == "deploy");
        }
        // Updating one password replaces only that identity's blob.
        {
            DemoData da;
            CHECK(v.loadAll(da, &err));
            Host* cur = da.hostById(web1Id);
            HostIdentity* dep = cur ? cur->identityByUsername("deploy") : nullptr;
            HostIdentity* rt = cur ? cur->identityByUsername("root") : nullptr;
            CHECK(cur != nullptr && dep != nullptr && rt != nullptr);
            if (cur && dep && rt) {
                std::vector<uint8_t> before = dep->password_sealed;
                std::vector<uint8_t> rootBefore = rt->password_sealed;
                std::map<std::string, std::string> pws;
                pws[dep->id] = "changed-pass";
                CHECK(v.saveHost(*cur, pws, &err));
                HostIdentity* depAfter = cur->identityByUsername("deploy");
                HostIdentity* rtAfter = cur->identityByUsername("root");
                CHECK(depAfter != nullptr && rtAfter != nullptr);
                if (depAfter && rtAfter) {
                    CHECK(!depAfter->password_sealed.empty() && depAfter->password_sealed != before);
                    CHECK(rtAfter->password_sealed == rootBefore);
                    std::string pw;
                    CHECK(v.openSecretString("hosts", depAfter->id, "password", depAfter->password_sealed, pw));
                    CHECK(pw == "changed-pass");
                    DemoData db;
                    CHECK(v.loadAll(db, &err));
                    const Host* wb = db.hostById(web1Id);
                    const HostIdentity* depDb = wb ? wb->identityByUsername("deploy") : nullptr;
                    CHECK(depDb != nullptr && depDb->password_sealed == depAfter->password_sealed);
                    if (depDb) {
                        std::string pwDb;
                        CHECK(v.openSecretString("hosts", depDb->id, "password", depDb->password_sealed, pwDb));
                        CHECK(pwDb == "changed-pass");
                    }
                }
            }
        }
        // Non-key auth clears any stale key_id when switching to agent auth.
        {
            DemoData dc;
            CHECK(v.loadAll(dc, &err));
            Host* cur = dc.hostById(web1Id);
            HostIdentity* rt = cur ? cur->identityByUsername("root") : nullptr;
            CHECK(rt != nullptr);
            if (cur && rt) {
                rt->auth_method = "agent";
                CHECK(rt->key_id.has_value());
                CHECK(v.saveHost(*cur, std::map<std::string, std::string>{}, &err));
                rt = cur->identityByUsername("root");
                CHECK(rt != nullptr && !rt->key_id.has_value() && rt->auth_method == "agent");
            }
        }
        // Validation failures are rejected with friendly errors and leave stored hosts untouched.
        {
            DemoData dd;
            CHECK(v.loadAll(dd, &err));
            Host* cur = dd.hostById(web1Id);
            CHECK(cur != nullptr);
            if (cur) {
                Host badUser = *cur;
                HostIdentity dupUser;
                dupUser.id = "id-dup-user";
                dupUser.username = "  DEPLOY  ";
                dupUser.auth_method = "agent";
                badUser.identities.push_back(dupUser);
                std::string e;
                CHECK(!v.saveHost(badUser, std::map<std::string, std::string>{}, &e));
                CHECK(e == "Each user can appear only once on a host.");
            }
            std::string e;
            Host badKey;
            badKey.label = "bad-key";
            badKey.hostname = "bad-key.example.com";
            HostIdentity bk;
            bk.username = "root";
            bk.auth_method = "key";
            badKey.identities.push_back(bk);
            CHECK(!v.saveHost(badKey, std::map<std::string, std::string>{}, &e));
            CHECK(e == "Choose a key, or generate one in the keychain.");

            Host emptyUsers;
            emptyUsers.label = "empty-users";
            emptyUsers.hostname = "empty-users.example.com";
            CHECK(!v.saveHost(emptyUsers, std::map<std::string, std::string>{}, &e));
            CHECK(e == "A host needs at least one user.");

            Host blankUser;
            blankUser.label = "blank-user";
            blankUser.hostname = "blank-user.example.com";
            HostIdentity bu;
            bu.username = "   ";
            bu.auth_method = "agent";
            blankUser.identities.push_back(bu);
            CHECK(!v.saveHost(blankUser, std::map<std::string, std::string>{}, &e));
            CHECK(e == "Enter the SSH username.");

            Host dupHost;
            dupHost.label = "web-1-again";
            dupHost.hostname = " WEB1.example.com ";
            dupHost.port = 22;
            HostIdentity dh;
            dh.username = "other";
            dh.auth_method = "agent";
            dupHost.identities.push_back(dh);
            CHECK(!v.saveHost(dupHost, std::map<std::string, std::string>{}, &e));
            CHECK(e == "A host with this address already exists. Edit that host to add another user.");
        }
        // Removing an identity deletes it; the default moves to the first remaining identity.
        {
            DemoData de;
            CHECK(v.loadAll(de, &err));
            Host* cur = de.hostById(web1Id);
            CHECK(cur != nullptr && cur->identities.size() == 2);
            if (cur) {
                for (auto& ident : cur->identities)
                    ident.is_default = ident.username == "root";
                CHECK(v.saveHost(*cur, std::map<std::string, std::string>{}, &err));
                cur->identities.erase(std::remove_if(cur->identities.begin(), cur->identities.end(),
                                                     [](const HostIdentity& i) { return i.username == "root"; }),
                                      cur->identities.end());
                CHECK(cur->identities.size() == 1);
                CHECK(v.saveHost(*cur, std::map<std::string, std::string>{}, &err));
                CHECK(cur->identities.size() == 1 && cur->identities[0].username == "deploy" &&
                      cur->identities[0].is_default);
            }
            DemoData df;
            CHECK(v.loadAll(df, &err));
            const Host* wf = df.hostById(web1Id);
            CHECK(wf != nullptr && wf->identities.size() == 1 && wf->identityByUsername("root") == nullptr &&
                  wf->defaultIdentity() != nullptr && wf->defaultIdentity()->username == "deploy" &&
                  wf->defaultIdentity()->is_default);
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

    // ---------- Host schema v1 -> v2 migration ----------
    {
        const std::string legacyPath = dir + "/legacy_v1.db";
        const char* legacySchema = R"SQL(
CREATE TABLE vault_meta (
    id                   INTEGER PRIMARY KEY CHECK (id = 1),
    vault_id             TEXT    NOT NULL UNIQUE,
    kdf_algorithm        TEXT    NOT NULL CHECK (kdf_algorithm = 'argon2id'),
    kdf_memory_kib       INTEGER NOT NULL CHECK (kdf_memory_kib BETWEEN 8 AND 2097152),
    kdf_iterations       INTEGER NOT NULL CHECK (kdf_iterations BETWEEN 1 AND 64),
    kdf_parallelism      INTEGER NOT NULL CHECK (kdf_parallelism BETWEEN 1 AND 8),
    kdf_salt             BLOB    NOT NULL CHECK (length(kdf_salt) = 16),
    wrapped_dek          BLOB    NOT NULL CHECK (length(wrapped_dek) >= 41),
    keychain_wrapped_dek BLOB    NULL CHECK (keychain_wrapped_dek IS NULL OR length(keychain_wrapped_dek) >= 41),
    keychain_enabled     INTEGER NOT NULL DEFAULT 0 CHECK (keychain_enabled IN (0, 1)),
    created_at           INTEGER NOT NULL,
    updated_at           INTEGER NOT NULL,
    CHECK (keychain_enabled = 0 OR keychain_wrapped_dek IS NOT NULL)
);
CREATE TABLE groups (
    id         TEXT    PRIMARY KEY,
    name       TEXT    NOT NULL,
    name_key   TEXT    NOT NULL UNIQUE,
    sort_order INTEGER NOT NULL DEFAULT 0,
    created_at INTEGER NOT NULL,
    updated_at INTEGER NOT NULL
);
CREATE TABLE ssh_keys (
    id                  TEXT    PRIMARY KEY,
    name                TEXT    NOT NULL,
    key_type            TEXT    NOT NULL,
    fingerprint_sha256  TEXT    NOT NULL UNIQUE,
    public_key          TEXT    NOT NULL,
    has_passphrase      INTEGER NOT NULL CHECK (has_passphrase IN (0, 1)),
    private_key_sealed  BLOB    NOT NULL CHECK (length(private_key_sealed) >= 41),
    passphrase_sealed   BLOB    NULL CHECK (passphrase_sealed IS NULL OR length(passphrase_sealed) >= 41),
    created_at          INTEGER NOT NULL,
    updated_at          INTEGER NOT NULL,
    CHECK ((has_passphrase = 1) = (passphrase_sealed IS NOT NULL))
);
CREATE TABLE hosts (
    id              TEXT    PRIMARY KEY,
    label           TEXT    NOT NULL,
    hostname        TEXT    NOT NULL,
    port            INTEGER NOT NULL CHECK (port BETWEEN 1 AND 65535),
    username        TEXT    NOT NULL,
    auth_method     TEXT    NOT NULL CHECK (auth_method IN ('password', 'key', 'agent')),
    key_id          TEXT    NULL REFERENCES ssh_keys(id) ON DELETE RESTRICT,
    group_id        TEXT    NULL REFERENCES groups(id) ON DELETE SET NULL,
    tags            TEXT    NOT NULL DEFAULT '[]',
    favorite        INTEGER NOT NULL DEFAULT 0 CHECK (favorite IN (0, 1)),
    notes           TEXT    NOT NULL DEFAULT '',
    password_sealed BLOB    NULL CHECK (password_sealed IS NULL OR length(password_sealed) >= 41),
    natural_key     TEXT    NOT NULL UNIQUE,
    created_at      INTEGER NOT NULL,
    updated_at      INTEGER NOT NULL,
    CHECK ((auth_method = 'key') = (key_id IS NOT NULL)),
    CHECK (password_sealed IS NULL OR auth_method = 'password')
);
CREATE INDEX idx_hosts_group ON hosts(group_id);
CREATE INDEX idx_hosts_key   ON hosts(key_id);
CREATE TABLE known_hosts (
    id                 TEXT    PRIMARY KEY,
    hostname           TEXT    NOT NULL,
    port               INTEGER NOT NULL CHECK (port BETWEEN 1 AND 65535),
    key_type           TEXT    NOT NULL,
    public_key         TEXT    NOT NULL,
    fingerprint_sha256 TEXT    NOT NULL,
    natural_key        TEXT    NOT NULL UNIQUE,
    added_at           INTEGER NOT NULL
);
CREATE TABLE snippets (
    id          TEXT    PRIMARY KEY,
    name        TEXT    NOT NULL,
    name_key    TEXT    NOT NULL UNIQUE,
    command     TEXT    NOT NULL,
    description TEXT    NOT NULL DEFAULT '',
    created_at  INTEGER NOT NULL,
    updated_at  INTEGER NOT NULL
);
CREATE TABLE port_forwards (
    id          TEXT    PRIMARY KEY,
    host_id     TEXT    NOT NULL REFERENCES hosts(id) ON DELETE CASCADE,
    name        TEXT    NOT NULL,
    kind        TEXT    NOT NULL CHECK (kind IN ('local', 'remote', 'dynamic')),
    bind_host   TEXT    NOT NULL,
    bind_port   INTEGER NOT NULL CHECK (bind_port BETWEEN 1 AND 65535),
    target_host TEXT    NULL,
    target_port INTEGER NULL CHECK (target_port IS NULL OR target_port BETWEEN 1 AND 65535),
    auto_start  INTEGER NOT NULL DEFAULT 0 CHECK (auto_start IN (0, 1)),
    created_at  INTEGER NOT NULL,
    updated_at  INTEGER NOT NULL,
    CHECK (
        (kind = 'dynamic' AND target_host IS NULL AND target_port IS NULL)
        OR
        (kind IN ('local', 'remote') AND target_host IS NOT NULL AND target_port IS NOT NULL)
    )
);
CREATE INDEX idx_port_forwards_host ON port_forwards(host_id);
CREATE TABLE settings (
    key        TEXT    PRIMARY KEY,
    value      TEXT    NOT NULL,
    updated_at INTEGER NOT NULL
);
)SQL";

        sqlite3* raw = nullptr;
        CHECK(sqlite3_open_v2(legacyPath.c_str(), &raw, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr) ==
              SQLITE_OK);
        auto rawExec = [&](const std::string& sql) {
            char* msg = nullptr;
            int rc = sqlite3_exec(raw, sql.c_str(), nullptr, nullptr, &msg);
            if (rc != SQLITE_OK)
                std::printf("legacy sql failed: %s\n", msg ? msg : "");
            if (msg)
                sqlite3_free(msg);
            return rc == SQLITE_OK;
        };
        auto hexBlob = [](const std::vector<uint8_t>& b) {
            static const char* digits = "0123456789abcdef";
            std::string out = "X'";
            for (uint8_t v : b) {
                out.push_back(digits[v >> 4]);
                out.push_back(digits[v & 15]);
            }
            out.push_back('\'');
            return out;
        };
        auto sqlQuote = [](const std::string& s) {
            std::string out = "'";
            for (char c : s) {
                if (c == '\'')
                    out += "''";
                else
                    out.push_back(c);
            }
            out.push_back('\'');
            return out;
        };

        CHECK(rawExec(legacySchema));
        std::vector<uint8_t> salt(16, 0x5A);
        std::vector<uint8_t> wrappedDek(41, 0x00);
        wrappedDek[0] = 0x01;
        CHECK(rawExec("INSERT INTO vault_meta (id,vault_id,kdf_algorithm,kdf_memory_kib,kdf_iterations,"
                      "kdf_parallelism,kdf_salt,wrapped_dek,keychain_wrapped_dek,keychain_enabled,created_at,"
                      "updated_at) VALUES (1,'11111111-2222-3333-4444-555555555555','argon2id',65536,3,1," +
                      hexBlob(salt) + "," + hexBlob(wrappedDek) + ",NULL,0,1000,1000)"));
        CHECK(rawExec("INSERT INTO groups (id,name,name_key,sort_order,created_at,updated_at) VALUES "
                      "('g1','Production','production',0,1000,1000)"));
        std::vector<uint8_t> privSealed(41, 0x22);
        CHECK(rawExec("INSERT INTO ssh_keys (id,name,key_type,fingerprint_sha256,public_key,has_passphrase,"
                      "private_key_sealed,passphrase_sealed,created_at,updated_at) VALUES "
                      "('k1','prod-key','ssh-ed25519','SHA256:legacy','ssh-ed25519 AAAA',0," +
                      hexBlob(privSealed) + ",NULL,1000,1000)"));

        std::vector<uint8_t> blobA(49), blobB(45);
        for (size_t i = 0; i < blobA.size(); ++i)
            blobA[i] = (uint8_t)(0x10 + i);
        blobA[0] = 0x01;
        for (size_t i = 0; i < blobB.size(); ++i)
            blobB[i] = (uint8_t)(0x80 + i);
        blobB[0] = 0x01;
        const std::string hostCols = "id,label,hostname,port,username,auth_method,key_id,group_id,tags,favorite,"
                                     "notes,password_sealed,natural_key,created_at,updated_at";
        // Three legacy rows share normalized web.example.com:22 (h-old-1 is earliest -> canonical);
        // h-old-3 is a unique host.
        CHECK(rawExec("INSERT INTO hosts (" + hostCols +
                      ") VALUES ('h-old-1','web-old','web.example.com',22,'deploy','password',NULL,NULL," +
                      sqlQuote("[\"web\",\"prod\"]") + ",1," + sqlQuote("first note") + "," + hexBlob(blobA) +
                      ",'web.example.com|22|deploy',100,200)"));
        CHECK(rawExec("INSERT INTO hosts (" + hostCols +
                      ") VALUES ('h-old-2','web-dup','WEB.example.com',22,'root','key','k1','g1'," +
                      sqlQuote("[\"prod\",\"ops\"]") + ",0," + sqlQuote("second note") +
                      ",NULL,'web.example.com|22|root',150,300)"));
        CHECK(rawExec("INSERT INTO hosts (" + hostCols +
                      ") VALUES ('h-old-4','web-third','web.example.com',22,'andrew','agent',NULL,'g1'," +
                      sqlQuote("[\"ops\",\"web\"]") + ",0," + sqlQuote("first note") +
                      ",NULL,'web.example.com|22|andrew',180,250)"));
        CHECK(rawExec("INSERT INTO hosts (" + hostCols +
                      ") VALUES ('h-old-3','db','db.example.com',2222,'admin','password',NULL,'g1'," + sqlQuote("[]") +
                      ",0," + sqlQuote("second note") + "," + hexBlob(blobB) +
                      ",'db.example.com|2222|admin',400,500)"));
        CHECK(rawExec("INSERT INTO port_forwards (id,host_id,name,kind,bind_host,bind_port,target_host,"
                      "target_port,auto_start,created_at,updated_at) VALUES "
                      "('f1','h-old-2','pg','local','127.0.0.1',15432,'db.internal',5432,0,1000,1000)"));
        CHECK(rawExec("INSERT INTO port_forwards (id,host_id,name,kind,bind_host,bind_port,target_host,"
                      "target_port,auto_start,created_at,updated_at) VALUES "
                      "('f2','h-old-3','web','dynamic','127.0.0.1',1080,NULL,NULL,0,1001,1001)"));
        CHECK(rawExec("INSERT INTO known_hosts (id,hostname,port,key_type,public_key,fingerprint_sha256,"
                      "natural_key,added_at) VALUES ('kh1','web.example.com',22,'ssh-ed25519','ssh-ed25519 AAAA',"
                      "'SHA256:kh','web.example.com|22|ssh-ed25519',1000)"));
        CHECK(rawExec("INSERT INTO snippets (id,name,name_key,command,description,created_at,updated_at) VALUES "
                      "('s1','Disk','disk','df -h','',1000,1000)"));
        CHECK(rawExec("INSERT INTO settings (key,value,updated_at) VALUES ('app.settings.v1','{}',1000)"));
        CHECK(rawExec("PRAGMA user_version = 1;"));
        sqlite3_close(raw);
        raw = nullptr;

        cppterm::Vault mv;
        std::string merr;
        CHECK(mv.open(legacyPath, &merr));
        if (!merr.empty())
            std::printf("legacy open err: %s\n", merr.c_str());
        DemoData md;
        CHECK(mv.loadAll(md, &merr));
        CHECK(mv.meta().vault_id == "11111111-2222-3333-4444-555555555555");

        // Verify on-disk migration: user_version bumped to 2 and foreign keys are clean.
        {
            sqlite3* chk = nullptr;
            CHECK(sqlite3_open_v2(legacyPath.c_str(), &chk, SQLITE_OPEN_READWRITE, nullptr) == SQLITE_OK);
            sqlite3_stmt* vs = nullptr;
            int ver = 0;
            if (sqlite3_prepare_v2(chk, "PRAGMA user_version;", -1, &vs, nullptr) == SQLITE_OK) {
                if (sqlite3_step(vs) == SQLITE_ROW)
                    ver = sqlite3_column_int(vs, 0);
                sqlite3_finalize(vs);
                vs = nullptr;
            }
            CHECK(ver == 2);
            int fkRows = 0;
            if (sqlite3_prepare_v2(chk, "PRAGMA foreign_key_check;", -1, &vs, nullptr) == SQLITE_OK) {
                while (sqlite3_step(vs) == SQLITE_ROW)
                    ++fkRows;
                sqlite3_finalize(vs);
                vs = nullptr;
            }
            CHECK(fkRows == 0);
            sqlite3_close(chk);
        }

        CHECK(md.groups.size() == 1 && md.keys.size() == 1 && md.known_hosts.size() == 1 && md.snippets.size() == 1 &&
              md.forwards.size() == 2);
        CHECK(md.hosts.size() == 2);
        const Host* web = md.hostByLabel("web-old");
        CHECK(web != nullptr);
        if (web) {
            CHECK(web->id == "h-old-1" && web->hostname == "web.example.com" && web->port == 22);
            CHECK(web->group_id.has_value() && *web->group_id == "g1");
            CHECK(web->tags == (std::vector<std::string>{"web", "prod", "ops"}));
            CHECK(web->favorite && web->notes == "first note\nsecond note");
            CHECK(web->created_at == 100 && web->updated_at == 300);
            CHECK(web->identities.size() == 3);
            if (web->identities.size() == 3) {
                const HostIdentity& i1 = web->identities[0];
                CHECK(i1.id == "h-old-1" && i1.host_id == "h-old-1" && i1.username == "deploy" &&
                      i1.auth_method == "password" && !i1.key_id.has_value() && i1.is_default &&
                      i1.password_sealed == blobA && i1.created_at == 100 && i1.updated_at == 200);
                const HostIdentity& i2 = web->identities[1];
                CHECK(i2.id == "h-old-2" && i2.host_id == "h-old-1" && i2.username == "root" &&
                      i2.auth_method == "key" && i2.key_id.has_value() && *i2.key_id == "k1" && !i2.is_default &&
                      i2.password_sealed.empty() && i2.created_at == 150 && i2.updated_at == 300);
                const HostIdentity& i3 = web->identities[2];
                CHECK(i3.id == "h-old-4" && i3.host_id == "h-old-1" && i3.username == "andrew" &&
                      i3.auth_method == "agent" && !i3.key_id.has_value() && !i3.is_default &&
                      i3.password_sealed.empty() && i3.created_at == 180 && i3.updated_at == 250);
            }
            CHECK(web->defaultIdentity() != nullptr && web->defaultIdentity()->id == "h-old-1");
        }
        const Host* dbHost = md.hostByLabel("db");
        CHECK(dbHost != nullptr);
        if (dbHost) {
            CHECK(dbHost->id == "h-old-3" && dbHost->hostname == "db.example.com" && dbHost->port == 2222);
            CHECK(dbHost->tags.empty() && !dbHost->favorite && dbHost->notes == "second note");
            CHECK(dbHost->group_id.has_value() && *dbHost->group_id == "g1");
            CHECK(dbHost->identities.size() == 1);
            if (dbHost->identities.size() == 1) {
                const HostIdentity& idn = dbHost->identities[0];
                CHECK(idn.id == "h-old-3" && idn.host_id == "h-old-3" && idn.username == "admin" &&
                      idn.auth_method == "password" && idn.is_default && idn.password_sealed == blobB &&
                      idn.created_at == 400 && idn.updated_at == 500);
            }
        }
        // Forwards referencing a merged duplicate host are remapped to the canonical host.
        bool f1Ok = false, f2Ok = false;
        for (const auto& f : md.forwards) {
            if (f.id == "f1")
                f1Ok = f.host_id == "h-old-1";
            if (f.id == "f2")
                f2Ok = f.host_id == "h-old-3";
        }
        CHECK(f1Ok && f2Ok);

        mv.close();
        std::error_code lec;
        fs::remove(fs::u8path(legacyPath), lec);
        fs::remove(fs::u8path(legacyPath + "-wal"), lec);
        fs::remove(fs::u8path(legacyPath + "-shm"), lec);
        fs::remove(fs::u8path(legacyPath + "-journal"), lec);
    }

    std::printf("\n%s (%d failures)\n", failures == 0 ? "ALL PASSED" : "FAILURES", failures);
    return failures == 0 ? 0 : 1;
}
