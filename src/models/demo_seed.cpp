#include "models/model.h"

namespace {
const int64_t T_NOV_18 = 1794960000000LL;
const int64_t T_DEC_02 = 1796169600000LL;
const int64_t T_DEC_08 = 1796688000000LL;
const int64_t T_DEC_14 = 1797206400000LL;
const int64_t T_DEC_20 = 1797724800000LL;
const int64_t T_DEC_23 = 1797984000000LL;
}  // namespace

DemoData DemoData::seed() {
    DemoData d;
    auto group = [&](const std::string& id, const std::string& name, int order, int64_t t) {
        d.groups.push_back(Group{id, name, order, t, t});
    };
    group("g-prod", "Production", 0, T_NOV_18);
    group("g-stage", "Staging", 1, T_NOV_18);
    group("g-infra", "Infrastructure", 2, T_NOV_18);
    group("g-data", "Data", 3, T_DEC_02);
    group("g-personal", "Personal", 4, T_DEC_08);

    auto key = [&](const std::string& id, const std::string& name, const std::string& type, const std::string& fp,
                   const std::string& pub, bool pass, int64_t t) {
        d.keys.push_back(SshKey{id, name, type, fp, pub, pass, t, t, {}, {}});
    };
    key("k-prod", "prod-deploy", "ssh-ed25519", fps::KEY_PROD_DEPLOY,
        keyPublic("OMq7xR2mVk9sTb4tYw1sHd8jF3aGuE6iXoK2rM", "deploy@cppterm"), true, T_NOV_18);
    key("k-staging", "staging-ci", "ssh-ed25519", fps::KEY_STAGING_CI,
        keyPublic("8mWq3xNz6kTb1sYw9rHd4jF2aGuE7iXoK5rM3n", "ci@staging"), false, T_DEC_02);
    key("k-ops", "ops-ed25519", "ssh-ed25519", fps::KEY_OPS,
        keyPublic("5rVp8xQm2kTz4sNb7wHd9jF1aGuE3iXoK6rM8n", "ops@cppterm"), true, T_DEC_08);
    key("k-legacy", "legacy-rsa-4096", "ssh-rsa", fps::KEY_LEGACY_RSA,
        "ssh-rsa "
        "AAAAB3NzaC1yc2EAAAADAQABAAACAQC7demoOnlySyntheticKeyMaterialForPrototype00000000000000000000000000000000000000"
        "00000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"
        "00000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"
        "00000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"
        "00000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"
        "00000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"
        "00000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"
        "00000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"
        "000000 legacy@cppterm",
        true, T_NOV_18);

    auto host = [&](const std::string& id, const std::string& label, const std::string& hostname, int port,
                    const std::string& user, const std::string& auth, std::optional<std::string> keyId,
                    const std::string& groupId, std::vector<std::string> tags, bool fav, const std::string& notes,
                    int64_t t) {
        Host h;
        h.id = id;
        h.label = label;
        h.hostname = hostname;
        h.port = port;
        h.group_id = groupId;
        h.tags = std::move(tags);
        h.favorite = fav;
        h.notes = notes;
        h.created_at = t;
        h.updated_at = t;
        HostIdentity ident;
        ident.id = "hi-" + id;
        ident.host_id = id;
        ident.username = user;
        ident.auth_method = auth;
        ident.key_id = auth == "key" ? keyId : std::nullopt;
        ident.is_default = true;
        ident.created_at = t;
        ident.updated_at = t;
        h.identities.push_back(std::move(ident));
        d.hosts.push_back(std::move(h));
    };
    host("h-prod-web-01", "prod-web-01", "10.24.8.11", 22, "deploy", "key", "k-prod", "g-prod",
         {"web", "nginx", "eu-west"}, true,
         "Primary edge node behind the EU load balancer. nginx + api-blue/api-green containers.", T_NOV_18);
    // Multi-user demo: prod-web-01 also has a root key login (deploy stays the default identity).
    {
        HostIdentity root;
        root.id = "hi-h-prod-web-01-root";
        root.host_id = "h-prod-web-01";
        root.username = "root";
        root.auth_method = "key";
        root.key_id = std::string("k-ops");
        root.is_default = false;
        root.created_at = T_DEC_08;
        root.updated_at = T_DEC_08;
        d.hosts.back().identities.push_back(std::move(root));
    }
    host("h-prod-web-02", "prod-web-02", "10.24.8.12", 22, "deploy", "key", "k-prod", "g-prod",
         {"web", "nginx", "eu-west"}, true, "Secondary edge node. Drains traffic during deploys from prod-web-01.",
         T_DEC_02);
    host("h-prod-db-primary", "prod-db-primary", "10.24.9.20", 2222, "dba", "password", std::nullopt, "g-prod",
         {"postgres", "primary"}, true,
         "PostgreSQL 16 primary. Reach through bastion-eu; never expose port 5432 publicly.", T_NOV_18);
    host("h-staging-api", "staging-api", "staging.api.internal", 22, "ubuntu", "key", "k-staging", "g-stage",
         {"api", "docker"}, false, "Staging runs the same compose stack as production, one release ahead.", T_DEC_08);
    host("h-bastion-eu", "bastion-eu", "bastion.eu.cppterm.dev", 22, "ops", "key", "k-ops", "g-infra",
         {"jump", "bastion"}, true, "Jump host for the 10.24.0.0/16 network. Audit log lives in /var/log/auth.log.",
         T_NOV_18);
    host("h-metrics-01", "metrics-01", "10.24.30.5", 22, "monitoring", "password", std::nullopt, "g-infra",
         {"grafana", "prometheus"}, false, "Prometheus + Grafana. First connection needs host-key confirmation.",
         T_DEC_14);
    host("h-ci-runner-03", "ci-runner-03", "10.30.4.3", 22, "runner", "key", "k-staging", "g-stage", {"ci", "build"},
         false, "Ephemeral build runner. Its host key was recently reinstalled.", T_DEC_14);
    host("h-backup-vault", "backup-vault", "10.24.40.9", 22, "backup", "key", "k-ops", "g-data", {"restic", "s3"},
         false, "Restic repository host. Nightly snapshots start at 02:15 UTC.", T_DEC_20);
    host("h-pi-lab", "pi-lab", "192.168.1.42", 22, "pi", "password", std::nullopt, "g-personal", {"homelab", "arm64"},
         false, "Home lab node: Pi-hole and a tiny Gitea mirror.", T_DEC_23);

    auto known = [&](const std::string& id, const std::string& hostname, int port, const std::string& type,
                     const std::string& fp, int64_t added) {
        d.known_hosts.push_back(KnownHost{id, hostname, port, type, synthPublicKey(type, fp, hostname), fp, added});
    };
    known("kh-prod-web-01", "10.24.8.11", 22, "ssh-ed25519", fps::PROD_WEB_01, T_NOV_18);
    known("kh-prod-web-02", "10.24.8.12", 22, "ssh-ed25519", fps::PROD_WEB_02, T_DEC_02);
    known("kh-db-primary", "10.24.9.20", 2222, "ecdsa-sha2-nistp256", fps::DB_PRIMARY, T_NOV_18);
    known("kh-staging-api", "staging.api.internal", 22, "ssh-ed25519", fps::STAGING_API, T_DEC_08);
    known("kh-bastion", "bastion.eu.cppterm.dev", 22, "ssh-ed25519", fps::BASTION, T_NOV_18);
    known("kh-ci-runner", "10.30.4.3", 22, "ssh-ed25519", fps::CI_RUNNER, T_DEC_14);

    auto snippet = [&](const std::string& id, const std::string& name, const std::string& cmd, const std::string& desc,
                       int64_t t) {
        d.snippets.push_back(Snippet{id, name, cmd, desc, t, t});
    };
    snippet("sn-du", "Disk usage by directory", "du -xh --max-depth=1 / | sort -rh | head -20",
            "Find the largest directories without leaving the filesystem.", T_DEC_08);
    snippet("sn-docker", "Docker container health", "docker ps --format 'table {{.Names}}\\t{{.Status}}\\t{{.Ports}}'",
            "List running containers with status and published ports.", T_DEC_08);
    snippet("sn-api", "API service journal", "sudo journalctl -u cppterm-api -n 40 --no-pager",
            "Last 40 log lines from the API unit.", T_DEC_14);
    snippet("sn-who", "Active SSH sessions", "who; ss -tnp | grep ':22'",
            "Who is logged in and which SSH sockets are open.", T_DEC_20);
    snippet("sn-restart", "Restart API service",
            "sudo systemctl restart cppterm-api && systemctl is-active cppterm-api",
            "Roll the API unit and confirm it came back.", T_DEC_20);

    auto fwd = [&](const std::string& id, const std::string& hostId, const std::string& name, const std::string& kind,
                   const std::string& bindHost, int bindPort, std::optional<std::string> th, std::optional<int> tp,
                   bool autoStart, int64_t t) {
        PortForward f;
        f.id = id;
        f.host_id = hostId;
        f.name = name;
        f.kind = kind;
        f.bind_host = bindHost;
        f.bind_port = bindPort;
        f.target_host = th;
        f.target_port = tp;
        f.auto_start = autoStart;
        f.created_at = t;
        f.updated_at = t;
        d.forwards.push_back(f);
    };
    fwd("f-grafana", "h-bastion-eu", "Grafana dashboard", "local", "127.0.0.1", 3000, "10.24.30.5", 3000, true,
        T_DEC_08);
    fwd("f-postgres", "h-bastion-eu", "Postgres primary", "local", "127.0.0.1", 5433, "10.24.9.20", 5432, false,
        T_DEC_02);
    fwd("f-staging", "h-staging-api", "Staging API", "local", "127.0.0.1", 8080, "localhost", 8080, true, T_DEC_14);
    fwd("f-registry", "h-ci-runner-03", "Registry callback", "remote", "127.0.0.1", 9000, "localhost", 5000, false,
        T_DEC_14);
    fwd("f-socks", "h-bastion-eu", "SOCKS proxy", "dynamic", "127.0.0.1", 1080, std::nullopt, std::nullopt, false,
        T_DEC_20);
    d.mismatch_hosts = {"ci-runner-03"};
    return d;
}
