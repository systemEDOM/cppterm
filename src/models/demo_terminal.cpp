#include "models/demo_terminal.h"
#include <algorithm>
#include <cctype>
#include <cstdio>

Color toneColor(Tone t, const Palette& p) {
    switch (t) {
        case Tone::Default:
            return p.term_fg;
        case Tone::Dim:
            return p.term_dim;
        case Tone::Faint:
            return p.term_faint;
        case Tone::White:
            return p.term_white;
        case Tone::Green:
            return p.term_green;
        case Tone::Cyan:
            return p.term_cyan;
        case Tone::Blue:
            return p.term_blue;
        case Tone::Yellow:
            return p.term_yellow;
        case Tone::Red:
            return p.term_red;
        case Tone::Magenta:
            return p.term_magenta;
    }
    return p.term_fg;
}

SessionProfile SessionProfile::make(std::optional<std::string> hostId, const std::string& label,
                                    const std::string& hostname, int port, const std::string& username) {
    SessionProfile p;
    p.host_id = std::move(hostId);
    p.label = label;
    p.hostname = hostname;
    p.port = port;
    p.username = username;
    p.home = username == "root" ? "/root" : "/home/" + username;
    return p;
}
std::string SessionProfile::targetFull() const {
    return username + "@" + hostname + ":" + std::to_string(port);
}
std::string SessionProfile::targetShort() const {
    return port == 22 ? username + "@" + hostname : username + "@" + hostname + ":" + std::to_string(port);
}
std::string SessionProfile::promptUserHost() const {
    return username + "@" + label;
}

static Line blankLine() {
    return {Run::make(" ")};
}
static Line textLine(const std::string& s) {
    return {Run::make(s)};
}

Line promptRuns(const SessionProfile& p) {
    return {Run::boldRun(p.username + "@" + p.label, Tone::Green), Run::make(":", Tone::Dim),
            Run::make("~", Tone::Cyan), Run::make("$ ", Tone::Default)};
}
Line echoLine(const SessionProfile& p, const std::string& cmd) {
    Line l = promptRuns(p);
    if (!cmd.empty())
        l.push_back(Run::make(cmd, Tone::White));
    return l;
}

static void appendLine(std::vector<Line>& out, const Line& l) {
    out.push_back(l);
}

static std::vector<Line> uptimeOutput() {
    return {{Run::make(" 14:32:07", Tone::Cyan), Run::make(" up ", Tone::Dim), Run::make("42 days,  3:17", Tone::White),
             Run::make(",  2 users,  load average: ", Tone::Dim), Run::make("0.08, 0.11, 0.09", Tone::Default)}};
}
static std::vector<Line> dfRoot() {
    auto bd = [](const std::string& s) {
        return Run::boldRun(s, Tone::Dim);
    };
    return {
        {bd("Filesystem      Size  Used Avail Use% Mounted on")},
        {Run::make("/dev/sda1        79G   49G   26G ", Tone::Default), Run::make("62%", Tone::Yellow),
         Run::make(" /", Tone::Default)},
        {Run::make("tmpfs           3.9G     0  3.9G   0% /dev/shm", Tone::Default)},
        {Run::make("/dev/sdb1       197G  112G   76G ", Tone::Default), Run::make("60%", Tone::Yellow),
         Run::make(" /var/lib/docker", Tone::Default)},
    };
}
static std::string padRight(const std::string& s, size_t w) {
    std::string r = s;
    if (r.size() < w)
        r.append(w - r.size(), ' ');
    return r;
}
static std::vector<Line> dockerPs() {
    auto row = [&](const std::string& name, const std::string& status, const std::string& ports) {
        Line l{Run::boldRun(padRight(name, 13), Tone::White), Run::make(padRight(status, 13), Tone::Green)};
        if (!ports.empty())
            l.push_back(Run::make(ports, Tone::Dim));
        return l;
    };
    return {
        {Run::boldRun("NAMES        STATUS       PORTS", Tone::Dim)},
        row("edge-proxy", "Up 42 days", "0.0.0.0:80->80/tcp, 0.0.0.0:443->443/tcp"),
        row("api-blue", "Up 6 days", "127.0.0.1:8081->8080/tcp"),
        row("api-green", "Up 2 hours", "127.0.0.1:8082->8080/tcp"),
        row("worker-jobs", "Up 6 days", ""),
    };
}
static std::vector<Line> lsOutput() {
    Line first;
    for (const char* d : {"logs", "releases", "scripts", "tmp"}) {
        first.push_back(Run::boldRun(std::string(d) + "/", Tone::Cyan));
        first.push_back(Run::make("  "));
    }
    first.push_back(Run::make("backup-2026-12-24.tar.gz"));
    Line second{Run::make("deploy.sh"), Run::make("  "),         Run::make("docker-compose.yml"),
                Run::make("  "),        Run::make("nginx.conf"), Run::make("  "),
                Run::make("notes.md")};
    return {first, second};
}

