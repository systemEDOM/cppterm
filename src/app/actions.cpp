#include "app/app.h"
#include "app/live.h"
#include "platform/platform.h"
#include <QtCore/qnamespace.h>
#include <algorithm>
#include <vector>

namespace {
std::string clipRead() {
    return platform::clipboardRead();
}
void clipWrite(const std::string& utf8) {
    platform::clipboardWrite(utf8);
}
}  // namespace

bool App::onWheel(float delta) {
    (void)delta;
    return false;
}

bool App::onText(const std::string& utf8) {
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
