#include "app/app.h"
#include "app/live.h"
#include "platform/platform.h"
#include <QtCore/qnamespace.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <vector>

namespace fs = std::filesystem;

namespace {
std::string clipRead() {
    return platform::clipboardRead();
}
void clipWrite(const std::string& utf8) {
    platform::clipboardWrite(utf8);
}
}  // namespace

bool App::onWheel(float delta) {
    touchActivity();
    (void)delta;
    return false;
}

bool App::onText(const std::string& utf8) {
    touchActivity();
    if (mode != AppMode::Unlocked || overlay != Overlay::None)
        return false;
    if (live)
        return liveOnText(utf8);
    Tab* tab = focusedTerminalTab();
    if (!tab || tab->status != ConnStatus::Connected)
        return false;
    tab->insertText(utf8);
    return true;
}

bool App::onKey(int key, bool ctrl, bool shift, bool alt) {
    touchActivity();
    if (live) {
        if (liveOnKey(key, ctrl, shift, alt))
            return true;
    }
    if (mode != AppMode::Unlocked)
        return false;
    bool command = ctrl || alt;  // AltGr comes through as Ctrl+Alt; only treat pure ctrl chords as shortcuts
    if (ctrl && alt)
        command = false;

    if (overlay != Overlay::None) {
        if (overlay == Overlay::Palette) {
            if (command && !shift && key == 'K') {
                closeOverlay();
                return true;
            }
            if (key == Qt::Key_Up)
                return cmdPalette(*this, "palette:up");
            if (key == Qt::Key_Down)
                return cmdPalette(*this, "palette:down");
            if (key == Qt::Key_Return)
                return cmdPalette(*this, "palette:run");
            if (key == Qt::Key_Tab)
                return true;
        }
        if (command && !shift && key == 'K')
            return false;
        return false;
    }

    // Global shortcuts (overlay == None)
    if (command && !shift && key == 'K') {
        openPalette("search-trigger");
        return true;
    }
    if (ctrl && shift && key == 'N') {
        openHostEditor(std::nullopt, "global");
        return true;
    }
    if (ctrl && shift && key == 'L') {
        lockVault();
        return true;
    }
    if (ctrl && shift && key == 'S') {
        if (!tabs.empty()) {
            if (filesDock || view == MainView::Sftp) {
                filesDock = false;
                view = MainView::Terminal;
            } else {
                filesDock = true;
                view = MainView::Terminal;
            }
        }
        return true;
    }
    if (command && !shift && key == Qt::Key_Comma) {
        openSettings("tool-settings");
        return true;
    }
    if (command && !shift && key == 'B') {
        sidebarCollapsed = !sidebarCollapsed;
        return true;
    }
    if (ctrl && key == Qt::Key_Tab) {
        if (tabs.size() > 1) {
            int cur = activeTab.value_or(-1);
            int idx = 0;
            for (size_t i = 0; i < tabs.size(); ++i)
                if (tabs[i].id == cur)
                    idx = (int)i;
            int next = (idx + (shift ? -1 : 1) + (int)tabs.size()) % (int)tabs.size();
            activateTab(tabs[next].id, 0);
        }
        return true;
    }

    Tab* tab = focusedTerminalTab();
    if (!tab)
        return false;
    if (live)
        return false;

    // Terminal shortcuts and editing (demo).
    if (command && !alt && key == 'C') {
        if (shift) {
            clipWrite(tab->visibleText());
            addToast(ToastKind::Success, "Terminal buffer copied");
        } else {
            tab->interrupt();
        }
        return true;
    }
    if (command && !alt && key == 'V') {
        std::string clip = clipRead();
        std::string clean = sanitizePaste(clip, true);
        if (clean.empty()) {
            addToast(ToastKind::Info, "Nothing to paste yet — copy a buffer or a key first");
            return true;
        }
        tab->insertText(clean);
        return true;
    }
    if (command && key == 'L') {
        tab->lines.clear();
        return true;
    }
    if (ctrl || alt)
        return false;
    if (tab->status != ConnStatus::Connected)
        return false;
    switch (key) {
        case Qt::Key_Return: {
            if (tab->submit())
                closeTab(tab->id);
            return true;
        }
        case Qt::Key_Backspace:
            tab->backspace();
            return true;
        case Qt::Key_Delete:
            tab->del();
            return true;
        case Qt::Key_Left:
            tab->moveLeft();
            return true;
        case Qt::Key_Right:
            tab->moveRight();
            return true;
        case Qt::Key_Home:
            tab->cursor = 0;
            return true;
        case Qt::Key_End:
            tab->cursor = tab->input.size();
            return true;
        case Qt::Key_Up:
            tab->historyPrev();
            return true;
        case Qt::Key_Down:
            tab->historyNext();
            return true;
        case Qt::Key_Tab:
            return true;
        default:
            return false;
    }
}

