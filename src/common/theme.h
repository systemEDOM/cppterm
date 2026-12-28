// CppTerm C++ — design tokens ("Navy & Azure") mirrored from the Rust app.
#pragma once
#include <cstdint>
#include <algorithm>
#include <cmath>

struct Color {
    uint8_t r = 0, g = 0, b = 0, a = 255;
    constexpr Color() = default;
    constexpr Color(uint8_t r_, uint8_t g_, uint8_t b_, uint8_t a_ = 255) : r(r_), g(g_), b(b_), a(a_) {}
    static constexpr Color hex(uint32_t v, uint8_t a_ = 255) {
        return Color(uint8_t((v >> 16) & 0xFF), uint8_t((v >> 8) & 0xFF), uint8_t(v & 0xFF), a_);
    }
    constexpr Color withA(float alpha) const {
        return Color(r, g, b, uint8_t(std::clamp(alpha, 0.0f, 1.0f) * 255.0f + 0.5f));
    }
    constexpr bool operator==(const Color& o) const { return r == o.r && g == o.g && b == o.b && a == o.a; }
    constexpr bool operator!=(const Color& o) const { return !(*this == o); }
    static constexpr Color transparent() { return Color(0, 0, 0, 0); }
};

inline Color brighten(Color c, float f) {
    return Color(uint8_t(std::min(255.0f, c.r * f + 0.5f)), uint8_t(std::min(255.0f, c.g * f + 0.5f)),
                 uint8_t(std::min(255.0f, c.b * f + 0.5f)), c.a);
}

namespace metrics {
constexpr float S1 = 4.0f, S2 = 8.0f, S3 = 12.0f, S4 = 16.0f, S5 = 20.0f, S6 = 24.0f, S8 = 32.0f;
constexpr float R_XS = 4.0f, R_SM = 6.0f, R_MD = 8.0f, R_LG = 10.0f, R_XL = 12.0f;
constexpr float SIDEBAR_W = 292.0f;
constexpr float TAB_STRIP_H = 44.0f;
constexpr float STATUS_H = 30.0f;
constexpr float CONTROL_H = 32.0f;
constexpr float INPUT_H = 34.0f;
constexpr float ROW_H = 52.0f;
}  // namespace metrics

enum class FontFace { SansRegular, SansMedium, SansSemiBold, SansBold, MonoRegular, MonoMedium, MonoBold };

struct TextStyle {
    FontFace face;
    float px;
    float lh;
    float tracking = 0.0f;
};

namespace ts {
inline const TextStyle DISPLAY{FontFace::SansBold, 28.0f, 35.0f, -0.3f};
inline const TextStyle TITLE_LG{FontFace::SansBold, 26.0f, 33.0f, -0.3f};
inline const TextStyle HERO{FontFace::SansBold, 32.0f, 40.0f, -0.4f};
inline const TextStyle H1{FontFace::SansSemiBold, 20.0f, 27.0f, -0.1f};
inline const TextStyle H2{FontFace::SansSemiBold, 14.0f, 20.0f, 0.0f};
inline const TextStyle H3{FontFace::SansSemiBold, 13.0f, 19.0f, 0.0f};
inline const TextStyle BODY{FontFace::SansRegular, 13.0f, 19.0f, 0.0f};
inline const TextStyle BODY_MEDIUM{FontFace::SansMedium, 13.0f, 19.0f, 0.0f};
inline const TextStyle BODY_SEMI{FontFace::SansSemiBold, 13.0f, 19.0f, 0.0f};
inline const TextStyle SMALL{FontFace::SansRegular, 12.0f, 17.0f, 0.0f};
inline const TextStyle SMALL_MEDIUM{FontFace::SansMedium, 12.0f, 17.0f, 0.0f};
inline const TextStyle LABEL{FontFace::SansMedium, 12.0f, 16.0f, 0.0f};
inline const TextStyle MICRO{FontFace::SansSemiBold, 11.0f, 15.0f, 0.0f};
inline const TextStyle BRAND{FontFace::SansBold, 17.0f, 22.0f, -0.2f};
inline const TextStyle MONO{FontFace::MonoRegular, 12.0f, 18.0f, 0.0f};
inline const TextStyle MONO_MEDIUM{FontFace::MonoMedium, 12.0f, 18.0f, 0.0f};
inline const TextStyle MONO_MED{FontFace::MonoMedium, 12.0f, 18.0f, 0.0f};
inline const TextStyle MONO_MICRO{FontFace::MonoRegular, 11.0f, 16.0f, 0.0f};
inline TextStyle term(float px) {
    return TextStyle{FontFace::MonoRegular, px, px * 1.52f, 0.0f};
}
}  // namespace ts

