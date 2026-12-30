// End-to-end live-mode flow test (headless, no window): real vault + real SSH/SFTP against dev_server.
#include "app/app.h"
#include "app/live.h"
#include "core/json.h"
#include <QApplication>
#include <chrono>
#include <thread>
#include <fstream>
#include <cstdio>
#include <filesystem>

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
#define CHECK_MSG(cond, msg)                                                                           \
    do {                                                                                               \
        if (!(cond)) {                                                                                 \
            std::printf("FAIL %s:%d: %s (%s)\n", __FILE__, __LINE__, #cond, std::string(msg).c_str()); \
            ++failures;                                                                                \
        } else {                                                                                       \
            std::printf("ok   %s\n", #cond);                                                           \
        }                                                                                              \
    } while (0)

static double monoNow() {
    using namespace std::chrono;
    static auto start = steady_clock::now();
    return duration<double>(steady_clock::now() - start).count();
}

struct Harness {
    Gfx gfx;
    App app;
    Ui ui;
    int W = 1280, H = 800;
    float scale = 1.0f;
    Harness() { gfx.init("assets"); }
    void frame() {
        app.tick(monoNow());
        gfx.beginFrame((int)(W * scale), (int)(H * scale), scale);
        Palette pal = app.colors();
        ui.beginFrame(gfx, pal, -10000, -10000);
        app.paint(ui);
        ui.endFrame();
    }
    Rect findHit(const std::string& id) {
        for (auto it = ui.prevHits.rbegin(); it != ui.prevHits.rend(); ++it)
            if (it->id == id)
                return it->rect;
        return Rect(-1, -1, 0, 0);
    }
    bool clickHit(const std::string& id) {
        frame();
        Rect r = findHit(id);
        if (r.w <= 0) {
            std::printf("  ! hit not found: %s\n", id.c_str());
            return false;
        }
        float x = r.cx(), y = r.cy();
        ui.mouseMove(x, y);
        frame();
        ui.mouseMove(x, y);
        ui.mouseDown(x, y);
        std::string clicked;
        ui.mouseUp(x, y, clicked);
        if (!clicked.empty())
            app.dispatch(clicked);
        frame();
        return true;
    }
    void clickAt(float x, float y) {
        frame();
        ui.mouseMove(x, y);
        frame();
        ui.mouseMove(x, y);
        ui.mouseDown(x, y);
        std::string clicked;
        ui.mouseUp(x, y, clicked);
        if (!clicked.empty())
            app.dispatch(clicked);
        frame();
    }
    void typeInto(const std::string& id, const std::string& text, bool replace = false) {
        clickHit(id);
        if (ui.focus != id) {
            std::printf("  ! focus is '%s', expected '%s'\n", ui.focus.c_str(), id.c_str());
        }
        if (replace)
            while (ui.backspaceFocused()) {
            }
        // type in small chunks so the input binding remains valid
        for (char c : text) {
            std::string s(1, c);
            ui.insertFocused(s);
        }
    }
    bool waitFor(std::function<bool()> pred, double timeoutSec) {
        double t0 = monoNow();
        while (monoNow() - t0 < timeoutSec) {
            frame();
            app.tick(monoNow());
            frame();
            if (pred())
                return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(40));
        }
        return pred();
    }
};

int main(int argc, char** argv) {
    QApplication qapp(argc, argv);
    const auto liveTempU8 = (fs::temp_directory_path() / "cppterm_live_test").u8string();
    std::string dir(reinterpret_cast<const char*>(liveTempU8.data()), liveTempU8.size());
    qputenv("CPPTERM_DATA_DIR", QByteArray(dir.c_str(), (int)dir.size()));
    std::error_code ec;
    fs::remove_all(fs::u8path(dir), ec);
    fs::create_directories(fs::u8path(dir), ec);
    {
        Harness h;
        h.app.liveBoot();
        CHECK(h.app.live && h.app.mode == AppMode::Onboarding);
        h.frame();
        // 1. Create vault through the onboarding UI.
        h.clickHit("onboarding-remember");
        std::string master = "change-me-12345";
        h.typeInto("onboarding-password", master);
        h.typeInto("onboarding-confirm", master);
        CHECK(h.clickHit("onboarding-submit"));
        CHECK_MSG(h.app.mode == AppMode::Unlocked, "expected Unlocked after onboarding");
        CHECK(cppterm::Vault::exists(h.app.backend->paths.vaultDb));
        CHECK(h.app.tabs.empty());
        CHECK(h.app.data.hosts.empty());

        // 2. Create host via host editor.
        h.clickHit("empty-add-host");
        CHECK(h.app.overlay == Overlay::HostEditor);
        h.typeInto("host-editor:label", "local-dev");
        h.typeInto("host-editor:hostname", "127.0.0.1");
        h.typeInto("host-editor:port", "2222", true);
        h.typeInto("host-editor:username", "dev");
        h.typeInto("host-editor:password", "devpass");
        CHECK(h.clickHit("host-editor:save"));
        CHECK_MSG(h.app.overlay == Overlay::None, "host editor should close after save");
        CHECK_MSG(h.app.data.hosts.size() == 1, "expected 1 host after save");
        std::string hostId = h.app.data.hosts.empty() ? "" : h.app.data.hosts[0].id;
        CHECK(!hostId.empty());
        std::string devIdentityId;
        if (!h.app.data.hosts.empty()) {
            const HostIdentity* ident = h.app.data.hosts[0].defaultIdentity();
            CHECK_MSG(ident != nullptr, "expected default identity on saved host");
            if (ident) {
                devIdentityId = ident->id;
                CHECK(ident->username == "dev");
                CHECK(ident->is_default);
            }
        }
        {
            DemoData loaded;
            std::string err;
            CHECK(h.app.backend->vault.loadAll(loaded, &err));
            CHECK(loaded.hosts.size() == 1);
            if (!loaded.hosts.empty()) {
                const HostIdentity* ident = loaded.hosts[0].defaultIdentity();
                CHECK_MSG(ident != nullptr, "expected default identity after reload");
                if (ident) {
                    devIdentityId = ident->id;
                    CHECK(ident->username == "dev");
                    CHECK(ident->auth_method == "password");
                    CHECK(ident->is_default);
                    std::string pw;
                    CHECK(h.app.backend->vault.openSecretString("hosts", ident->id, "password", ident->password_sealed,
                                                                pw));
                    CHECK(pw == "devpass");
                }
            }
        }

        // 3. Generate key in keychain.
        h.app.dispatch("tool-keys");
        h.frame();
        CHECK(h.app.overlay == Overlay::Keychain);
        CHECK(h.clickHit("key-form:generate"));
        h.typeInto("keychain:name", "test-key");
        CHECK(h.clickHit("keychain:submit-form"));
        CHECK_MSG(h.app.data.keys.size() == 1, "expected 1 generated key");
        if (!h.app.data.keys.empty()) {
            CHECK(h.app.data.keys[0].public_key.rfind("ssh-ed25519 ", 0) == 0);
            CHECK(h.app.data.keys[0].fingerprint_sha256.rfind("SHA256:", 0) == 0);
            // Check generated private key is usable by libssh2: reload and decrypt.
            DemoData loaded;
            h.app.backend->vault.loadAll(loaded);
            std::string armor;
            CHECK(h.app.backend->vault.openSecretString("ssh_keys", loaded.keys[0].id, "private_key",
                                                        loaded.keys[0].private_key_sealed, armor));
            CHECK(armor.rfind("-----BEGIN OPENSSH PRIVATE KEY-----", 0) == 0);
        }
        h.clickHit("overlay:close");
        CHECK(h.app.overlay == Overlay::None);

        // 3b. Import an OpenSSH private key file (a fresh key pair) through the keychain import form.
        {
            SshKey importSource;
            std::string importArmor;
            CHECK_MSG(
                cppterm::generateEd25519OpenSshKey("import-source", "import-source@test", importSource, importArmor),
                "expected generated import armor");
            std::string importPath = dir + "/imported_key";
            {
                std::ofstream f(fs::u8path(importPath), std::ios::binary | std::ios::trunc);
                f.write(importArmor.data(), (std::streamsize)importArmor.size());
                f.close();
            }
            h.app.dispatch("tool-keys");
            h.frame();
            CHECK(h.app.overlay == Overlay::Keychain);
            CHECK(h.clickHit("key-form:import"));
            h.app.keychain.importPath = importPath;
            h.app.dispatch("key-form:pick-file");
            h.frame();
            CHECK_MSG(h.app.keychain.importFingerprint == importSource.fingerprint_sha256,
                      "expected picked key fingerprint to match the import source key");
            CHECK(h.app.keychain.importKeyType == "ssh-ed25519");
            CHECK(!h.app.keychain.importEncrypted);
            h.typeInto("keychain:name", "imported-key", true);
            // The import form with preview is taller than the detail viewport; scroll the actions into view.
            h.ui.scrollOffsets["keychain-detail"] = 200.0f;
            h.frame();
            CHECK(h.clickHit("keychain:submit-form"));
            CHECK_MSG(h.app.data.keys.size() == 2, "expected imported key added to vault");
            std::string importedKeyId = h.app.keychain.selected.value_or("");
            const SshKey* imported = nullptr;
            for (const auto& k : h.app.data.keys)
                if (k.id == importedKeyId)
                    imported = &k;
            CHECK_MSG(imported != nullptr, "expected imported key selected after save");
            if (imported) {
                CHECK(imported->fingerprint_sha256 == importSource.fingerprint_sha256);
                CHECK(imported->key_type == "ssh-ed25519");
                CHECK(!imported->has_passphrase);
                DemoData loaded;
                h.app.backend->vault.loadAll(loaded);
                const SshKey* stored = nullptr;
                for (const auto& k : loaded.keys)
                    if (k.id == importedKeyId)
                        stored = &k;
                CHECK(stored != nullptr);
                if (stored) {
                    std::string armor;
                    CHECK(h.app.backend->vault.openSecretString("ssh_keys", stored->id, "private_key",
                                                                stored->private_key_sealed, armor));
                    CHECK(armor == importArmor);
                }
            }
            // Duplicate fingerprint is rejected.
            CHECK(h.clickHit("key-form:import"));
            h.app.keychain.importPath = importPath;
            h.app.dispatch("key-form:pick-file");
            h.frame();
            h.typeInto("keychain:name", "dup-key", true);
            h.ui.scrollOffsets["keychain-detail"] = 200.0f;
            h.frame();
            CHECK(h.clickHit("keychain:submit-form"));
            CHECK_MSG(!h.app.keychain.actionError.empty(), "expected duplicate key import rejected");
            CHECK_MSG(h.app.data.keys.size() == 2, "expected duplicate import not to add a key");
            h.clickHit("overlay:close");
            CHECK(h.app.overlay == Overlay::None);
        }

        // 4. Snippet save via UI handler -> persisted by live diff.
        h.app.dispatch("tool-snippets");
        h.frame();
        h.app.snippet.name = "Say hello";
        h.app.snippet.command = "echo hello-from-snippet";
        h.app.snippet.description = "test snippet";
        h.frame();
        h.clickHit("snippet:save");
        CHECK_MSG(h.app.data.snippets.size() == 1, "expected 1 snippet after save");
        h.clickHit("overlay:close");
        {
            DemoData loaded;
            h.app.backend->vault.loadAll(loaded);
            CHECK(loaded.snippets.size() == 1 && loaded.snippets[0].name == "Say hello");
        }

        // 5. Settings persistence (theme Light).
        h.app.dispatch("tool-settings");
        h.frame();
        CHECK(h.clickHit("settings-theme:1"));
        h.clickHit("overlay:close");
        {
            const QJsonObject sj = h.app.backend->vault.loadSettingsJson();
            CHECK(cppterm::json::strOr(sj, "theme") == "light");
        }
        h.frame();
        CHECK(!h.app.resolvedDark());

        // 5b. Settings -> Updates toggles persist immediately; updater stays offline in tests.
        h.app.dispatch("tool-settings");
        h.frame();
        h.ui.scrollOffsets["settings-scroll"] = 10000.0f;
        h.frame();
        CHECK(h.clickHit("settings-check-updates"));
        CHECK(h.app.updater.phase == "Idle");
        h.clickHit("overlay:close");
        CHECK(!cppterm::json::boolOr(h.app.backend->vault.loadSettingsJson(), "check_updates_on_startup", true));
        h.app.dispatch("tool-settings");
        h.frame();
        CHECK(h.clickHit("settings-check-updates"));
        h.clickHit("overlay:close");
        CHECK(cppterm::json::boolOr(h.app.backend->vault.loadSettingsJson(), "check_updates_on_startup", false));

        // 6. Connect to local-dev (dev_server on 127.0.0.1:2222).
        CHECK(h.clickHit("host-row:" + hostId));
        CHECK(h.app.tabs.size() == 1);
        bool gotPrompt = h.waitFor([&]() { return h.app.overlay == Overlay::HostKey; }, 10.0);
        CHECK_MSG(gotPrompt, "expected TOFU host-key prompt for unknown dev_server key");
        if (gotPrompt) {
            CHECK(!h.app.hostKey.fingerprint.empty());
            CHECK(h.app.hostKey.fingerprint.rfind("SHA256:", 0) == 0);
            std::printf("  presented fingerprint: %s\n", h.app.hostKey.fingerprint.c_str());
            CHECK(h.clickHit("hostkey:trust"));
        }
        bool connected = h.waitFor(
            [&]() {
                return !h.app.tabs.empty() && h.app.tabs[0].status == ConnStatus::Connected &&
                       h.app.backend->paneForTab(h.app.tabs[0].id);
            },
            10.0);
        CHECK_MSG(connected, "expected live SSH pane Connected");
        int tabId = h.app.tabs.empty() ? -1 : h.app.tabs[0].id;
        if (connected) {
            // known host persisted
            DemoData loaded;
            h.app.backend->vault.loadAll(loaded);
            CHECK(loaded.known_hosts.size() == 1);
            // Same user on the same host reuses the existing tab.
            CHECK(h.clickHit("host-row:" + hostId));
            CHECK_MSG(h.app.tabs.size() == 1, "clicking host-row should reuse the existing tab");
            CHECK_MSG(h.app.activeTab && *h.app.activeTab == tabId, "reused tab should stay active");
            // Add a second user to the same host through the host editor.
            CHECK(h.clickHit("host-edit:" + hostId));
            CHECK_MSG(h.app.overlay == Overlay::HostEditor, "expected host editor for host edit");
            CHECK(h.clickHit("host-editor:identity-add"));
            h.typeInto("host-editor:username", "dev2");
            h.typeInto("host-editor:password", "devpass");
            CHECK(h.clickHit("host-editor:save"));
            CHECK_MSG(h.app.overlay == Overlay::None, "host editor should close after saving second user");
            CHECK_MSG(h.app.data.hosts.size() == 1, "adding a user must not create another host");
            CHECK_MSG(h.app.data.hosts.size() == 1 && h.app.data.hosts[0].identities.size() == 2,
                      "expected 2 identities on the host");
            const HostIdentity* dev2Ident =
                h.app.data.hosts.empty() ? nullptr : h.app.data.hosts[0].identityByUsername("dev2");
            CHECK_MSG(dev2Ident != nullptr, "expected dev2 identity saved");
            const HostIdentity* devDef = h.app.data.hosts.empty() ? nullptr : h.app.data.hosts[0].defaultIdentity();
            CHECK_MSG(devDef && devDef->username == "dev" && devDef->id == devIdentityId,
                      "default identity should stay dev");
            if (dev2Ident) {
                std::string dev2Id = dev2Ident->id;
                DemoData loaded2;
                h.app.backend->vault.loadAll(loaded2);
                if (!loaded2.hosts.empty()) {
                    const HostIdentity* storedDev = loaded2.hosts[0].identityById(devIdentityId);
                    const HostIdentity* storedDev2 = loaded2.hosts[0].identityByUsername("dev2");
                    CHECK(storedDev != nullptr && storedDev2 != nullptr);
                    std::string pw1, pw2;
                    if (storedDev) {
                        CHECK(h.app.backend->vault.openSecretString("hosts", storedDev->id, "password",
                                                                    storedDev->password_sealed, pw1));
                        CHECK(pw1 == "devpass");
                    }
                    if (storedDev2) {
                        CHECK(h.app.backend->vault.openSecretString("hosts", storedDev2->id, "password",
                                                                    storedDev2->password_sealed, pw2));
                        CHECK(pw2 == "devpass");
                    }
                }
                h.app.dispatch("host-identity:" + hostId + ":" + dev2Id);
                h.frame();
                CHECK_MSG(h.app.tabs.size() == 2, "second identity should open a second tab");
                int dev2TabId = -1;
                for (auto& t : h.app.tabs)
                    if (t.profile.identity_id && *t.profile.identity_id == dev2Id) {
                        dev2TabId = t.id;
                        CHECK(t.profile.username == "dev2");
                        CHECK(t.profile.host_id && *t.profile.host_id == hostId);
                    }
                CHECK_MSG(dev2TabId >= 0, "expected tab bound to dev2 identity");
                CHECK_MSG(h.app.activeTab && dev2TabId >= 0 && *h.app.activeTab == dev2TabId,
                          "new identity tab should be active");
                // dev_server may reject dev2; let the attempt settle without requiring Connected.
                h.waitFor(
                    [&]() {
                        for (auto& t : h.app.tabs)
                            if (t.profile.identity_id && *t.profile.identity_id == dev2Id)
                                return t.status == ConnStatus::Connected || t.status == ConnStatus::Failed;
                        return true;
                    },
                    5.0);
                // Clicking the host row reuses the default dev tab and keeps both tabs.
                CHECK(h.clickHit("host-row:" + hostId));
                CHECK_MSG(h.app.tabs.size() == 2, "switching to default user must keep both tabs");
                CHECK_MSG(h.app.activeTab && *h.app.activeTab == tabId,
                          "host-row should activate the default identity tab again");
                if (dev2TabId >= 0) {
                    h.app.closeTab(dev2TabId, true);
                    h.frame();
                }
                CHECK_MSG(h.app.tabs.size() == 1 && h.app.tabs[0].id == tabId,
                          "expected only the dev tab after closing dev2 tab");
            }
            // 7. Type a command in the live shell and verify echoed output.
            h.frame();
            h.clickHit("terminal:" + std::to_string(tabId));
            std::string cmd = "echo hello-from-cpp";
            for (char c : cmd)
                h.app.onText(std::string(1, c));
            h.app.onKey(Qt::Key_Return, false, false, false);
            bool echoed = h.waitFor(
                [&]() {
                    auto snap = h.app.backend->snapshotForTab(tabId);
                    std::string all;
                    for (auto& line : snap.lines) {
                        for (auto& sp : line)
                            all += sp.text;
                        all.push_back('\n');
                    }
                    return all.find("hello-from-cpp") != std::string::npos &&
                           all.find("echo hello-from-cpp") != std::string::npos;
                },
                8.0);
            CHECK_MSG(echoed, "expected shell echo output in terminal snapshot");
            // Resize window and make sure pane grid is resized.
            h.W = 1400;
            h.H = 900;
            h.frame();
            CHECK(h.app.backend->paneForTab(tabId)->cols != 120 || h.app.backend->paneForTab(tabId)->rows != 34);
            // 8. Open SFTP docked panel and verify real directory listing.
            h.app.dispatch("files-action");
            h.frame();
            h.frame();
            if (!h.app.filesDock) {
                std::printf("  filesDock not open; sftp.err=[%s] toasts:", h.app.sftp.error.c_str());
                for (auto& tt : h.app.toasts)
                    std::printf(" [%s]", tt.text.c_str());
                std::printf("\n");
            }
            CHECK_MSG(h.app.filesDock, "expected Files dock open");
            CHECK_MSG(h.app.sftp.connected && h.app.sftp.localEntries() && h.app.sftp.remoteEntries(),
                      "expected live SFTP with local and remote listings");
            if (h.app.sftp.remoteEntries())
                std::printf("  remote entries: %zu\n", h.app.sftp.remoteEntries()->size());
            // Upload a local file to remote SFTP root/home.
            std::string upDir = dir + "/upload", downDir = dir + "/download";
            fs::create_directories(fs::u8path(upDir), ec);
            fs::create_directories(fs::u8path(downDir), ec);
            {
                std::ofstream f(fs::u8path(upDir + "/hello.txt"), std::ios::binary);
                f << "hello sftp from cpp\n";
            }
            auto segsOf = [](const std::string& abs) {
                std::vector<std::string> out;
                std::string s = abs;
                if (s.size() >= 2 && s[1] == ':')
                    s = s.substr(2);
                std::string cur;
                for (char c : s) {
                    if (c == '\\' || c == '/') {
                        if (!cur.empty()) {
                            out.push_back(cur);
                            cur.clear();
                        }
                    } else
                        cur.push_back(c);
                }
                if (!cur.empty())
                    out.push_back(cur);
                return out;
            };
            h.app.sftp.localPath = segsOf(upDir);
            h.app.sftp.localSel.reset();
            h.app.sftp.remoteSel.reset();
            h.app.dispatch("sftp:refresh");
            h.frame();
            CHECK(h.app.sftp.localEntries() && h.app.sftp.localEntries()->size() == 1);
            h.app.sftp.localSel = "hello.txt";
            h.frame();
            h.app.dispatch("sftp:upload");
            h.frame();
            bool uploadDone = h.waitFor(
                [&]() {
                    for (auto& tr : h.app.sftp.transfers)
                        if (tr.name == "hello.txt" && tr.dir == TransferDir::Upload &&
                            tr.status == TransferStatus::Done)
                            return true;
                    return false;
                },
                10.0);
            CHECK_MSG(uploadDone, "expected hello.txt upload transfer Done");
            bool uploaded = false;
            if (h.app.sftp.remoteEntries())
                for (auto& e : *h.app.sftp.remoteEntries())
                    if (e.name == "hello.txt")
                        uploaded = true;
            CHECK_MSG(uploaded, "expected hello.txt uploaded to remote SFTP directory");
            CHECK(!h.app.sftp.transfers.empty() && h.app.sftp.transfers.back().status == TransferStatus::Done);
            // Download it back into a different local folder.
            h.app.sftp.localPath = segsOf(downDir);
            h.app.sftp.localSel.reset();
            h.app.sftp.remoteSel = "hello.txt";
            h.app.dispatch("sftp:refresh");
            h.app.sftp.remoteSel = "hello.txt";
            h.frame();
            h.app.dispatch("sftp:download");
            h.frame();
            bool downloadDone = h.waitFor(
                [&]() {
                    bool done = false;
                    for (auto& tr : h.app.sftp.transfers)
                        if (tr.name == "hello.txt" && tr.dir == TransferDir::Download &&
                            tr.status == TransferStatus::Done)
                            done = true;
                    return done && fs::exists(fs::u8path(downDir + "/hello.txt"));
                },
                10.0);
            CHECK_MSG(downloadDone, "expected hello.txt download transfer Done");
            std::ifstream dl(fs::u8path(downDir + "/hello.txt"), std::ios::binary);
            std::string got((std::istreambuf_iterator<char>(dl)), std::istreambuf_iterator<char>());
            CHECK_MSG(got == "hello sftp from cpp\n", "downloaded file content mismatch");
            bool dlListed = false;
            if (h.app.sftp.localEntries())
                for (auto& e : *h.app.sftp.localEntries())
                    if (e.name == "hello.txt")
                        dlListed = true;
            CHECK_MSG(dlListed, "expected hello.txt in local listing after download");
            CHECK_MSG(!h.app.sftp.transfers.empty() && h.app.sftp.transfers.back().name == "hello.txt" &&
                          h.app.sftp.transfers.back().dir == TransferDir::Download &&
                          h.app.sftp.transfers.back().status == TransferStatus::Done,
                      "expected download transfer Done");
            // External OS drop: upload a file from outside the Local pane's current directory.
            std::string dropSrc = dir + "/dropped.txt";
            {
                std::ofstream f(fs::u8path(dropSrc), std::ios::binary);
                f << "dropped from explorer\n";
            }
            h.frame();
            Rect remotePane = h.app.sftpPaneArea[(int)Side::Remote];
            CHECK_MSG(h.app.sftpPaneAreaValid[(int)Side::Remote] && remotePane.w > 0.0f,
                      "expected live Remote pane geometry for external drop");
            float dropX = remotePane.cx(), dropY = remotePane.cy();
            for (const auto& row : h.app.sftpRows[(int)Side::Remote])
                if (row.folder && row.rect.contains(dropX, dropY))
                    dropY = remotePane.y + 10.0f;  // header strip: never a folder row
            const double dropStart = monoNow();
            CHECK_MSG(h.app.updateExternalSftpDrop(dropX, dropY), "expected external drop hover over live Remote pane");
            CHECK(h.app.sftp.externalDrag.active && h.app.sftp.externalDrag.targetValid);
            CHECK_MSG(h.app.dropExternalSftpFiles(dropX, dropY, {dropSrc}),
                      "expected live external file drop accepted");
            const double dropElapsed = monoNow() - dropStart;
            CHECK_MSG(dropElapsed < 0.5, "expected external drop queueing to return without blocking");
            bool dropQueuedActive = false;
            for (auto& tr : h.app.sftp.transfers)
                if (tr.name == "dropped.txt" && tr.dir == TransferDir::Upload && tr.status == TransferStatus::Active)
                    dropQueuedActive = true;
            CHECK_MSG(dropQueuedActive, "expected dropped.txt transfer row queued as Active immediately");
            bool dropDone = h.waitFor(
                [&]() {
                    bool trDone = false;
                    for (auto& tr : h.app.sftp.transfers)
                        if (tr.name == "dropped.txt" && tr.dir == TransferDir::Upload &&
                            tr.status == TransferStatus::Done)
                            trDone = true;
                    bool listed = false;
                    if (h.app.sftp.remoteEntries())
                        for (auto& e : *h.app.sftp.remoteEntries())
                            if (e.name == "dropped.txt")
                                listed = true;
                    return trDone && listed;
                },
                10.0);
            CHECK_MSG(dropDone, "expected dropped.txt upload Done and listed remotely");
            CHECK_MSG(!h.app.sftp.transfers.empty() && h.app.sftp.transfers.back().name == "dropped.txt" &&
                          h.app.sftp.transfers.back().status == TransferStatus::Done,
                      "expected dropped.txt transfer Done");
            // Cancel a queued upload before completion: the row stays Cancelled and gets no completion toast.
            h.frame();
            CHECK(h.app.updateExternalSftpDrop(dropX, dropY));
            CHECK_MSG(h.app.dropExternalSftpFiles(dropX, dropY, {dropSrc}), "expected second external drop accepted");
            int cancelId = -1;
            for (auto& tr : h.app.sftp.transfers)
                if (tr.name == "dropped.txt" && tr.status == TransferStatus::Active)
                    cancelId = tr.id;
            CHECK_MSG(cancelId >= 0, "expected active transfer row to cancel");
            if (cancelId >= 0) {
                h.app.dispatch("sftp:cancel:" + std::to_string(cancelId));
                bool rowCancelled = false;
                for (auto& tr : h.app.sftp.transfers)
                    if (tr.id == cancelId && tr.status == TransferStatus::Cancelled)
                        rowCancelled = true;
                CHECK_MSG(rowCancelled, "expected sftp:cancel to mark the transfer Cancelled");
                bool flagCleared = h.waitFor(
                    [&]() {
                        return h.app.backend->sftpTransferCancels.find(cancelId) ==
                               h.app.backend->sftpTransferCancels.end();
                    },
                    10.0);
                CHECK_MSG(flagCleared, "expected cancel flag cleared after worker completion");
                bool stillCancelled = false;
                for (auto& tr : h.app.sftp.transfers)
                    if (tr.id == cancelId && tr.status == TransferStatus::Cancelled)
                        stillCancelled = true;
                CHECK_MSG(stillCancelled, "expected cancelled row not overwritten by worker completion");
                CHECK_MSG(!h.app.toasts.empty() &&
                              h.app.toasts.back().text.find("Transfer cancelled") != std::string::npos,
                          "expected cancelled upload to add no completion toast");
            }
            // screenshot of live dock at 1400x900
            h.app.dispatch("files-action");
            h.frame();  // close dock
            h.W = 1280;
            h.H = 800;
        }

        // 8b. Quick connect adds a new user identity to the existing host instead of a duplicate host.
        {
            size_t beforeIdents = h.app.data.hosts.empty() ? 0 : h.app.data.hosts[0].identities.size();
            h.app.dispatch("quick-connect:ops@127.0.0.1:2222");
            h.frame();
            CHECK_MSG(h.app.data.hosts.size() == 1, "quick connect must not create a duplicate host");
            CHECK_MSG(!h.app.data.hosts.empty() && h.app.data.hosts[0].identities.size() == beforeIdents + 1,
                      "quick connect should add a new identity to the existing host");
            if (connected)
                CHECK_MSG(h.app.data.hosts.size() == 1 && h.app.data.hosts[0].identities.size() == 3,
                          "expected 3 identities after quick connect added ops");
            CHECK_MSG(h.app.overlay == Overlay::HostEditor,
                      "quick connect should open the host editor for the new user");
            if (h.app.overlay == Overlay::HostEditor && !h.app.hostForm.identities.empty()) {
                int sel = h.app.hostForm.selectedIdentity;
                CHECK(sel >= 0 && sel < (int)h.app.hostForm.identities.size());
                if (sel >= 0 && sel < (int)h.app.hostForm.identities.size())
                    CHECK(h.app.hostForm.identities[(size_t)sel].username == "ops");
            }
            h.app.dispatch("overlay:close");
            h.frame();
            CHECK(h.app.overlay == Overlay::None);
        }

        // 9. Real local forwarding rule start/stop (auto-created in vault via UI command, then started).
        {
            h.app.dispatch("tool-forwards");
            h.frame();
            h.frame();
            // create rule programmatically through app state and persist via demo cmd: use new-rule flow
            h.clickHit("fwd:new");
            h.typeInto("fwd:name", "DevServer Echo");
            h.typeInto("fwd:bind-port", "39091", true);
            h.typeInto("fwd:target-host", "127.0.0.1");
            h.typeInto("fwd:target-port", "2222", true);
            // choose the local-dev host (find id containing index of local-dev)
            int hi = h.app.hostIndex(hostId);
            h.clickHit("fwd:host:" + std::to_string(hi));
            h.clickHit("fwd:save");
            CHECK_MSG(h.app.data.forwards.size() == 1, "expected forward rule saved");
            std::string fid = h.app.data.forwards.empty() ? "" : h.app.data.forwards[0].id;
            h.clickHit("fwd:start:" + fid);
            CHECK_MSG(h.app.fwdRunning.count(fid) == 1, "expected forward marked running");
            CHECK_MSG(h.app.backend->forwarders.count(fid) == 1 && h.app.backend->forwarders[fid]->running(),
                      "expected real LocalForwarder running");
            h.clickHit("fwd:stop:" + fid);
            h.clickHit("overlay:close");
        }

        // 10. Real encrypted export via UI command.
        h.app.dispatch("tool-transfer");
        h.frame();
        h.app.ie.exportPlain = false;
        h.app.ie.exportPw = "correct-horse-battery";
        h.app.ie.exportPw2 = "correct-horse-battery";
        h.app.ie.exportName = "cppterm-flow-test.rustyterm";
        h.frame();
        h.clickHit("ie:export-submit");
        CHECK_MSG(!h.app.ie.exportDone && h.app.ie.exportErrors.name == "Export files end in .cppterm.",
                  "expected legacy .rustyterm export name rejected");
        h.app.ie.exportName = "cppterm-flow-test.cppterm";
        h.frame();
        h.clickHit("ie:export-submit");
        CHECK_MSG(h.app.ie.exportDone && !h.app.ie.exportPath.empty() && fs::exists(fs::u8path(h.app.ie.exportPath)),
                  "expected encrypted export file");
        if (!h.app.ie.exportPath.empty() && fs::exists(fs::u8path(h.app.ie.exportPath))) {
            std::ifstream f(h.app.ie.exportPath, std::ios::binary);
            std::string txt((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
            const QJsonDocument envDoc = cppterm::json::parse(txt);
            CHECK(envDoc.isObject());
            const QJsonObject env = envDoc.object();
            CHECK(cppterm::json::strOr(env, "format") == "rustyterm-export" &&
                  cppterm::json::intOr(env, "version") == 1 && cppterm::json::boolOr(env, "encrypted"));
            auto decodeB64 = [](const std::string& text, std::vector<uint8_t>& out) {
                const QByteArray raw = QByteArray::fromRawData(text.data(), static_cast<qsizetype>(text.size()));
                const auto decoded = QByteArray::fromBase64Encoding(raw, QByteArray::Base64Encoding |
                                                                             QByteArray::AbortOnBase64DecodingErrors);
                if (!decoded)
                    return false;
                out.assign(decoded.decoded.begin(), decoded.decoded.end());
                return true;
            };
            std::vector<uint8_t> salt, nonce, ct;
            const std::string saltB64 = cppterm::json::strOr(env.value("kdf").toObject(), "salt");
            const std::string nonceB64 = cppterm::json::strOr(env, "nonce");
            CHECK(decodeB64(saltB64, salt) && salt.size() == 16);
            CHECK(decodeB64(nonceB64, nonce) && nonce.size() == 24);
            CHECK(decodeB64(cppterm::json::strOr(env, "ciphertext"), ct) && ct.size() > 16);
            uint8_t key[32];
            CHECK(cppterm::deriveKeyArgon2id("correct-horse-battery", salt.data(), salt.size(), 65536, 3, 1, key));
            std::string aad = "rustyterm-export|1|argon2id|65536|3|1|" + saltB64 + "|xchacha20poly1305|" + nonceB64;
            std::vector<uint8_t> pt;
            CHECK(cppterm::aeadDecrypt(key, nonce.data(), aad, ct.data(), ct.size(), pt));
            const QJsonDocument payloadDoc = cppterm::json::parse(std::string(pt.begin(), pt.end()));
            CHECK(payloadDoc.isObject());
            const QJsonArray hosts = payloadDoc.object().value("hosts").toArray();
            CHECK(hosts.size() == 1);
            if (!hosts.isEmpty()) {
                const QJsonObject host = hosts.at(0).toObject();
                CHECK(cppterm::json::strOr(host, "label") == "local-dev");
                CHECK(cppterm::json::strOr(host, "username") == "dev");
                CHECK(cppterm::json::strOr(host, "password") == "devpass");
                const QJsonArray idents = host.value("identities").toArray();
                CHECK_MSG(idents.size() >= 1, "expected identities array in export");
                bool foundDev = false;
                for (const QJsonValue& iv : idents) {
                    const QJsonObject io = iv.toObject();
                    if (cppterm::json::strOr(io, "username") == "dev") {
                        foundDev = true;
                        CHECK(cppterm::json::boolOr(io, "is_default", false));
                        CHECK(cppterm::json::strOr(io, "auth_method") == "password");
                        CHECK(cppterm::json::strOr(io, "password") == "devpass");
                    }
                }
                CHECK_MSG(foundDev, "expected dev identity in export identities array");
            }
            std::error_code ec2;
            fs::remove(fs::u8path(h.app.ie.exportPath), ec2);
        }
        h.clickHit("overlay:close");

        // 11. Lock and unlock; workspace restores disconnected; reconnect works without TOFU.
        h.app.dispatch("lock-vault");
        h.frame();
        CHECK(h.app.mode == AppMode::Locked);
        CHECK(!h.app.backend->vault.isUnlocked());
        CHECK(h.app.tabs.empty());
        h.typeInto("locked-password", master);
        h.clickHit("locked-unlock");
        CHECK_MSG(h.app.mode == AppMode::Unlocked, "expected unlock with master password");
        CHECK_MSG(h.app.tabs.size() == 1, "expected workspace tab restored");
        if (!h.app.tabs.empty()) {
            CHECK(h.app.tabs[0].status == ConnStatus::Disconnected);
            CHECK_MSG(h.app.tabs[0].profile.username == "dev", "restored tab should use dev identity");
            CHECK_MSG(h.app.tabs[0].profile.identity_id && *h.app.tabs[0].profile.identity_id == devIdentityId,
                      "restored tab should keep the dev identity id");
            int rid = h.app.tabs[0].id;
            h.clickHit("live-reconnect:" + std::to_string(rid));
            bool reconnected =
                h.waitFor([&]() { return !h.app.tabs.empty() && h.app.tabs[0].status == ConnStatus::Connected; }, 10.0);
            CHECK_MSG(reconnected, "expected reconnect using saved known host (no TOFU)");
        }
        CHECK(h.app.data.hosts.size() == 1 && h.app.data.keys.size() == 2 && h.app.data.snippets.size() == 1 &&
              h.app.data.forwards.size() == 1);
        CHECK(cppterm::json::strOr(h.app.backend->vault.loadSettingsJson(), "theme") == "light");

        // 11b. Settings -> Remember this device toggles the stored device key without the password.
        CHECK(!h.app.canUnlockWithDevice());
        h.app.openSettings();
        h.frame();
        CHECK(h.app.overlay == Overlay::Settings);
        h.app.dispatch("settings-remember-device");
        CHECK(h.app.canUnlockWithDevice());
        CHECK(h.app.backend->vault.meta().keychain_enabled);
        h.app.dispatch("settings-remember-device");
        CHECK(!h.app.canUnlockWithDevice());
        CHECK(!h.app.backend->vault.meta().keychain_enabled);
        h.app.closeOverlay();
        h.frame();

        // 12. Idle auto-lock: Always never locks; 30 min locks only after inactivity.
        h.app.settings.autoLockMin = 0;
        h.app.lastActivityAt = h.app.now;
        h.app.tick(h.app.now + 24.0 * 3600.0);
        CHECK_MSG(h.app.mode == AppMode::Unlocked, "Always must not auto-lock");
        h.app.settings.autoLockMin = 30;
        h.app.lastActivityAt = h.app.now;
        h.app.tick(h.app.now + 29.0 * 60.0);
        CHECK_MSG(h.app.mode == AppMode::Unlocked, "must not auto-lock before the idle timeout");
        h.app.tick(h.app.now + 2.0 * 60.0);
        CHECK_MSG(h.app.mode == AppMode::Locked, "expected auto-lock after 30 minutes idle");
        CHECK(!h.app.backend->vault.isUnlocked());

        // Cleanup: explicit lock (no keychain) and close.
        h.app.dispatch("lock-vault");
        h.frame();
        h.app.backend.reset();
    }
    std::error_code ec2;
    fs::remove_all(fs::u8path(dir), ec2);
    std::printf("\n%s (%d failures)\n", failures == 0 ? "ALL PASSED" : "FAILURES", failures);
    return failures == 0 ? 0 : 1;
}
