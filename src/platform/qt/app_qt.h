// Reusable Qt 6 canvas / controller shared by the desktop front-end and the GUI self-test.
// Renders the CppTerm immediate-mode UI through QPainter on either a raster QWidget or a
// GPU-backed QOpenGLWidget, and maps native Qt input events onto App/Ui.
#pragma once
#include "app/app.h"
#include "app/live.h"
#include "platform/platform.h"

#include <QApplication>
#include <QWidget>
#include <QOpenGLWidget>
#include <QPainter>
#include <QVariantAnimation>
#include <QEasingCurve>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDragLeaveEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QUrl>
#include <QInputMethodEvent>
#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QStringList>
#include <chrono>
#include <cmath>
#include <memory>

namespace cppterm::qt {

inline const char* const SCENES[] = {"onboarding",
                                     "onboarding-errors",
                                     "locked",
                                     "locked-error",
                                     "workspace",
                                     "empty-session",
                                     "empty-hosts",
                                     "split",
                                     "sftp",
                                     "sftp-empty",
                                     "host-editor",
                                     "host-editor-new",
                                     "host-editor-errors",
                                     "keychain",
                                     "keychain-generate",
                                     "known-host",
                                     "known-host-confirm",
                                     "host-key",
                                     "host-key-mismatch",
                                     "snippets",
                                     "forwarding",
                                     "import",
                                     "import-file",
                                     "import-preview",
                                     "import-done",
                                     "export-ready",
                                     "export-plain",
                                     "settings",
                                     "forwarding-new",
                                     "keychain-import",
                                     "palette",
                                     "palette-connect",
                                     "light"};

inline double monoNow() {
    using namespace std::chrono;
    static auto start = steady_clock::now();
    return duration<double>(steady_clock::now() - start).count();
}

inline std::string findAssetsDir() {
    QStringList candidates;
    const QString appDir = QCoreApplication::applicationDirPath();
    candidates << appDir + "/assets" << appDir + "/../Resources/assets" << appDir + "/../assets"
               << appDir + "/../../assets" << appDir + "/../../../assets" << QDir::currentPath() + "/assets";
    for (const QString& c : candidates) {
        if (QFileInfo::exists(c + "/fonts/Montserrat-Bold.ttf"))
            return QDir(c).absolutePath().toStdString();
    }
    return "assets";
}

struct CanvasController {
    App* app = nullptr;
    Ui* ui = nullptr;
    Gfx* gfx = nullptr;
    QWidget* w = nullptr;
    float mx = -10000.0f, my = -10000.0f;
    bool leftDown = false;
    Overlay prevOverlay = Overlay::None;
    int prevToastCount = 0;
    int overlayStarts = 0;
    int toastStarts = 0;
    int renderCount = 0;
    std::unique_ptr<QVariantAnimation> overlayAnim;
    std::unique_ptr<QVariantAnimation> toastAnim;

    void init(App* a, Ui* u, Gfx* g, QWidget* widget) {
        app = a;
        ui = u;
        gfx = g;
        w = widget;
        prevOverlay = app->overlay;
        prevToastCount = (int)app->toasts.size();
        overlayAnim = std::make_unique<QVariantAnimation>();
        overlayAnim->setDuration(170);
        overlayAnim->setStartValue(0.0);
        overlayAnim->setEndValue(1.0);
        overlayAnim->setEasingCurve(QEasingCurve::OutCubic);
        QObject::connect(overlayAnim.get(), &QVariantAnimation::valueChanged, [this](const QVariant& v) {
            ui->overlayAnim = (float)v.toDouble();
            if (w)
                w->update();
        });
        toastAnim = std::make_unique<QVariantAnimation>();
        toastAnim->setDuration(200);
        toastAnim->setStartValue(0.0);
        toastAnim->setEndValue(1.0);
        toastAnim->setEasingCurve(QEasingCurve::OutCubic);
        QObject::connect(toastAnim.get(), &QVariantAnimation::valueChanged, [this](const QVariant& v) {
            ui->toastAnim = (float)v.toDouble();
            if (w)
                w->update();
        });
    }