struct Palette {
    bool dark = true;
    Color bg, panel, raised, raised_2, bar, hairline, hairline_soft, overlay_border;
    Color text, text_soft, muted, faint, disabled;
    Color accent, accent_ink, accent_soft, accent_line, accent_text;
    Color success, success_soft, success_text, danger, danger_ink, danger_soft, danger_text;
    Color warning, warning_soft, warning_text, focus;
    Color hover, press, input_bg, kbd_bg, scrim, shadow, shadow_soft;
    Color term_bg, term_bg_soft, term_line, term_fg, term_dim, term_faint;
    Color term_green, term_cyan, term_blue, term_yellow, term_red, term_magenta, term_white;
    Color term_sel_bg, term_sel_fg;

    static Palette make(bool dark) {
        Palette p;
        p.dark = dark;
        if (dark) {
            p.bg = Color::hex(0x001B3F);
            p.panel = Color::hex(0x00214D);
            p.raised = Color::hex(0x00295C);
            p.raised_2 = Color::hex(0x002F6C);
            p.bar = Color::hex(0x001430);
            p.hairline = Color::hex(0x8FBCFF).withA(0.20f);
            p.hairline_soft = Color::hex(0x8FBCFF).withA(0.10f);
            p.overlay_border = Color::hex(0x8FBCFF).withA(0.24f);
            p.text = Color::hex(0xF2F7FF);
            p.text_soft = Color::hex(0xC9D9F2);
            p.muted = Color::hex(0x9DB3D6);
            p.faint = Color::hex(0x839CC6);
            p.disabled = Color::hex(0xF2F7FF).withA(0.36f);
            p.accent = Color::hex(0x5AA2FF);
            p.accent_ink = Color::hex(0x001B3F);
            p.accent_soft = Color::hex(0x5AA2FF).withA(0.16f);
            p.accent_line = Color::hex(0x5AA2FF).withA(0.56f);
            p.accent_text = Color::hex(0x8FBCFF);
            p.success = Color::hex(0x4FD6A0);
            p.success_soft = Color::hex(0x4FD6A0).withA(0.14f);
            p.success_text = Color::hex(0x4FD6A0);
            p.danger = Color::hex(0xFF7A7A);
            p.danger_ink = Color::hex(0x2A0808);
            p.danger_soft = Color::hex(0xFF7A7A).withA(0.15f);
            p.danger_text = Color::hex(0xFF8A8A);
            p.warning = Color::hex(0xFFB454);
            p.warning_soft = Color::hex(0xFFB454).withA(0.14f);
            p.warning_text = Color::hex(0xFFB454);
            p.focus = Color::hex(0x8FBCFF);
            p.hover = Color::hex(0x8FBCFF).withA(0.07f);
            p.press = Color::hex(0x8FBCFF).withA(0.12f);
            p.input_bg = Color::hex(0x00173A);
            p.kbd_bg = Color::hex(0x00306A);
            p.scrim = Color::hex(0x000818).withA(0.64f);
            p.shadow = Color::hex(0x000614).withA(0.55f);
            p.shadow_soft = Color::hex(0x000614).withA(0.35f);
        } else {
            p.bg = Color::hex(0xF3F6FB);
            p.panel = Color::hex(0xFFFFFF);
            p.raised = Color::hex(0xF7FAFD);
            p.raised_2 = Color::hex(0xEAF1F9);
            p.bar = Color::hex(0xEAF0F8);
            p.hairline = Color::hex(0xD7E1EE);
            p.hairline_soft = Color::hex(0xE6EDF6);
            p.overlay_border = Color::hex(0x001B3F).withA(0.14f);
            p.text = Color::hex(0x0B1F3A);
            p.text_soft = Color::hex(0x2C4263);
            p.muted = Color::hex(0x4B5E78);
            p.faint = Color::hex(0x5A6D87);
            p.disabled = Color::hex(0x0B1F3A).withA(0.38f);
            p.accent = Color::hex(0x0061FF);
            p.accent_ink = Color::hex(0xFFFFFF);
            p.accent_soft = Color::hex(0xE6F0FF);
            p.accent_line = Color::hex(0x0061FF).withA(0.42f);
            p.accent_text = Color::hex(0x0052D9);
            p.success = Color::hex(0x0F7A4F);
            p.success_soft = Color::hex(0xE4F5ED);
            p.success_text = Color::hex(0x0B6B45);
            p.danger = Color::hex(0xC4322B);
            p.danger_ink = Color::hex(0xFFFFFF);
            p.danger_soft = Color::hex(0xFDECEA);
            p.danger_text = Color::hex(0xB42318);
            p.warning = Color::hex(0xF2A93B);
            p.warning_soft = Color::hex(0xFFF3DE);
            p.warning_text = Color::hex(0x8A5608);
            p.focus = Color::hex(0x0047BF);
            p.hover = Color::hex(0x0B1F3A).withA(0.045f);
            p.press = Color::hex(0x0B1F3A).withA(0.08f);
            p.input_bg = Color::hex(0xFFFFFF);
            p.kbd_bg = Color::hex(0xE8EEF7);
            p.scrim = Color::hex(0x030F24).withA(0.48f);
            p.shadow = Color::hex(0x061836).withA(0.22f);
            p.shadow_soft = Color::hex(0x061836).withA(0.10f);
        }
        // Terminal: the deep-navy "Noche" table, identical in both themes.
        p.term_bg = Color::hex(0x001B3F);
        p.term_bg_soft = Color::hex(0x00214D);
        p.term_line = Color::hex(0x0E3B70);
        p.term_fg = Color::hex(0xE6F0FF);
        p.term_dim = Color::hex(0x8CA5CB);
        p.term_faint = Color::hex(0x6C88B5);
        p.term_green = Color::hex(0x4FD6A0);
        p.term_cyan = Color::hex(0x56D9EA);
        p.term_blue = Color::hex(0x5AA2FF);
        p.term_yellow = Color::hex(0xFFC46B);
        p.term_red = Color::hex(0xFF7A85);
        p.term_magenta = Color::hex(0xB79CFF);
        p.term_white = Color::hex(0xC9D8EE);
        p.term_sel_bg = Color::hex(0x1F4E97);
        p.term_sel_fg = Color::hex(0xFFFFFF);
        return p;
    }

