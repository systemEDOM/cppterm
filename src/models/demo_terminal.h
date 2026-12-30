// Demo terminal model: canned shell transcript + editable prompt line.
#pragma once
#include "platform/theme.h"
#include <string>
#include <vector>
#include <optional>

enum class Tone { Default, Dim, Faint, White, Green, Cyan, Blue, Yellow, Red, Magenta };

Color toneColor(Tone t, const Palette& p);

struct Run {
    std::string text;
    Tone tone = Tone::Default;
    bool bold = false;
    bool italic = false;
    bool underline = false;
    static Run make(std::string t, Tone tone = Tone::Default) { return Run{std::move(t), tone, false, false, false}; }
    static Run boldRun(std::string t, Tone tone = Tone::Default) { return Run{std::move(t), tone, true, false, false}; }
    static Run dimRun(std::string t, Tone tone = Tone::Default) { return Run{std::move(t), tone, false, true, false}; }
};

using Line = std::vector<Run>;

struct SessionProfile {
    std::optional<std::string> host_id;
    std::optional<std::string> identity_id;
    std::string label, hostname;
    int port = 22;
    std::string username, home;
    static SessionProfile make(std::optional<std::string> hostId, const std::string& label, const std::string& hostname,
                               int port, const std::string& username,
                               const std::optional<std::string>& identityId = std::nullopt);
    std::string targetFull() const;
    std::string targetShort() const;
    std::string promptUserHost() const;
};

enum class ConnStatus { Connecting, Connected, WaitingHostKey, Disconnected, Failed };

struct Tab {
    int id = 0;
    SessionProfile profile;
    ConnStatus status = ConnStatus::Connecting;
    double connectAt = 0.0;
    std::vector<Line> lines;
    std::string input;
    size_t cursor = 0;
    std::vector<std::string> history;
    int histPos = -1;
    std::string draft;
    bool live = false;  // backed by real SSH session
    std::string error;
    double connectedAt = 0.0;
    int rttMs = 15;
    bool recording = false;
    int liveCols = 120, liveRows = 34;

    static Tab make(int id, const SessionProfile& profile, double now, bool immediate);
    void finishConnecting();
    void insertText(const std::string& text);
    void backspace();
    void del();
    void moveLeft();
    void moveRight();
    void historyPrev();
    void historyNext();
    void interrupt();
    // returns true if tab should close
    bool submit();
    bool runCommand(const std::string& command);
    std::string visibleText() const;
    std::string promptText() const;
    std::pair<int, int> dims() const {
        return live ? std::pair<int, int>{liveCols, liveRows} : std::pair<int, int>{120, 34};
    }
};

Line promptRuns(const SessionProfile& p);
Line echoLine(const SessionProfile& p, const std::string& cmd);
std::vector<Line> sessionLines(const SessionProfile& p);
std::vector<Line> outputFor(const SessionProfile& p, const std::string& cmd);
std::string sanitizePaste(const std::string& text, bool singleLine);
