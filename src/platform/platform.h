// Small OS-integration surface used by the UI and live layer, implemented with Qt in
// src/platform/qt/platform_qt.cpp (clipboard, paths, theme, dialogs, URLs, native title bar).
#pragma once
#include <string>
#include <vector>
#include <utility>

namespace platform {

std::string clipboardRead();
void clipboardWrite(const std::string& utf8);

std::string homeDir();
std::string documentsDir();
std::string localAppDataDir();
bool systemPrefersDark();

// Native file dialogs. filters: pairs of (description, glob patterns e.g. "*.rustyterm *.json").
// Return an empty string when cancelled/unavailable.
std::string chooseOpenFile(const std::string& title, const std::vector<std::pair<std::string, std::string>>& filters);
std::string chooseSaveFile(const std::string& title, const std::string& defaultName,
                           const std::vector<std::pair<std::string, std::string>>& filters);

bool openUrl(const std::string& url);
std::string pathSeparator();

// Colour the native window caption bar (Windows 11 DWM; no-op elsewhere / on older Windows).
// captionRgb/textRgb are 0xRRGGBB. dark=true requests light caption glyphs.
void styleNativeTitleBar(void* nativeHandle, unsigned captionRgb, unsigned textRgb, bool dark);

}  // namespace platform
