// Qt implementation of platform.h: native clipboard, paths, system theme, file dialogs, URLs, IME.
#include "platform/platform.h"
#include <QClipboard>
#include <QGuiApplication>
#include <QStyleHints>
#include <QPalette>
#include <QStandardPaths>
#include <QFileDialog>
#include <QDesktopServices>
#include <QUrl>
#include <QDir>
#include <QString>
#include <QStringList>
#include <QtGlobal>
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwmapi.h>
#endif

namespace platform {

static QString qstr(const std::string& s) {
    return QString::fromUtf8(s.data(), (int)s.size());
}
static std::string utf8(const QString& s) {
    QByteArray b = s.toUtf8();
    return std::string(b.data(), (size_t)b.size());
}

std::string clipboardRead() {
    if (QClipboard* cb = QGuiApplication::clipboard())
        return utf8(cb->text());
    return "";
}
void clipboardWrite(const std::string& utf8Text) {
    if (QClipboard* cb = QGuiApplication::clipboard())
        cb->setText(qstr(utf8Text));
}

std::string homeDir() {
    QString h = QDir::homePath();
    return utf8(QDir::toNativeSeparators(h));
}
std::string documentsDir() {
    QString d = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    if (d.isEmpty())
        d = QDir::homePath();
    return utf8(QDir::toNativeSeparators(d));
}
std::string localAppDataDir() {
    // Mirrors the Rust layout: %LOCALAPPDATA%\CppTerm on Windows, ~/.local/share/CppTerm on Linux,
    // ~/Library/Application Support/CppTerm on macOS.
    QString d = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (d.isEmpty())
        d = QDir::homePath() + "/.cppterm";
    return utf8(QDir::toNativeSeparators(d));
}
bool systemPrefersDark() {
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    if (QStyleHints* sh = QGuiApplication::styleHints()) {
        Qt::ColorScheme cs = sh->colorScheme();
        if (cs == Qt::ColorScheme::Dark)
            return true;
        if (cs == Qt::ColorScheme::Light)
            return false;
    }
#endif
    // Qt < 6.5 has no cross-platform colorScheme(); fall back to the default palette's window color.
    const QColor w = QGuiApplication::palette().color(QPalette::Window);
    return w.lightness() < 128;
}

static QString filterText(const std::vector<std::pair<std::string, std::string>>& filters) {
    QStringList parts;
    for (auto& f : filters)
        parts << qstr(f.first + " (" + f.second + ")");
    parts << "All files (*)";
    return parts.join(";;");
}

std::string chooseOpenFile(const std::string& title, const std::vector<std::pair<std::string, std::string>>& filters) {
    QString f = QFileDialog::getOpenFileName(
        nullptr, qstr(title), QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation), filterText(filters));
    return f.isEmpty() ? "" : utf8(QDir::toNativeSeparators(f));
}
std::string chooseSaveFile(const std::string& title, const std::string& defaultName,
                           const std::vector<std::pair<std::string, std::string>>& filters) {
    QString start = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + "/" + qstr(defaultName);
    QString f = QFileDialog::getSaveFileName(nullptr, qstr(title), start, filterText(filters));
    return f.isEmpty() ? "" : utf8(QDir::toNativeSeparators(f));
}
bool openUrl(const std::string& url) {
    return QDesktopServices::openUrl(QUrl(qstr(url)));
}
std::string pathSeparator() {
    return QDir::separator() == '\\' ? "\\" : "/";
}

void styleNativeTitleBar(void* nativeHandle, unsigned captionRgb, unsigned textRgb, bool dark) {
#ifdef Q_OS_WIN
    HWND hwnd = reinterpret_cast<HWND>(nativeHandle);
    if (!hwnd)
        return;
    // DWMWA_USE_IMMERSIVE_DARK_MODE = 20 (Windows 10 20H1+); 19 was the pre-release attribute.
    BOOL useDark = dark ? TRUE : FALSE;
    if (FAILED(DwmSetWindowAttribute(hwnd, 20, &useDark, sizeof(useDark))))
        DwmSetWindowAttribute(hwnd, 19, &useDark, sizeof(useDark));
    // Windows 11 22000+: DWMWA_BORDER_COLOR=34, DWMWA_CAPTION_COLOR=35, DWMWA_TEXT_COLOR=36.
    // Older Windows returns E_INVALIDARG and keeps the default caption bar.
    COLORREF cap = RGB((captionRgb >> 16) & 0xFF, (captionRgb >> 8) & 0xFF, captionRgb & 0xFF);
    COLORREF txt = RGB((textRgb >> 16) & 0xFF, (textRgb >> 8) & 0xFF, textRgb & 0xFF);
    DwmSetWindowAttribute(hwnd, 35, &cap, sizeof(cap));
    DwmSetWindowAttribute(hwnd, 36, &txt, sizeof(txt));
    DwmSetWindowAttribute(hwnd, 34, &cap, sizeof(cap));
#else
    (void)nativeHandle;
    (void)captionRgb;
    (void)textRgb;
    (void)dark;
#endif
}

}  // namespace platform