    void startOverlayIn() {
        ++overlayStarts;
        ui->overlayAnim = 0.0f;
        overlayAnim->stop();
        overlayAnim->setStartValue(0.0);
        overlayAnim->setEndValue(1.0);
        overlayAnim->start();
    }
    void startToastIn() {
        ++toastStarts;
        ui->toastAnim = 0.0f;
        toastAnim->stop();
        toastAnim->setStartValue(0.0);
        toastAnim->setEndValue(1.0);
        toastAnim->start();
    }

    void syncTransitions() {
        if (app->overlay != prevOverlay) {
            // Context menus should appear instantly rather than fading in like modal dialogs.
            if (app->overlay != Overlay::None && app->overlay != Overlay::TabMenu)
                startOverlayIn();
            else {
                overlayAnim->stop();
                ui->overlayAnim = 1.0f;
            }
            prevOverlay = app->overlay;
        }
        int tc = (int)app->toasts.size();
        if (tc > prevToastCount)
            startToastIn();
        else if (tc == 0) {
            toastAnim->stop();
            ui->toastAnim = 1.0f;
        }
        prevToastCount = tc;
    }

    void afterUserAction() {
        syncTransitions();
        if (w)
            w->update();
    }

    void render(QPainter& p, int logicalW, int logicalH) {
        if (logicalW <= 0 || logicalH <= 0)
            return;
        ++renderCount;
        gfx->beginFrameQt(&p, logicalW, logicalH, 1.0f);
        ui->beginFrame(*gfx, app->colors(), mx, my);
        app->paint(*ui);
        ui->endFrame();
        gfx->endFrameQt();
    }

    void tick() {
        bool changed = app->tick(monoNow());
        syncTransitions();
        updateCursor();
        if (changed && w)
            w->update();
    }

    // Resize handles and active drags own the cursor; otherwise text cursor over focusable inputs,
    // resize cursor over splitter hits, arrow everywhere else.
    void updateCursor() {
        if (!w)
            return;
        if (app->sftp.externalDrag.active)
            return;  // the OS owns the drag cursor while an external file drop hovers
        Qt::CursorShape shape = Qt::ArrowCursor;
        if (app->shellDrag != ShellDrag::None) {
            shape = Qt::SizeHorCursor;
        } else if (app->sftp.drag.active()) {
            shape = app->sftp.drag.targetValid ? Qt::DragCopyCursor : Qt::ClosedHandCursor;
        } else {
            for (auto it = ui->prevHits.rbegin(); it != ui->prevHits.rend(); ++it) {
                if (it->rect.contains(mx, my)) {
                    if (it->cursor == UiCursor::ResizeH)
                        shape = Qt::SizeHorCursor;
                    else if (it->focusable)
                        shape = Qt::IBeamCursor;
                    break;
                }
            }
        }
        if (w->cursor().shape() != shape)
            w->setCursor(shape);
    }

    // ---- OS file drags (Explorer/Finder) ----
    bool mimeHasLocalFiles(const QMimeData* mime) const {
        if (!mime || !mime->hasUrls())
            return false;
        for (const QUrl& url : mime->urls())
            if (url.isLocalFile() && !url.toLocalFile().isEmpty())
                return true;
        return false;
    }
    std::vector<std::string> localPathsFromMime(const QMimeData* mime) const {
        std::vector<std::string> out;
        if (!mime || !mime->hasUrls())
            return out;
        for (const QUrl& url : mime->urls()) {
            if (!url.isLocalFile())
                continue;
            const QByteArray u8 = url.toLocalFile().toUtf8();
            if (!u8.isEmpty())
                out.emplace_back(u8.constData(), (size_t)u8.size());
        }
        return out;
    }
    void externalDragHover(QDragMoveEvent* e, bool isEnter) {
        if (!app) {
            e->ignore();
            return;
        }
        if (!mimeHasLocalFiles(e->mimeData())) {
            app->clearExternalSftpDrop();
            e->ignore();
            updateCursor();
            if (w)
                w->update();
            return;
        }
        mx = (float)e->position().x();
        my = (float)e->position().y();
        const bool over = app->updateExternalSftpDrop(mx, my);
        if (over || isEnter) {
            // Accepting dragEnter keeps dragMove events coming when the pointer later enters the
            // Remote pane; invalid moves are ignored so the OS shows a no-drop cursor.
            e->setDropAction(Qt::CopyAction);
            e->accept();
        } else
            e->ignore();
        if (w)
            w->update();
    }
    void dragEnter(QDragEnterEvent* e) { externalDragHover(e, true); }
    void dragMove(QDragMoveEvent* e) { externalDragHover(e, false); }
    void dragLeave(QDragLeaveEvent* e) {
        (void)e;
        if (app)
            app->clearExternalSftpDrop();
        updateCursor();
        if (w)
            w->update();
    }
    void drop(QDropEvent* e) {
        bool accepted = false;
        if (app) {
            mx = (float)e->position().x();
            my = (float)e->position().y();
            const std::vector<std::string> paths = localPathsFromMime(e->mimeData());
            accepted = !paths.empty() && app->dropExternalSftpFiles(mx, my, paths);
        }
        if (accepted) {
            e->setDropAction(Qt::CopyAction);
            e->accept();
        } else
            e->ignore();
        updateCursor();
        afterUserAction();
    }

