// Small helpers shared by the immediate-mode UI screens/overlays.
#pragma once
#include "core/text_util.h"
#include "ui/ui.h"
#include <optional>
#include <string>

namespace cppterm::ui {

using cppterm::compareIgnoreCase;
using cppterm::containsIgnoreCase;
using cppterm::equalsIgnoreCase;
using cppterm::lowerAscii;
using cppterm::trim;

// Wrapped text height; empty text or non-positive width has zero height.
float wrapH(Gfx& g, const std::string& s, const TextStyle& st, float w);

// Clamp a hit rect to a scrolling viewport so clipped rows are not clickable.
void hitClipped(Ui& ui, const std::string& id, Rect r, Rect vp);
// Keep only the visible part of hits registered after `mark` inside a scroll viewport.
void clipScrollHits(Ui& ui, size_t mark, Rect viewport);

// Rounded panel fills that keep only the corners touching a rounded dialog corner round.
void fillRoundLeft(Gfx& g, Rect r, float rad, Color c);
void fillRoundRight(Gfx& g, Rect r, float rad, Color c);
void fillRoundBottom(Gfx& g, Rect r, float rad, Color c);

// Height of a switch row: label + optional wrapping help text.
float switchRowHeight(Gfx& g, const std::string& help, float w);

// Strict decimal parsing used by form/query inputs.
bool parsePort(const std::string& raw, int& out);
std::optional<int> parsePort(const std::string& raw);
std::optional<int> parseIndex(const std::string& raw);

}  // namespace cppterm::ui