static std::vector<Line> prodWebLines(const SessionProfile& p) {
    std::vector<Line> l = {
        {Run::boldRun("Welcome to Ubuntu 24.04.1 LTS (GNU/Linux 6.8.0-51-generic x86_64)", Tone::White)},
        blankLine(),
        {Run::make(" * ", Tone::Green), Run::boldRun("Documentation:", Tone::Default),
         Run::make("  https://help.ubuntu.com", Tone::Dim)},
        {Run::make(" * ", Tone::Green), Run::boldRun("Management:", Tone::Default),
         Run::make("     https://landscape.canonical.com", Tone::Dim)},
        {Run::make(" * ", Tone::Green), Run::boldRun("Support:", Tone::Default),
         Run::make("        https://ubuntu.com/pro", Tone::Dim)},
        blankLine(),
        {Run::make("  System load:  ", Tone::Green), Run::make("0.08"),
         Run::make("              Processes:             ", Tone::Green), Run::make("214")},
        {Run::make("  Usage of /:   ", Tone::Green), Run::make("62.4% of 78.9GB", Tone::Yellow),
         Run::make("   Users logged in:       ", Tone::Green), Run::make("1")},
        {Run::make("  Memory usage: ", Tone::Green), Run::make("41%"),
         Run::make("               IPv4 address for eth0: ", Tone::Green), Run::make("10.24.8.11", Tone::Cyan)},
        {Run::make("  Swap usage:   ", Tone::Green), Run::make("0%")},
        blankLine(),
        {Run::make("Last login: Thu Dec 24 22:10:14 2026 from 10.24.0.4", Tone::Dim)},
    };
    appendLine(l, echoLine(p, "uptime"));
    for (auto& x : uptimeOutput())
        appendLine(l, x);
    appendLine(l, echoLine(p, "df -h /"));
    for (auto& x : dfRoot())
        appendLine(l, x);
    appendLine(l, echoLine(p, "docker ps"));
    for (auto& x : dockerPs())
        appendLine(l, x);
    appendLine(l, echoLine(p, "ls"));
    for (auto& x : lsOutput())
        appendLine(l, x);
    appendLine(l, echoLine(p, "systemctl is-active nginx"));
    appendLine(l, {Run::make("active", Tone::Green)});
    return l;
}
static std::vector<Line> prodDbLines(const SessionProfile& p) {
    std::vector<Line> l = {
        {Run::boldRun("PostgreSQL 16.4 on x86_64-pc-linux-gnu", Tone::White)},
        {Run::make("Host 10.24.9.20:2222  ·  primary  ·  1 replica streaming", Tone::Dim)},
        blankLine(),
        echoLine(p, "pg_lsclusters"),
        {Run::boldRun("Ver Cluster Port Status Owner    Data directory", Tone::Dim)},
        {Run::make("16  main    5432 "), Run::make("online", Tone::Green),
         Run::make(" postgres /var/lib/postgresql/16/main")},
        echoLine(p, "psql -c \"select count(*) from orders;\""),
        {Run::boldRun("  count", Tone::Dim)},
        {Run::make("---------", Tone::Dim)},
        {Run::make("  1842093", Tone::White)},
        {Run::make("(1 row)", Tone::Dim)},
        blankLine(),
        echoLine(p, "systemctl is-active postgresql"),
        {Run::make("active", Tone::Green)},
    };
    return l;
}
static std::vector<Line> stagingLines(const SessionProfile& p) {
    return {
        {Run::boldRun("Welcome to staging-api (Ubuntu 24.04.1 LTS)", Tone::White)},
        {Run::make("Last login: Wed Dec 24 09:41:02 2026 from 10.24.0.4", Tone::Dim)},
        blankLine(),
        echoLine(p, "docker compose ps"),
        {Run::boldRun("NAME         STATUS     PORTS", Tone::Dim)},
        {Run::make("api          ", Tone::White), Run::make("running", Tone::Green),
         Run::make("    0.0.0.0:8080->8080/tcp")},
        {Run::make("worker       ", Tone::White), Run::make("running", Tone::Green)},
        {Run::make("redis        ", Tone::White), Run::make("running", Tone::Green),
         Run::make("    127.0.0.1:6379->6379/tcp")},
    };
}

