// CppTerm graphics interface (implemented by the Qt QPainter backend in src/platform/qt/gfx_qt.cpp).
// All coordinates are logical pixels; a scale transform handles HiDPI and 2x snapshots.
#pragma once
#include "platform/theme.h"
#include <string>
#include <vector>
#include <memory>
#include <cstdint>

struct Rect {
    float x = 0, y = 0, w = 0, h = 0;
    constexpr Rect() = default;
    constexpr Rect(float x_, float y_, float w_, float h_) : x(x_), y(y_), w(w_), h(h_) {}
    constexpr float l() const { return x; }
    constexpr float t() const { return y; }
    constexpr float r() const { return x + w; }
    constexpr float b() const { return y + h; }
    constexpr float cx() const { return x + w * 0.5f; }
    constexpr float cy() const { return y + h * 0.5f; }
    constexpr Rect inset(float d) const { return Rect(x + d, y + d, w - 2 * d, h - 2 * d); }
    constexpr Rect inset(float dx, float dy) const { return Rect(x + dx, y + dy, w - 2 * dx, h - 2 * dy); }
    constexpr Rect moved(float dx, float dy) const { return Rect(x + dx, y + dy, w, h); }
    constexpr Rect withX(float nx) const { return Rect(nx, y, w, h); }
    constexpr Rect withY(float ny) const { return Rect(x, ny, w, h); }
    constexpr Rect withW(float nw) const { return Rect(x, y, nw, h); }
    constexpr Rect withH(float nh) const { return Rect(x, y, w, nh); }
    constexpr bool contains(float px, float py) const { return px >= x && py >= y && px < x + w && py < y + h; }
    constexpr bool empty() const { return w <= 0 || h <= 0; }
};

enum class HAlign { Left, Center, Right };
enum class VAlign { Top, Middle, Bottom };
enum class TextFlags : unsigned {
    None = 0,
    Wrap = 1,
    Ellipsis = 2,
};

struct TextMetrics {
    float width = 0;
    float height = 0;
    int lines = 0;
};

class Gfx {
public:
    Gfx();
    ~Gfx();
    Gfx(const Gfx&) = delete;
    Gfx& operator=(const Gfx&) = delete;

    bool init(const std::string& assetsDir);
    void shutdown();

    // Begin drawing into an offscreen ARGB surface (wpx/hpx physical pixels, scale = px per logical px).
    void beginFrame(int wpx, int hpx, float scale);
    void clear(Color c);
    // Save the current surface as PNG (UTF-8 path).
    bool savePng(const std::string& path);
    // Paint directly into a caller-owned QPainter (QOpenGLWidget or raster QWidget).
    void beginFrameQt(void* painter, int wpx, int hpx, float scale);
    void endFrameQt();
    int pixelWidth() const;
    int pixelHeight() const;
    float scale() const;

    // Clip stack (logical coords).
    void pushClip(Rect r);
    void popClip();
    // Opacity/translation layer for animated overlays and toasts.
    void pushLayer(float opacity, float offsetX = 0.0f, float offsetY = 0.0f);
    void popLayer();

    // Shapes.
    void fillRect(Rect r, Color c);
    void fillRound(Rect r, float radius, Color c);
    void strokeRound(Rect r, float radius, Color c, float width = 1.0f);
    void fillCircle(float cx, float cy, float r, Color c);
    void strokeCircle(float cx, float cy, float r, Color c, float width = 1.0f);
    void line(float x1, float y1, float x2, float y2, Color c, float width = 1.0f);
    void fillPolygon(const std::vector<std::pair<float, float>>& pts, Color c);
    void strokePolyline(const std::vector<std::pair<float, float>>& pts, Color c, float width, bool closed = false);
    void shadow(Rect r, float radius, float dy, Color c);
    void linearGradient(Rect r, Color top, Color bottom);

    // Text. drawText wraps/truncates to fit r; returns metrics of the laid-out text.
    TextMetrics drawText(Rect r, const std::string& utf8, const TextStyle& style, Color color,
                         HAlign halign = HAlign::Left, VAlign valign = VAlign::Top, unsigned flags = 0);
    // Single-line text positioned at (x, y) top-left of its line box, no clipping.
    float drawTextAt(float x, float y, const std::string& utf8, const TextStyle& style, Color color);
    TextMetrics measureText(const std::string& utf8, const TextStyle& style, float maxWidth = 1e9f, unsigned flags = 0);
    float textWidth(const std::string& utf8, const TextStyle& style);
    // Rich runs drawn on one line; returns total width. Each run carries text, style and color.
    struct Run {
        std::string text;
        TextStyle style;
        Color color;
    };
    float drawRuns(float x, float y, const std::vector<Run>& runs);

    // Vector icon/brand paths (SVG path data in viewBox units, scaled into target rect).
    void drawSvgPath(const std::string& svgPath, float viewBox, Rect target, Color stroke, float strokeWidth,
                     Color fill = Color::transparent());
    // Draw platform/raster image (PNG) if available; currently unused by core UI.
    bool drawPng(const std::string& path, Rect target);

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};
