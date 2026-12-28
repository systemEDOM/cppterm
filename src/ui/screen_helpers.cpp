#include "ui/screen_helpers.h"
#include <algorithm>
#include <charconv>

namespace cppterm::ui {

namespace {

// Strict non-negative decimal integer parser; std::from_chars handles conversion/overflow.
bool parseUintStrict(const std::string& raw, int maxValue, int& out, bool trimWs) {
    if (maxValue < 0)
        return false;
    const std::string s = trimWs ? trim(raw) : raw;
    if (s.empty())
        return false;
    unsigned int v = 0;
    const char* first = s.data();
    const char* last = first + s.size();
    const auto [ptr, ec] = std::from_chars(first, last, v, 10);
    if (ec != std::errc{} || ptr != last || v > static_cast<unsigned int>(maxValue))
        return false;
    out = static_cast<int>(v);
    return true;
}

}  // namespace

float wrapH(Gfx& g, const std::string& s, const TextStyle& st, float w) {
    if (s.empty() || w <= 0.0f)
        return 0.0f;
    return g.measureText(s, st, w, (unsigned)TextFlags::Wrap).height;
}

void hitClipped(Ui& ui, const std::string& id, Rect r, Rect vp) {
    float x0 = std::max(r.x, vp.x), y0 = std::max(r.y, vp.y);
    float x1 = std::min(r.r(), vp.r()), y1 = std::min(r.b(), vp.b());
    if (x1 > x0 && y1 > y0)
        ui.hit(id, Rect(x0, y0, x1 - x0, y1 - y0));
}

void clipScrollHits(Ui& ui, size_t mark, Rect viewport) {
    if (mark >= ui.hits.size())
        return;
    std::vector<Hit> kept;
    kept.reserve(ui.hits.size() - mark);
    for (size_t i = mark; i < ui.hits.size(); ++i) {
        Hit h = ui.hits[i];
        float x0 = std::max(h.rect.x, viewport.x), y0 = std::max(h.rect.y, viewport.y);
        float x1 = std::min(h.rect.r(), viewport.r()), y1 = std::min(h.rect.b(), viewport.b());
        if (x1 - x0 > 0.5f && y1 - y0 > 0.5f) {
            h.rect = Rect(x0, y0, x1 - x0, y1 - y0);
            kept.push_back(h);
        }
    }
    ui.hits.resize(mark);
    ui.hits.insert(ui.hits.end(), kept.begin(), kept.end());
}

void fillRoundLeft(Gfx& g, Rect r, float rad, Color c) {
    if (r.w <= 0 || r.h <= 0)
        return;
    g.fillRound(r, rad, c);
    g.fillRect(Rect(r.x, r.y, r.w, std::max(0.0f, r.h - rad)), c);
    g.fillRect(Rect(r.x, r.y + r.h - rad, std::max(0.0f, r.w - rad), rad), c);
}

void fillRoundRight(Gfx& g, Rect r, float rad, Color c) {
    if (r.w <= 0 || r.h <= 0)
        return;
    g.fillRound(r, rad, c);
    g.fillRect(Rect(r.x, r.y, r.w, std::max(0.0f, r.h - rad)), c);
    g.fillRect(Rect(r.x + rad, r.y + r.h - rad, std::max(0.0f, r.w - rad), rad), c);
}

void fillRoundBottom(Gfx& g, Rect r, float rad, Color c) {
    if (r.w <= 0 || r.h <= 0)
        return;
    g.fillRound(r, rad, c);
    g.fillRect(Rect(r.x, r.y, r.w, std::max(0.0f, r.h - rad)), c);
}

float switchRowHeight(Gfx& g, const std::string& help, float w) {
    float contentW = w - 20.0f - 34.0f - 12.0f;
    float helpH = help.empty() ? 0.0f : wrapH(g, help, ts::SMALL, contentW);
    return 14.0f + ts::BODY_MEDIUM.lh + (help.empty() ? 0.0f : 2.0f + helpH);
}

bool parsePort(const std::string& raw, int& out) {
    int v = 0;
    if (!parseUintStrict(raw, 65535, v, true))
        return false;
    if (v < 1)
        return false;
    out = v;
    return true;
}

std::optional<int> parsePort(const std::string& raw) {
    int v = 0;
    return parsePort(raw, v) ? std::optional<int>(v) : std::nullopt;
}

std::optional<int> parseIndex(const std::string& raw) {
    if (raw.empty() || raw.size() > 6)
        return std::nullopt;
    int v = 0;
    return parseUintStrict(raw, 999999, v, false) ? std::optional<int>(v) : std::nullopt;
}

}  // namespace cppterm::ui