    Palette sidebar() const {
        Palette p = *this;
        p.dark = true;
        p.bg = Color::hex(0x003473);
        p.panel = p.bg;
        p.raised = Color::hex(0x00418A);
        p.raised_2 = p.raised;
        p.bar = Color::hex(0x00214D);
        p.hairline = Color::hex(0xC9DEFF).withA(0.30f);
        p.hairline_soft = Color::hex(0xC9DEFF).withA(0.14f);
        p.overlay_border = Color::hex(0xC9DEFF).withA(0.34f);
        p.text = Color::hex(0xF2F7FF);
        p.text_soft = Color::hex(0xC9DEFF);
        p.muted = Color::hex(0xA9C8F5);
        p.faint = Color::hex(0x8FBCFF);
        p.disabled = Color::hex(0xF2F7FF).withA(0.40f);
        p.accent = Color::hex(0x5AA2FF);
        p.accent_ink = Color::hex(0x001B3F);
        p.accent_soft = Color::hex(0x5AA2FF).withA(0.16f);
        p.accent_line = Color::hex(0x8FBCFF).withA(0.60f);
        p.accent_text = Color::hex(0x8FBCFF);
        p.success = Color::hex(0x4FD6A0);
        p.success_soft = Color::hex(0x4FD6A0).withA(0.16f);
        p.success_text = Color::hex(0x4FD6A0);
        p.danger = Color::hex(0xFF7A7A);
        p.danger_ink = Color::hex(0x2A0808);
        p.danger_soft = Color::hex(0xFF7A7A).withA(0.16f);
        p.danger_text = Color::hex(0xFF8A8A);
        p.warning = Color::hex(0xFFB454);
        p.warning_soft = Color::hex(0xFFB454).withA(0.16f);
        p.warning_text = Color::hex(0xFFB454);
        p.focus = Color::hex(0x8FBCFF);
        p.hover = Color::hex(0xC9DEFF).withA(0.10f);
        p.press = Color::hex(0x00214D);
        p.input_bg = Color::hex(0x00295C);
        p.kbd_bg = Color::hex(0x00306A);
        p.scrim = Color::hex(0x000818).withA(0.64f);
        p.shadow = Color::hex(0x000614).withA(0.55f);
        p.shadow_soft = Color::hex(0x000614).withA(0.35f);
        return p;
    }
};

inline Color brandAzureBright() {
    return Color::hex(0x5AA2FF);
}