// ------------------------- resizable layout -------------------------
// Default Files dock width (matches the original side-by-side formula until the divider is dragged).
float App::defaultDockWidth(float windowW) const {
    return std::round(std::clamp(windowW * 0.42f, 480.0f, 600.0f));
}

float App::effectiveSidebarWidth(float windowW) const {
    // Keep at least SIDEBAR_MIN_MAIN_W for the tab strip + main content on narrow windows.
    float maxW = std::clamp(windowW - SIDEBAR_MIN_MAIN_W, SIDEBAR_MIN_W, SIDEBAR_MAX_W);
    return std::clamp(sidebarWidth, SIDEBAR_MIN_W, maxW);
}

float App::clampSidebarWidth(float requested, float windowW) const {
    float maxW = std::clamp(windowW - SIDEBAR_MIN_MAIN_W, SIDEBAR_MIN_W, SIDEBAR_MAX_W);
    return std::round(std::clamp(requested, SIDEBAR_MIN_W, maxW));
}

float App::mainWidthFor(float windowW) const {
    float sideW = sidebarCollapsed ? 0.0f : effectiveSidebarWidth(windowW);
    return std::max(0.0f, windowW - sideW);
}

float App::effectiveDockWidth(float windowW, float mainW) const {
    // The dock stays between DOCK_MIN_W and DOCK_MAX_W, and always leaves the terminal DOCK_MIN_TERMINAL_W.
    float hi = std::min(DOCK_MAX_W, std::max(0.0f, mainW - DOCK_MIN_TERMINAL_W - 1.0f));
    float lo = std::min(DOCK_MIN_W, hi);
    float desired = filesDockWidth > 0.0f ? filesDockWidth : defaultDockWidth(windowW);
    return std::round(std::clamp(desired, lo, std::max(lo, hi)));
}

float App::clampDockWidth(float requested, float mainW) const {
    float hi = std::min(DOCK_MAX_W, std::max(0.0f, mainW - DOCK_MIN_TERMINAL_W - 1.0f));
    float lo = std::min(DOCK_MIN_W, hi);
    return std::round(std::clamp(requested, lo, std::max(lo, hi)));
}

// ------------------------- pointer drags -------------------------
namespace {

// "sftp:row-local:<idx>" / "sftp:row-remote:<idx>" -> side + row index.
bool parseSftpRowHit(const std::string& id, Side& side, int& row) {
    const std::string localPrefix = "sftp:row-local:", remotePrefix = "sftp:row-remote:";
    size_t pos = 0;
    if (id.rfind(localPrefix, 0) == 0) {
        side = Side::Local;
        pos = localPrefix.size();
    } else if (id.rfind(remotePrefix, 0) == 0) {
        side = Side::Remote;
        pos = remotePrefix.size();
    } else
        return false;
    if (pos >= id.size() || id.size() - pos > 6)
        return false;
    int v = 0;
    for (size_t i = pos; i < id.size(); ++i) {
        if (id[i] < '0' || id[i] > '9')
            return false;
        v = v * 10 + (id[i] - '0');
    }
    row = v;
    return true;
}

int rowIndexByName(const std::vector<FileEntry>* list, const std::string& name) {
    if (!list)
        return -1;
    for (size_t i = 0; i < list->size(); ++i)
        if ((*list)[i].name == name)
            return (int)i;
    return -1;
}

}  // namespace

void App::updateSftpDragTarget() {
    SftpDrag& d = sftp.drag;
    int dst = 1 - (int)d.source;
    d.target = (Side)dst;
    d.targetValid = false;
    d.targetFolder = -1;
    // The source entry must still exist (a refresh may have reordered the listing mid-drag).
    const std::vector<FileEntry>* src = d.source == Side::Local ? sftp.localEntries() : sftp.remoteEntries();
    int row = rowIndexByName(src, d.name);
    if (row < 0)
        return;
    d.row = row;
    if (!sftpPaneAreaValid[dst] || !sftpPaneArea[dst].contains(d.x, d.y))
        return;
    d.targetValid = true;
    for (const auto& r : sftpRows[dst]) {
        if (r.folder && r.rect.contains(d.x, d.y)) {
            d.targetFolder = r.index;
            break;
        }
    }
}