std::vector<Line> sessionLines(const SessionProfile& p) {
    if (p.label == "prod-web-01")
        return prodWebLines(p);
    if (p.label == "prod-db-primary")
        return prodDbLines(p);
    if (p.label == "staging-api")
        return stagingLines(p);
    std::vector<Line> lines = {
        {Run::boldRun("Connected to " + p.label, Tone::White), Run::make("  ·  " + p.targetFull(), Tone::Dim)},
        {Run::make("Last login: Wed Dec 24 21:08:44 2026 from 10.24.0.4", Tone::Dim)},
        blankLine(),
    };
    if (p.label == "bastion-eu") {
        lines.push_back(echoLine(p, "uptime"));
        for (auto& x : uptimeOutput())
            lines.push_back(x);
        lines.push_back(blankLine());
    }
    return lines;
}

static std::string lowerStr(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    return s;
}
static std::string trimStr(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace((unsigned char)s[a]))
        ++a;
    while (b > a && std::isspace((unsigned char)s[b - 1]))
        --b;
    return s.substr(a, b - a);
}
static std::vector<std::string> splitWs(const std::string& s) {
    std::vector<std::string> out;
    size_t i = 0;
    while (i < s.size()) {
        while (i < s.size() && std::isspace((unsigned char)s[i]))
            ++i;
        size_t j = i;
        while (j < s.size() && !std::isspace((unsigned char)s[j]))
            ++j;
        if (j > i)
            out.push_back(s.substr(i, j - i));
        i = j;
    }
    return out;
}