    void mouseMove(QMouseEvent* e) {
        mx = (float)e->position().x();
        my = (float)e->position().y();
        std::string oldHot = ui->hot;
        ui->mouseMove(mx, my);
        app->onMouseMove(mx, my);
        updateCursor();
        if (ui->hot != oldHot || leftDown || app->shellDrag != ShellDrag::None || app->sftp.drag.active())
            w->update();
    }
    void mousePress(QMouseEvent* e, QWidget* widget) {
        widget->setFocus(Qt::MouseFocusReason);
        mx = (float)e->position().x();
        my = (float)e->position().y();
        if (e->button() == Qt::RightButton) {
            ui->mouseMove(mx, my);
            const std::string hit = ui->hitAt(mx, my);
            if (app->onRightClick(mx, my, hit))
                afterUserAction();
            updateCursor();
            return;
        }
        if (e->button() != Qt::LeftButton)
            return;
        leftDown = true;
        ui->mouseMove(mx, my);
        ui->mouseDown(mx, my);
        app->onMouseDown(mx, my, ui->active, e->type() == QEvent::MouseButtonDblClick);
        updateCursor();
        w->update();
    }
    void mouseRelease(QMouseEvent* e) {
        if (e->button() != Qt::LeftButton)
            return;
        mx = (float)e->position().x();
        my = (float)e->position().y();
        leftDown = false;
        std::string clicked;
        ui->mouseUp(mx, my, clicked);
        bool dragConsumed = app->onMouseUp(mx, my);
        if (!clicked.empty() && !dragConsumed)
            app->dispatch(clicked);
        updateCursor();
        afterUserAction();
    }
    // Window lost focus mid-gesture (Alt+Tab, native dialog): never leave a drag or press behind.
    void focusLost() {
        leftDown = false;
        const bool hadExternal = app->sftp.externalDrag.active;
        app->clearExternalSftpDrop();
        if (app->cancelDrag() || hadExternal) {
            ui->active.clear();
            updateCursor();
            afterUserAction();
        }
    }
    void wheel(QWheelEvent* e) {
        mx = (float)e->position().x();
        my = (float)e->position().y();
        ui->mouseMove(mx, my);
        float delta = (float)e->angleDelta().y() / 120.0f * 56.0f;
        bool changed = ui->onWheel(delta);
        if (!changed)
            changed = app->onWheel(delta);
        if (changed)
            w->update();
    }
    void keyPress(QKeyEvent* e) {
        const Qt::KeyboardModifiers mods = e->modifiers();
        bool ctrl = (mods & (Qt::ControlModifier | Qt::MetaModifier)) != 0;
        bool shift = (mods & Qt::ShiftModifier) != 0;
        bool alt = (mods & Qt::AltModifier) != 0;
        // AltGr arrives as Ctrl+Alt on Windows; if it produces printable text, treat it as typing.
        const QString text = e->text();
        const bool printable = !text.isEmpty() && text.at(0).isPrint();
        const bool altGr = ctrl && alt && printable;
        int key = e->key();
        if (key == Qt::Key_Enter)
            key = Qt::Key_Return;
        else if (key == Qt::Key_Backtab)
            key = Qt::Key_Tab;
        const bool cmd = ctrl && !altGr;
        const std::string focus = ui->focus;

        // Clipboard / editing shortcuts for focused text inputs.
        if (ui->focusedInput()) {
            const bool editKey = !alt || altGr;
            if (cmd) {
                if (key == Qt::Key_V) {
                    std::string clip = platform::clipboardRead();
                    if (!clip.empty()) {
                        ui->insertFocused(clip);
                        afterUserAction();
                    }
                    return;
                }
                if (key == Qt::Key_C) {
                    std::string sel = ui->selectedFocusedText();
                    if (!sel.empty()) {
                        platform::clipboardWrite(sel);
                        afterUserAction();
                    }
                    return;
                }
                if (key == Qt::Key_X) {
                    std::string sel = ui->selectedFocusedText();
                    if (!sel.empty()) {
                        platform::clipboardWrite(sel);
                        ui->deleteFocusedSelection();
                        afterUserAction();
                    }
                    return;
                }
                if (key == Qt::Key_A) {
                    ui->selectAllFocused();
                    afterUserAction();
                    return;
                }
                if (key == Qt::Key_Z || key == Qt::Key_Y)
                    return;  // no undo stack; swallow instead of typing control chars
            }
            if (editKey) {
                bool handled = false;
                bool changed = false;
                if (key == Qt::Key_Left) {
                    handled = true;
                    changed = ui->moveFocusedCaret(ctrl ? CaretMove::WordLeft : CaretMove::Left, shift);
                } else if (key == Qt::Key_Right) {
                    handled = true;
                    changed = ui->moveFocusedCaret(ctrl ? CaretMove::WordRight : CaretMove::Right, shift);
                } else if (key == Qt::Key_Home) {
                    handled = true;
                    CaretMove mv = (ctrl && ui->focusedInputIsMultiline()) ? CaretMove::DocStart : CaretMove::Home;
                    changed = ui->moveFocusedCaret(mv, shift);
                } else if (key == Qt::Key_End) {
                    handled = true;
                    CaretMove mv = (ctrl && ui->focusedInputIsMultiline()) ? CaretMove::DocEnd : CaretMove::End;
                    changed = ui->moveFocusedCaret(mv, shift);
                } else if (key == Qt::Key_Up || key == Qt::Key_Down) {
                    // Single-line inputs leave Up/Down alone (palette result navigation still needs them).
                    if (ui->focusedInputIsMultiline()) {
                        handled = true;
                        changed = ui->moveFocusedCaret(key == Qt::Key_Up ? CaretMove::Up : CaretMove::Down, shift);
                    }
                } else if (key == Qt::Key_Backspace) {
                    handled = true;
                    changed = ctrl ? ui->deleteWordBackFocused() : ui->backspaceFocused();
                } else if (key == Qt::Key_Delete) {
                    handled = true;
                    changed = ctrl ? ui->deleteWordForwardFocused() : ui->deleteFocused();
                }
                if (handled) {
                    if (changed)
                        afterUserAction();
                    return;
                }
            }
        }

        if (printable && !cmd && (!alt || altGr)) {
            QByteArray u8 = text.toUtf8();
            std::string s(u8.data(), (size_t)u8.size());
            if (ui->focusedInput())
                ui->insertFocused(s);
            else
                app->onText(s);
            afterUserAction();
            return;
        }
        if (key == Qt::Key_Return || key == Qt::Key_Enter) {
            if (!focus.empty() && focus.rfind("terminal:", 0) != 0)
                app->dispatch("submit:" + focus);
            else
                app->onKey(Qt::Key_Return, ctrl, shift, alt);
            afterUserAction();
            return;
        }
        if (key == Qt::Key_Escape) {
            if (app->cancelDrag()) {
                // Escape cancels an in-flight resize / SFTP drag without firing the press as a click.
                ui->active.clear();
                updateCursor();
                afterUserAction();
                return;
            }
            if (app->updater.restartConfirm) {
                app->updater.restartConfirm = false;
                app->updater.pendingSessions = 0;
            } else if (app->overlay != Overlay::None) {
                app->closeOverlay();
                ui->focus.clear();
            } else if (!focus.empty() && focus.rfind("terminal:", 0) != 0)
                ui->focus.clear();
            else
                app->onKey(Qt::Key_Escape, ctrl, shift, alt);
            afterUserAction();
            return;
        }
        if (app->onKey(key, ctrl, shift, alt))
            afterUserAction();
    }
    void inputMethod(QInputMethodEvent* e) {
        if (e->commitString().isEmpty())
            return;
        QByteArray u8 = e->commitString().toUtf8();
        std::string s(u8.data(), (size_t)u8.size());
        if (ui->focusedInput())
            ui->insertFocused(s);
        else
            app->onText(s);
        afterUserAction();
    }
};

#define CPPTERM_CANVAS_EVENTS(CanvasType)                  \
    void mouseMoveEvent(QMouseEvent* e) override {         \
        ctl.mouseMove(e);                                  \
    }                                                      \
    void mousePressEvent(QMouseEvent* e) override {        \
        ctl.mousePress(e, this);                           \
    }                                                      \
    void mouseDoubleClickEvent(QMouseEvent* e) override {  \
        ctl.mousePress(e, this);                           \
    }                                                      \
    void mouseReleaseEvent(QMouseEvent* e) override {      \
        ctl.mouseRelease(e);                               \
    }                                                      \
    void dragEnterEvent(QDragEnterEvent* e) override {     \
        ctl.dragEnter(e);                                  \
    }                                                      \
    void dragMoveEvent(QDragMoveEvent* e) override {       \
        ctl.dragMove(e);                                   \
    }                                                      \
    void dragLeaveEvent(QDragLeaveEvent* e) override {     \
        ctl.dragLeave(e);                                  \
    }                                                      \
    void dropEvent(QDropEvent* e) override {               \
        ctl.drop(e);                                       \
    }                                                      \
    void wheelEvent(QWheelEvent* e) override {             \
        ctl.wheel(e);                                      \
    }                                                      \
    void keyPressEvent(QKeyEvent* e) override {            \
        ctl.keyPress(e);                                   \
    }                                                      \
    void inputMethodEvent(QInputMethodEvent* e) override { \
        ctl.inputMethod(e);                                \
    }                                                      \
    void focusInEvent(QFocusEvent* e) override {           \
        QWidget::focusInEvent(e);                          \
        update();                                          \
    }                                                      \
    void focusOutEvent(QFocusEvent* e) override {          \
        QWidget::focusOutEvent(e);                         \
        ctl.focusLost();                                   \
        update();                                          \
    }

class RasterCanvas : public QWidget {
public:
    CanvasController ctl;
    RasterCanvas(App& app, Ui& ui, Gfx& gfx) {
        setWindowTitle("CppTerm");
        setMouseTracking(true);
        setAcceptDrops(true);
        setFocusPolicy(Qt::StrongFocus);
        setAttribute(Qt::WA_InputMethodEnabled, true);
        setAttribute(Qt::WA_OpaquePaintEvent, true);
        setMinimumSize(960, 600);
        resize(1280, 800);
        ctl.init(&app, &ui, &gfx, this);
    }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        ctl.render(p, width(), height());
    }
    QImage grabFrame() { return grab().toImage(); }
    CPPTERM_CANVAS_EVENTS(RasterCanvas)
};

class GlCanvas : public QOpenGLWidget {
public:
    CanvasController ctl;
    bool presented = false;  // true once the compositor actually swapped a frame
    GlCanvas(App& app, Ui& ui, Gfx& gfx) {
        setWindowTitle("CppTerm");
        setMouseTracking(true);
        setAcceptDrops(true);
        setFocusPolicy(Qt::StrongFocus);
        setAttribute(Qt::WA_InputMethodEnabled, true);
        setMinimumSize(960, 600);
        resize(1280, 800);
        ctl.init(&app, &ui, &gfx, this);
        QObject::connect(this, &QOpenGLWidget::frameSwapped, this, [this]() { presented = true; });
    }
    void paintGL() override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::TextAntialiasing, true);
        ctl.render(p, width(), height());
    }
    QImage grabFrame() { return grabFramebuffer(); }
    CPPTERM_CANVAS_EVENTS(GlCanvas)
};
#undef CPPTERM_CANVAS_EVENTS

}  // namespace cppterm::qt