// OS file drags only target the visible Remote pane (full SFTP view or docked Files panel).
bool App::updateExternalSftpDrop(float x, float y) {
    SftpExternalDrag& d = sftp.externalDrag;
    d.active = true;
    d.targetValid = false;
    d.targetFolder = -1;
    if (mode != AppMode::Unlocked || overlay != Overlay::None || updater.restartConfirm)
        return false;
    const int remote = (int)Side::Remote;
    if (!sftpPaneAreaValid[remote] || !sftpPaneArea[remote].contains(x, y))
        return false;
    d.targetValid = true;
    for (const auto& r : sftpRows[remote]) {
        if (r.folder && r.rect.contains(x, y)) {
            d.targetFolder = r.index;
            break;
        }
    }
    return true;
}

void App::clearExternalSftpDrop() {
    sftp.externalDrag.reset();
}

bool App::dropExternalSftpFiles(float x, float y, const std::vector<std::string>& paths) {
    const bool overTarget = updateExternalSftpDrop(x, y);
    const int folderRow = sftp.externalDrag.targetValid ? sftp.externalDrag.targetFolder : -1;
    clearExternalSftpDrop();
    if (!overTarget)
        return false;
    auto fileName = [](const fs::path& p) {
        auto u = p.filename().u8string();
        return std::string((const char*)u.data(), u.size());
    };
    std::vector<std::string> files;
    for (const std::string& raw : paths) {
        if (raw.empty())
            continue;
        const fs::path p = fs::u8path(raw);
        std::error_code ec;
        const fs::file_status st = fs::status(p, ec);
        if (ec || st.type() == fs::file_type::not_found || st.type() == fs::file_type::none) {
            addToast(ToastKind::Danger, "Couldn't upload: file not found: " + fileName(p));
            continue;
        }
        if (st.type() == fs::file_type::directory) {
            addToast(ToastKind::Info, "Folder transfer isn't supported yet.");
            continue;
        }
        if (!fs::is_regular_file(st)) {
            addToast(ToastKind::Danger, "Couldn't upload: not a regular file: " + fileName(p));
            continue;
        }
        std::ifstream probe(p, std::ios::binary);
        if (!probe) {
            addToast(ToastKind::Danger, "Couldn't upload: can't read file: " + fileName(p));
            continue;
        }
        files.push_back(raw);
    }
    if (files.empty())
        return false;
    sftp.pendingExternalUploads = std::move(files);
    dispatch(sftpExternalDropCommandId(folderRow));
    return true;
}

bool App::onRightClick(float x, float y, const std::string& hitId) {
    touchActivity();
    if (mode != AppMode::Unlocked || updater.restartConfirm)
        return false;
    if (overlay == Overlay::TabMenu) {
        closeOverlay();
        return true;
    }
    if (overlay != Overlay::None)
        return false;
    int tid = -1;
    try {
        if (hitId.rfind("tab:", 0) == 0)
            tid = std::stoi(hitId.substr(4));
        else if (hitId.rfind("tab-close:", 0) == 0)
            tid = std::stoi(hitId.substr(10));
    } catch (...) {
        tid = -1;
    }
    if (tid >= 0 && tabById(tid)) {
        openTabMenu(tid, x, y);
        return true;
    }
    return false;
}