std::vector<Line> outputFor(const SessionProfile& p, const std::string& cmdIn) {
    std::string cmd = trimStr(cmdIn);
    std::string lower = lowerStr(cmd);
    auto parts = splitWs(cmd);
    std::string head = parts.empty() ? "" : lowerStr(parts[0]);
    auto starts = [&](const char* s) {
        return lower.rfind(s, 0) == 0;
    };
    auto contains = [&](const char* s) {
        return lower.find(s) != std::string::npos;
    };
    if (head == "ls")
        return lsOutput();
    if (head == "pwd")
        return {textLine(p.home)};
    if (head == "whoami")
        return {textLine(p.username)};
    if (head == "hostname")
        return {textLine(p.label)};
    if (head == "uptime")
        return uptimeOutput();
    if (head == "date")
        return {{Run::make("Fri 25 Dec 2026 14:32:07 UTC")}};
    if (head == "df")
        return dfRoot();
    if (head == "docker" && starts("docker ps"))
        return dockerPs();
    if (head == "help") {
        return {
            {Run::boldRun("Demo shell commands", Tone::White)},
            {Run::make("  ls  pwd  whoami  hostname  uptime  date  df -h  docker ps  history  clear  exit")},
            {Run::make("  systemctl is-active <unit>")},
            blankLine(),
            {Run::make("Ctrl+Shift+C", Tone::Yellow), Run::make(" copies the buffer  ·  ", Tone::Dim),
             Run::make("Ctrl+Shift+V", Tone::Yellow), Run::make(" pastes", Tone::Dim)},
            {Run::make("Ctrl+C", Tone::Yellow), Run::make(" cancels the line  ·  ", Tone::Dim),
             Run::make("Ctrl+L", Tone::Yellow), Run::make(" clears the screen", Tone::Dim)},
        };
    }
    if (head == "du" && starts("du -xh")) {
        return {
            {Run::make("4.1G\t", Tone::Yellow), Run::make("/var/lib/docker")},
            {Run::make("1.2G\t", Tone::Yellow), Run::make("/var/log")},
            {Run::make("612M\t", Tone::Yellow), Run::make("/home/deploy/releases")},
            {Run::make("188M\t", Tone::Yellow), Run::make("/usr")},
            {Run::make("24M\t", Tone::Yellow), Run::make("/etc")},
        };
    }
    if (head == "who" && starts("who;")) {
        return {
            {Run::make("deploy   pts/0        2026-12-25 14:02 (10.24.0.4)")},
            {Run::make("deploy   pts/1        2026-12-25 14:28 (10.24.0.4)")},
            {Run::make("LISTEN 0 128 0.0.0.0:22 0.0.0.0:* users:((\"sshd\",pid=812,fd=3))", Tone::Dim)},
        };
    }
    if (head == "sudo" && starts("sudo tail -f /var/log/nginx/error.log")) {
        return {
            {Run::make("2026/12/25 14:31:52 [warn] 812#812: upstream api-blue response time 1.82s", Tone::Yellow)},
            {Run::make("2026/12/25 14:31:58 [error] 812#812: *4821 connect() failed (111) while connecting to upstream",
                       Tone::Red)},
            {Run::make("(demo stream paused after 2 lines)", Tone::Faint)},
        };
    }
    if (head == "sudo" && starts("sudo systemctl restart cppterm-api")) {
        return {
            {Run::make("● ", Tone::Green), Run::boldRun("cppterm-api.service", Tone::White),
             Run::make(" - CppTerm API", Tone::Dim)},
            {Run::make("     Loaded: loaded (/etc/systemd/system/cppterm-api.service; enabled)", Tone::Dim)},
            {Run::make("     Active: ", Tone::Dim), Run::make("active (running)", Tone::Green),
             Run::make(" since Fri 2026-12-25 14:32:09 UTC; 12ms ago", Tone::Dim)},
            {Run::make("active", Tone::Green)},
        };
    }
    if ((head == "sudo" && contains("journalctl -u cppterm-api")) || starts("journalctl -u cppterm-api")) {
        return {
            {Run::make("Dec 25 14:30:41 prod-web-01 cppterm-api[2141]: ", Tone::Dim), Run::make("GET /health 200 2ms")},
            {Run::make("Dec 25 14:31:02 prod-web-01 cppterm-api[2141]: ", Tone::Dim),
             Run::make("GET /v1/hosts 200 14ms")},
            {Run::make("Dec 25 14:31:44 prod-web-01 cppterm-api[2141]: ", Tone::Dim),
             Run::make("POST /v1/sessions 201 38ms")},
            {Run::make("Dec 25 14:32:09 prod-web-01 systemd[1]: ", Tone::Dim),
             Run::make("Started CppTerm API.", Tone::Green)},
        };
    }
    if (head == "systemctl" && starts("systemctl is-active")) {
        std::string unit = parts.size() > 2 ? parts[2] : "";
        if (unit == "nginx" || unit == "postgresql" || unit == "ssh" || unit == "cppterm-api")
            return {{Run::make("active", Tone::Green)}};
        return {{Run::make("inactive", Tone::Dim)}};
    }
    if (head == "pg_lsclusters")
        return {{Run::boldRun("Ver Cluster Port Status Owner    Data directory", Tone::Dim)},
                {Run::make("16  main    5432 "), Run::make("online", Tone::Green),
                 Run::make(" postgres /var/lib/postgresql/16/main")}};
    if (head == "echo" && starts("echo | openssl"))
        return {{Run::make("notBefore=Dec 14 09:12:00 2026 GMT")}, {Run::make("notAfter=Mar 14 09:12:00 2027 GMT")}};
    return {{Run::make("zsh: command not found: " + (parts.empty() ? std::string(cmd) : parts[0]) +
                           "  ·  type help for demo commands",
                       Tone::Dim)}};
}

std::string sanitizePaste(const std::string& text, bool singleLine) {
    std::string out;
    for (unsigned char c : text) {
        if (c == '\n' || c == '\r' || c == '\t') {
            if (!singleLine)
                out.push_back(' ');
            continue;
        }
        if (c < 0x20 || c == 0x7f)
            continue;
        out.push_back((char)c);
    }
    return out;
}

Tab Tab::make(int id, const SessionProfile& profile, double now, bool immediate) {
    Tab t;
    t.id = id;
    t.profile = profile;
    t.status = immediate ? ConnStatus::Connected : ConnStatus::Connecting;
    t.connectAt = immediate ? 0.0 : now + 0.9 + 0.12 * (id % 3);
    t.connectedAt = now;
    if (immediate)
        t.lines = sessionLines(profile);
    return t;
}
void Tab::finishConnecting() {
    status = ConnStatus::Connected;
    lines = sessionLines(profile);
    input.clear();
    cursor = 0;
    histPos = -1;
}
void Tab::insertText(const std::string& text) {
    std::string clean = sanitizePaste(text, true);
    if (clean.empty())
        return;
    if (cursor > input.size())
        cursor = input.size();
    input.insert(cursor, clean);
    cursor += clean.size();
    histPos = -1;
}
void Tab::backspace() {
    if (cursor == 0 || input.empty())
        return;
    if (cursor > input.size())
        cursor = input.size();
    size_t pos = cursor - 1;
    while (pos > 0 && ((unsigned char)input[pos] & 0xC0) == 0x80)
        --pos;
    input.erase(pos, cursor - pos);
    cursor = pos;
}
void Tab::del() {
    if (cursor >= input.size())
        return;
    size_t next = cursor + 1;
    while (next < input.size() && ((unsigned char)input[next] & 0xC0) == 0x80)
        ++next;
    input.erase(cursor, next - cursor);
}
void Tab::moveLeft() {
    if (cursor == 0)
        return;
    if (cursor > input.size())
        cursor = input.size();
    --cursor;
    while (cursor > 0 && ((unsigned char)input[cursor] & 0xC0) == 0x80)
        --cursor;
}
void Tab::moveRight() {
    if (cursor >= input.size())
        return;
    ++cursor;
    while (cursor < input.size() && ((unsigned char)input[cursor] & 0xC0) == 0x80)
        ++cursor;
}
void Tab::historyPrev() {
    if (history.empty())
        return;
    if (histPos < 0) {
        draft = input;
        histPos = (int)history.size() - 1;
    } else if (histPos > 0)
        --histPos;
    input = history[histPos];
    cursor = input.size();
}
void Tab::historyNext() {
    if (histPos < 0)
        return;
    if (histPos + 1 < (int)history.size()) {
        ++histPos;
        input = history[histPos];
    } else {
        histPos = -1;
        input = draft;
    }
    cursor = input.size();
}
void Tab::interrupt() {
    Line l = echoLine(profile, input);
    l.push_back(Run::make("^C", Tone::Yellow));
    lines.push_back(l);
    input.clear();
    cursor = 0;
    histPos = -1;
}
bool Tab::submit() {
    std::string cmd = trimStr(input);
    histPos = -1;
    input.clear();
    cursor = 0;
    if (cmd == "clear") {
        lines.clear();
        return false;
    }
    if (!cmd.empty() && (history.empty() || history.back() != cmd))
        history.push_back(cmd);
    lines.push_back(echoLine(profile, cmd));
    if (cmd.empty())
        return false;
    if (cmd == "exit" || cmd == "logout") {
        lines.push_back({Run::make("logout", Tone::Dim)});
        return true;
    }
    for (auto& l : outputFor(profile, cmd))
        lines.push_back(l);
    return false;
}
bool Tab::runCommand(const std::string& command) {
    input = sanitizePaste(command, true);
    cursor = input.size();
    histPos = -1;
    return submit();
}
std::string Tab::visibleText() const {
    std::string out;
    for (auto& line : lines) {
        for (auto& r : line)
            out += r.text;
        out.push_back('\n');
    }
    if (status == ConnStatus::Connected) {
        out += promptText();
        out += input;
        out.push_back('\n');
    }
    return out;
}
std::string Tab::promptText() const {
    return profile.username + "@" + profile.label + ":~$ ";
}