void App::onMouseDown(float x, float y, const std::string& hitId, bool doubleClick) {
    touchActivity();
    // A fresh press always starts clean, so a missed release (Alt+Tab, focus loss) can never stick.
    sftp.drag.reset();
    sftp.externalDrag.reset();
    shellDrag = ShellDrag::None;
    if (mode != AppMode::Unlocked || overlay != Overlay::None || updater.restartConfirm)
        return;  // overlays and auth screens win over shell drags

    if (hitId == "sidebar:resize") {
        if (doubleClick) {
            sidebarWidth = metrics::SIDEBAR_W;  // double-click restores the default width
            return;
        }
        shellDrag = ShellDrag::Sidebar;
        dragStartX = x;
        dragStartWidth = effectiveSidebarWidth(viewportW);
        dragStoredWidth = sidebarWidth;
        return;
    }
    if (hitId == "files-dock:resize") {
        if (doubleClick) {
            filesDockWidth = 0.0f;  // double-click restores the automatic 42% width
            return;
        }
        shellDrag = ShellDrag::Dock;
        dragStartX = x;
        dragStartWidth = effectiveDockWidth(viewportW, mainWidthFor(viewportW));
        dragStoredWidth = filesDockWidth;
        return;
    }

    // SFTP file rows: arm a drag, but only promote it once the pointer travels past the threshold.
    Side side = Side::Local;
    int row = -1;
    if (doubleClick || !parseSftpRowHit(hitId, side, row))
        return;
    const std::vector<FileEntry>* list = side == Side::Local ? sftp.localEntries() : sftp.remoteEntries();
    if (!list || row < 0 || row >= (int)list->size())
        return;
    const FileEntry& e = (*list)[(size_t)row];
    SftpDrag& d = sftp.drag;
    d.phase = SftpDragPhase::Pending;
    d.source = side;
    d.row = row;
    d.name = e.name;
    d.kind = e.kind;
    d.startX = d.x = x;
    d.startY = d.y = y;
    d.target = side == Side::Local ? Side::Remote : Side::Local;
}

void App::onMouseMove(float x, float y) {
    touchActivity();
    if (shellDrag == ShellDrag::Sidebar) {
        sidebarWidth = clampSidebarWidth(dragStartWidth + (x - dragStartX), viewportW);
        return;
    }
    if (shellDrag == ShellDrag::Dock) {
        // The dock sits on the right, so dragging the divider left widens it.
        filesDockWidth = clampDockWidth(dragStartWidth - (x - dragStartX), mainWidthFor(viewportW));
        return;
    }
    SftpDrag& d = sftp.drag;
    if (d.phase == SftpDragPhase::None)
        return;
    if (overlay != Overlay::None || updater.restartConfirm) {
        d.reset();
        return;
    }
    d.x = x;
    d.y = y;
    if (d.phase == SftpDragPhase::Pending) {
        float dx = x - d.startX, dy = y - d.startY;
        if (dx * dx + dy * dy < SFTP_DRAG_THRESHOLD * SFTP_DRAG_THRESHOLD)
            return;
        d.phase = SftpDragPhase::Dragging;
    }
    updateSftpDragTarget();
}

bool App::onMouseUp(float x, float y) {
    touchActivity();
    if (shellDrag != ShellDrag::None) {
        shellDrag = ShellDrag::None;  // finishing a resize is never a click
        return true;
    }
    SftpDrag& d = sftp.drag;
    if (d.phase == SftpDragPhase::None)
        return false;
    if (d.phase == SftpDragPhase::Pending) {
        d.reset();
        return false;  // no drag happened: let the normal row click / double-click dispatch run
    }
    // Resolve the drop at the release point; only the opposite pane accepts it.
    d.x = x;
    d.y = y;
    if (mode == AppMode::Unlocked && overlay == Overlay::None && !updater.restartConfirm)
        updateSftpDragTarget();
    else
        d.targetValid = false;
    const Side from = d.source;
    const std::string name = d.name;
    const FileKind kind = d.kind;
    const bool dropped = d.targetValid;
    const int folderRow = d.targetValid ? d.targetFolder : -1;
    d.reset();
    if (!dropped)
        return true;  // released on the source pane or outside a pane: cancel, and swallow any click
    if (kind == FileKind::Dir) {
        addToast(ToastKind::Info, "Folder transfer isn't supported yet.");
        return true;
    }
    const std::vector<FileEntry>* src = from == Side::Local ? sftp.localEntries() : sftp.remoteEntries();
    int row = rowIndexByName(src, name);
    if (row < 0)
        return true;
    dispatch(sftpDropCommandId(from, row, folderRow));
    return true;
}

bool App::cancelDrag() {
    if (shellDrag != ShellDrag::None) {
        // Escape during a resize puts the handle back where it was before the press.
        if (shellDrag == ShellDrag::Sidebar)
            sidebarWidth = dragStoredWidth;
        else
            filesDockWidth = dragStoredWidth;
        shellDrag = ShellDrag::None;
        return true;
    }
    if (sftp.drag.phase != SftpDragPhase::None) {
        sftp.drag.reset();
        return true;
    }
    if (sftp.externalDrag.active) {
        sftp.externalDrag.reset();
        return true;
    }
    return false;
}
