// In-process GUI smoke test for the Qt front-end: real QWidget/QOpenGLWidget window, real Qt input
// events, hover repaint, clipboard, IME commit, overlay + toast animations and frame output.
#include "platform/qt/app_qt.h"
#include <QApplication>
#include <QTest>
#include <QClipboard>
#include <QStyleHints>
#include <QSurfaceFormat>
#include <QImage>
#include <QElapsedTimer>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDragLeaveEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QUrl>
#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>

namespace fs = std::filesystem;

struct TimedRaster : cppterm::qt::RasterCanvas {
    using cppterm::qt::RasterCanvas::RasterCanvas;
    double paintMs = 0.0;
    int paints = 0;
    QElapsedTimer t;
    void paintEvent(QPaintEvent* e) override {
        t.start();
        RasterCanvas::paintEvent(e);
        paintMs += t.nsecsElapsed() / 1e6;
        ++paints;
    }
};
struct TimedGl : cppterm::qt::GlCanvas {
    using cppterm::qt::GlCanvas::GlCanvas;
    double paintMs = 0.0;
    int paints = 0;
    QElapsedTimer t;
    void paintGL() override {
        t.start();
        GlCanvas::paintGL();
        paintMs += t.nsecsElapsed() / 1e6;
        ++paints;
    }
};

static int g_fail = 0, g_pass = 0;

static void check(bool cond, const char* what) {
    if (cond) {
        ++g_pass;
        std::printf("ok   %s\n", what);
    } else {
        ++g_fail;
        std::printf("FAIL %s\n", what);
    }
}

static QPoint centerOf(Ui& ui, const std::string& id) {
    for (auto it = ui.hits.rbegin(); it != ui.hits.rend(); ++it) {
        if (it->id == id)
            return QPoint((int)std::lround(it->rect.x + it->rect.w * 0.5f),
                          (int)std::lround(it->rect.y + it->rect.h * 0.5f));
    }
    return QPoint(-1, -1);
}

static bool hasHit(Ui& ui, const std::string& id) {
    return centerOf(ui, id) != QPoint(-1, -1);
}

static int diffPixels(const QImage& a, const QImage& b) {
    if (a.size() != b.size())
        return INT_MAX;
    QImage aa = a.convertToFormat(QImage::Format_ARGB32);
    QImage bb = b.convertToFormat(QImage::Format_ARGB32);
    int n = 0;
    for (int y = 0; y < aa.height(); ++y) {
        const quint32* pa = reinterpret_cast<const quint32*>(aa.constScanLine(y));
        const quint32* pb = reinterpret_cast<const quint32*>(bb.constScanLine(y));
        for (int x = 0; x < aa.width(); ++x)
            if (pa[x] != pb[x])
                ++n;
    }
    return n;
}

// Sub-window comparison excluding areas that change on their own (terminal cursor blink, RTT label).
static int diffPixelsRegion(const QImage& a, const QImage& b, int x0, int y0, int w, int h) {
    if (a.size() != b.size())
        return INT_MAX;
    QImage aa = a.convertToFormat(QImage::Format_ARGB32);
    QImage bb = b.convertToFormat(QImage::Format_ARGB32);
    int n = 0;
    for (int y = std::max(0, y0); y < std::min(aa.height(), y0 + h); ++y) {
        const quint32* pa = reinterpret_cast<const quint32*>(aa.constScanLine(y));
        const quint32* pb = reinterpret_cast<const quint32*>(bb.constScanLine(y));
        for (int x = std::max(0, x0); x < std::min(aa.width(), x0 + w); ++x)
            if (pa[x] != pb[x])
                ++n;
    }
    return n;
}

int main(int argc, char** argv) {
    QApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
    QApplication app(argc, argv);
    QCoreApplication::setApplicationName("CppTerm");
    QCoreApplication::setOrganizationName("CppTerm");
    bool testGl = false, bench = false;
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--gl")
            testGl = true;
        if (std::string(argv[i]) == "--bench")
            bench = true;
    }

    Gfx gfx;
    gfx.init(cppterm::qt::findAssetsDir());
    App st;
    Ui ui;
    st.applyScene("workspace");
    if (testGl) {
        QSurfaceFormat fmt = QSurfaceFormat::defaultFormat();
        fmt.setSwapInterval(1);
        QSurfaceFormat::setDefaultFormat(fmt);
    }
    std::unique_ptr<QWidget> canvas;
    cppterm::qt::CanvasController* ctl = nullptr;
    TimedRaster* tr = nullptr;
    TimedGl* tg = nullptr;
    if (testGl) {
        auto* c = new TimedGl(st, ui, gfx);
        ctl = &c->ctl;
        tg = c;
        canvas.reset(c);
    } else {
        auto* c = new TimedRaster(st, ui, gfx);
        ctl = &c->ctl;
        tr = c;
        canvas.reset(c);
    }
    canvas->resize(1280, 800);
    canvas->show();
    QTest::qWait(250);
    const int LW = canvas->width(), LH = canvas->height();

    if (bench) {
        canvas->setFocus();
        QTest::keyClick(canvas.get(), Qt::Key_K, Qt::ControlModifier);  // open palette -> animation + overlay repaint
        QTest::qWait(250);
        if (tr) {
            tr->paintMs = 0.0;
            tr->paints = 0;
        }
        if (tg) {
            tg->paintMs = 0.0;
            tg->paints = 0;
        }
        QElapsedTimer wall;
        wall.start();
        while (wall.elapsed() < 3000) {
            canvas->update();
            QTest::qWait(16);
        }
        const double ms = (double)wall.nsecsElapsed() / 1e6;
        const int paints = tr ? tr->paints : tg->paints;
        const double paintTotal = tr ? tr->paintMs : tg->paintMs;
        std::printf("bench mode=%s window=%dx%d paints=%d wall_ms=%.0f avg_paint_ms=%.2f fps=%.1f\n",
                    testGl ? "gl" : "raster", (int)canvas->width(), (int)canvas->height(), paints, ms,
                    paints ? paintTotal / paints : 0.0, paints * 1000.0 / ms);
        return 0;
    }

    const double dpr = canvas->devicePixelRatioF();
    std::printf("info window=%dx%d dpr=%.2f\n", LW, LH, dpr);
    check(canvas->isVisible(), "window is visible");
    check(canvas->windowTitle() == "CppTerm", "window title is CppTerm");
    // Windows may clamp the initial 1280x800 request to the work area; accept a 16:10-ish window.
    check(LW >= 960 && LH >= 540 && std::fabs((double)LW / (double)LH - 1.6) < 0.08,
          "logical size keeps the 16:10 layout");

    auto shot = [&]() -> QImage {
        if (auto* gc = dynamic_cast<cppterm::qt::GlCanvas*>(canvas.get()))
            return gc->grabFrame();
        return static_cast<cppterm::qt::RasterCanvas*>(canvas.get())->grabFrame();
    };
    // Rendered images are in physical pixels; helpers convert logical (UI) rects to image pixels.
    auto dx = [&](int x) {
        return (int)std::lround(x * dpr);
    };
    auto dy = [&](int y) {
        return (int)std::lround(y * dpr);
    };
    auto dw = [&](int w) {
        return (int)std::lround(w * dpr);
    };
    auto dh = [&](int h) {
        return (int)std::lround(h * dpr);
    };
    QImage base = shot();
    check(!base.isNull() && std::abs(base.width() - (int)std::lround(LW * dpr)) <= 2,
          "frame captured from canvas at device resolution");
    check(base.pixelColor(dx(10), dy(LH / 2)) != QColor(Qt::black) &&
              base.pixelColor(dx(10), dy(LH / 2)) != QColor(Qt::white),
          "frame has rendered UI content");
    check(st.tabs.size() > 0 && st.mode == AppMode::Unlocked, "workspace scene has unlocked tabs");

    if (!testGl) {
        // ---- Hover repaint ----
        canvas->repaint();
        const std::string hostId = st.data.hosts.empty() ? "" : st.data.hosts[0].id;
        QPoint row = centerOf(ui, "host-row:" + hostId);
        check(row != QPoint(-1, -1), "host row hit present");
        QTest::mouseMove(canvas.get(), row);
        QTest::qWait(30);
        std::printf("info hover center=%d,%d ctl.mx=%.1f ctl.my=%.1f hot=[%s]\n", row.x(), row.y(), ctl->mx, ctl->my,
                    ui.hot.c_str());
        if (ui.hot != "host-row:" + hostId) {
            // Fallback: deliver a real QMouseEvent directly (QTest::mouseMove may be throttled on some platforms).
            QMouseEvent mm(QEvent::MouseMove, QPointF(row), canvas->mapToGlobal(QPointF(row)), Qt::NoButton,
                           Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(canvas.get(), &mm);
            QTest::qWait(30);
            std::printf("info hover after sendEvent hot=[%s]\n", ui.hot.c_str());
        }
        check(ui.hot == "host-row:" + hostId, "hover updates hot id");
        canvas->update();
        QTest::qWait(30);
        QImage hovered = shot();
        check(diffPixelsRegion(base, hovered, dx(row.x() - 120), dy(row.y() - 30), dw(260), dh(60)) > 200,
              "hover repaints affected row pixels");
        QMouseEvent away(QEvent::MouseMove, QPointF(700, 400), canvas->mapToGlobal(QPointF(700, 400)), Qt::NoButton,
                         Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(canvas.get(), &away);
        QTest::qWait(30);

        // ---- Mouse click: Files toggle ----
        canvas->repaint();
        QPoint filesBtn = centerOf(ui, "files-action");
        check(filesBtn != QPoint(-1, -1), "Files button hit present");
        QTest::mouseClick(canvas.get(), Qt::LeftButton, Qt::NoModifier, filesBtn);
        QTest::qWait(30);
        check(st.filesDock == true, "clicking Files opens the files dock");
        canvas->repaint();
        filesBtn = centerOf(ui, "files-action");
        QTest::mouseClick(canvas.get(), Qt::LeftButton, Qt::NoModifier, filesBtn);
        QTest::qWait(30);
        check(st.filesDock == false, "clicking Files again closes the files dock");

        // ---- Wheel scrolling ----
        canvas->repaint();
        QPoint rowBefore = centerOf(ui, "host-row:" + hostId);
        QWheelEvent wheel(QPointF(120, 320), canvas->mapToGlobal(QPointF(120, 320)), QPoint(), QPoint(0, -120),
                          Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(canvas.get(), &wheel);
        QTest::qWait(30);
        check(!ui.scrollOffsets.empty() && std::fabs(ui.scrollOffsets.begin()->second) > 1.0f,
              "wheel scrolls the sidebar list");
        canvas->repaint();
        QPoint rowAfter = centerOf(ui, "host-row:" + hostId);
        check(rowAfter != rowBefore, "sidebar rows move after wheel scroll");
        QWheelEvent back(QPointF(120, 320), canvas->mapToGlobal(QPointF(120, 320)), QPoint(), QPoint(0, 240),
                         Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(canvas.get(), &back);
        QTest::qWait(20);

        // ---- Ctrl+K palette: open + entrance animation ----
        canvas->setFocus();
        QTest::keyClick(canvas.get(), Qt::Key_K, Qt::ControlModifier);
        check(st.overlay == Overlay::Palette, "Ctrl+K opens the command palette");
        check(ctl->overlayStarts == 1, "overlay animation started");
        check(ui.overlayAnim < 0.999f, "overlay starts at partial opacity (entrance animation)");
        canvas->update();
        QTest::qWait(55);
        float midA = ui.overlayAnim;
        check(midA > 0.05f && midA < 0.999f, "overlay opacity is mid-transition after 55 ms");
        QImage midOverlay = shot();
        QTest::qWait(240);
        check(ui.overlayAnim >= 0.999f, "overlay reaches full opacity after animation");
        QImage endOverlay = shot();
        // Palette panel area (from its own hit rect).
        Rect pr(0, 0, 0, 0);
        for (auto& h : ui.hits)
            if (h.id == "palette:panel")
                pr = h.rect;
        check(diffPixelsRegion(midOverlay, endOverlay, dx((int)pr.x), dy((int)pr.y), dw((int)pr.w), dh((int)pr.h)) >
                  2000,
              "overlay entrance animation visibly changes rendered pixels");

        // ---- Typing, Backspace, clipboard paste, IME commit, Delete ----
        canvas->repaint();
        check(ui.focusedInput() == &st.palette.query, "palette search field is bound and focused");
        {
            QPoint qp = centerOf(ui, "palette-query");
            QMouseEvent qm(QEvent::MouseMove, QPointF(qp), canvas->mapToGlobal(QPointF(qp)), Qt::NoButton, Qt::NoButton,
                           Qt::NoModifier);
            QApplication::sendEvent(canvas.get(), &qm);
            // Check right after the synthetic move: a real Leave event processed during qWait (the OS
            // pointer is not actually over the test window) can legitimately restore the arrow cursor.
            check(qp != QPoint(-1, -1) && canvas->cursor().shape() == Qt::IBeamCursor,
                  "hovering a text field shows the native I-beam cursor");
            QTest::qWait(30);
        }
        QTest::keyClicks(canvas.get(), "prod");
        QTest::qWait(20);
        check(st.palette.query == "prod", "typing goes into the focused palette input");
        QTest::keyClick(canvas.get(), Qt::Key_Backspace);
        check(st.palette.query == "pro", "Backspace edits the focused input");
        QApplication::clipboard()->setText("db-paste");
        QTest::keyClick(canvas.get(), Qt::Key_V, Qt::ControlModifier);
        check(st.palette.query == "prodb-paste", "Ctrl+V pastes clipboard text into the focused input");
        QInputMethodEvent ime;
        ime.setCommitString(QString::fromUtf8("\xC3\xA9-ime"));  // "é-ime"
        QApplication::sendEvent(canvas.get(), &ime);
        QTest::qWait(20);
        check(st.palette.query == "prodb-paste\xC3\xA9-ime", "IME commit string goes into the focused input");
        QTest::keyClick(canvas.get(), Qt::Key_Delete);
        // The caret sits at the end, so forward-Delete is a no-op rather than corrupting the text.
        check(st.palette.query == "prodb-paste\xC3\xA9-ime", "Delete at end of input leaves text unchanged");

        // ---- Escape closes overlay ----
        QTest::keyClick(canvas.get(), Qt::Key_Escape);
        QTest::qWait(30);
        check(st.overlay == Overlay::None, "Escape closes the palette overlay");
        check(ui.overlayAnim >= 0.999f, "overlay opacity resets after close");

        // ---- Palette run: Enter on a host result opens/activates it ----
        const size_t tabsBefore = st.tabs.size();
        QTest::keyClick(canvas.get(), Qt::Key_K, Qt::ControlModifier);
        QTest::qWait(220);
        canvas->repaint();
        st.palette.query = "prod-web-01";
        canvas->repaint();
        QTest::qWait(20);
        size_t tabsMid = st.tabs.size();
        QTest::keyClick(canvas.get(), Qt::Key_Return);
        QTest::qWait(40);
        check(st.overlay == Overlay::None, "Enter in palette closes the palette");
        check(st.tabs.size() >= tabsBefore && st.tabs.size() >= tabsMid && st.activeTab.has_value(),
              "Enter in palette activates a host session");
        check(ui.focus.empty(), "focus is cleared after running a palette item");

        // ---- Toast entrance animation ----
        QTest::qWait(100);
        ctl->tick();
        const int toastStartsBefore = ctl->toastStarts;
        st.addToast(ToastKind::Success, "Toast animation probe");
        ctl->tick();
        check(ctl->toastStarts == toastStartsBefore + 1, "toast animation started when a toast was added");
        check(ui.toastAnim < 0.999f, "toast starts at partial opacity");
        canvas->update();
        QTest::qWait(55);
        check(ui.toastAnim > 0.05f && ui.toastAnim < 0.999f, "toast opacity is mid-transition after 55 ms");
        QImage midToast = shot();
        QTest::qWait(240);
        check(ui.toastAnim >= 0.999f, "toast reaches full opacity");
        QImage endToast = shot();
        check(diffPixelsRegion(midToast, endToast, dx(LW - 440), dy(LH - 110), dw(440), dh(110)) > 500,
              "toast entrance animation visibly changes rendered pixels");

        // ---- Direct screen capture matches window ----
        QImage direct = canvas->grab().toImage();
        check(!direct.isNull() && std::abs(direct.width() - (int)std::lround(LW * dpr)) <= 2 &&
                  std::abs(direct.height() - (int)std::lround(LH * dpr)) <= 2,
              "QWidget::grab captures the full window");

        // ================= Resizable sidebar / Files dock / SFTP drag & drop =================
        // Synthetic pointer events go straight to the canvas so drags are deterministic in-process.
        auto sendMouseEvent = [&](QEvent::Type type, QPoint p, Qt::MouseButton button, Qt::MouseButtons buttons) {
            QMouseEvent ev(type, QPointF(p), canvas->mapToGlobal(QPointF(p)), button, buttons, Qt::NoModifier);
            QApplication::sendEvent(canvas.get(), &ev);
        };
        auto movePtr = [&](QPoint p) {
            sendMouseEvent(QEvent::MouseMove, p, Qt::NoButton, Qt::NoButton);
        };
        auto pressPtr = [&](QPoint p) {
            sendMouseEvent(QEvent::MouseButtonPress, p, Qt::LeftButton, Qt::LeftButton);
        };
        auto releasePtr = [&](QPoint p) {
            sendMouseEvent(QEvent::MouseButtonRelease, p, Qt::LeftButton, Qt::NoButton);
        };
        auto dblClickPtr = [&](QPoint p) {
            sendMouseEvent(QEvent::MouseButtonDblClick, p, Qt::LeftButton, Qt::LeftButton);
            releasePtr(p);
        };
        auto dragRow = [&](QPoint from, QPoint to) {
            movePtr(from);
            pressPtr(from);
            movePtr(to);
            releasePtr(to);
        };

        // ---- Resizable sidebar ----
        canvas->repaint();
        check(st.sidebarWidth == 292.0f && st.filesDockWidth == 0.0f, "layout widths start at their design defaults");
        QPoint sbHandle = centerOf(ui, "sidebar:resize");
        check(sbHandle != QPoint(-1, -1), "sidebar resize handle is registered");
        movePtr(sbHandle);
        check(canvas->cursor().shape() == Qt::SizeHorCursor, "hovering the sidebar edge shows the resize cursor");
        pressPtr(sbHandle);
        check(st.shellDrag == ShellDrag::Sidebar, "pressing the sidebar edge starts a resize drag");
        QPoint sbTarget(sbHandle.x() + 60, sbHandle.y());
        movePtr(sbTarget);
        QTest::qWait(10);
        check(std::fabs(st.sidebarWidth - 352.0f) < 0.51f,
              "dragging the sidebar edge right widens it by the pointer delta");
        check(canvas->cursor().shape() == Qt::SizeHorCursor, "resize cursor stays active during the sidebar drag");
        releasePtr(sbTarget);
        check(st.shellDrag == ShellDrag::None && std::fabs(st.sidebarWidth - 352.0f) < 0.51f,
              "releasing commits the new sidebar width");
        canvas->repaint();
        QPoint sbHandle2 = centerOf(ui, "sidebar:resize");
        check(sbHandle2.x() > sbHandle.x() + 50, "sidebar handle follows the resized edge");
        pressPtr(sbHandle2);
        movePtr(QPoint(sbHandle2.x() + 2000, sbHandle2.y()));
        check(st.sidebarWidth == SIDEBAR_MAX_W, "sidebar drag clamps at the maximum width");
        releasePtr(QPoint(sbHandle2.x() + 2000, sbHandle2.y()));
        canvas->repaint();
        QPoint sbHandle3 = centerOf(ui, "sidebar:resize");
        pressPtr(sbHandle3);
        movePtr(QPoint(sbHandle3.x() - 2000, sbHandle3.y()));
        check(st.sidebarWidth == SIDEBAR_MIN_W, "sidebar drag clamps at the minimum width");
        releasePtr(QPoint(sbHandle3.x() - 2000, sbHandle3.y()));
        // Collapse/expand preserves the chosen width; the viewport clamp keeps the main area usable.
        st.sidebarWidth = 333.0f;
        st.dispatch("collapse-sidebar");
        check(st.sidebarCollapsed && st.sidebarWidth == 333.0f, "collapsing keeps the chosen sidebar width");
        st.dispatch("expand-sidebar");
        check(!st.sidebarCollapsed && st.sidebarWidth == 333.0f, "expanding restores the chosen sidebar width");
        check(std::fabs(st.effectiveSidebarWidth(800.0f) - 280.0f) < 0.01f,
              "sidebar width is clamped against the window width");
        canvas->repaint();
        QPoint sbHandle4 = centerOf(ui, "sidebar:resize");
        check(std::fabs(sbHandle4.x() - (333.0f - 4.0f)) <= 1.0f, "sidebar handle uses the chosen width");
        dblClickPtr(sbHandle4);
        check(st.sidebarWidth == 292.0f, "double-clicking the sidebar edge resets it to the default width");
        canvas->repaint();

        // ---- Resizable terminal + Files dock split ----
        st.dispatch("files-action");
        canvas->repaint();
        float mainW = (float)LW - 292.0f;
        float defaultDock = st.effectiveDockWidth((float)LW, mainW);
        check(filesDockSideBySide(st, (float)LW), "Files dock opens side-by-side");
        check(st.filesDockWidth == 0.0f && std::fabs(st.effectiveDockWidth((float)LW, mainW) - defaultDock) < 0.01f,
              "dock keeps its automatic width until dragged");
        QPoint dockHandle = centerOf(ui, "files-dock:resize");
        check(dockHandle != QPoint(-1, -1), "dock divider hit is registered");
        movePtr(dockHandle);
        check(canvas->cursor().shape() == Qt::SizeHorCursor, "hovering the dock divider shows the resize cursor");
        pressPtr(dockHandle);
        check(st.shellDrag == ShellDrag::Dock, "pressing the dock divider starts a resize drag");
        QPoint dockTarget(dockHandle.x() + 40, dockHandle.y());
        movePtr(dockTarget);
        QTest::qWait(10);
        float narrowedDock = st.clampDockWidth(defaultDock - 40.0f, mainW);
        check(std::fabs(st.filesDockWidth - narrowedDock) < 0.51f, "dragging the divider right narrows the dock");
        check(std::fabs(st.effectiveDockWidth((float)LW, mainW) - narrowedDock) < 0.01f,
              "effective dock width tracks the drag");
        releasePtr(dockTarget);
        check(st.shellDrag == ShellDrag::None, "releasing finishes the dock resize");
        canvas->repaint();
        QPoint dockHandle2 = centerOf(ui, "files-dock:resize");
        pressPtr(dockHandle2);
        movePtr(QPoint(dockHandle2.x() - 2000, dockHandle2.y()));
        float dockMax = std::min(DOCK_MAX_W, std::max(0.0f, mainW - DOCK_MIN_TERMINAL_W - 1.0f));
        check(st.filesDockWidth == dockMax, "dock drag clamps so the terminal stays usable");
        check(mainW - dockMax - 1.0f >= DOCK_MIN_TERMINAL_W - 0.01f, "terminal keeps at least the minimum width");
        releasePtr(QPoint(dockHandle2.x() - 2000, dockHandle2.y()));
        canvas->repaint();
        QPoint dockHandle3 = centerOf(ui, "files-dock:resize");
        pressPtr(dockHandle3);
        movePtr(QPoint(dockHandle3.x() + 2000, dockHandle3.y()));
        check(st.filesDockWidth == DOCK_MIN_W, "dock drag clamps at the minimum dock width");
        releasePtr(QPoint(dockHandle3.x() + 2000, dockHandle3.y()));
        canvas->repaint();
        QPoint dockHandle4 = centerOf(ui, "files-dock:resize");
        dblClickPtr(dockHandle4);
        check(st.filesDockWidth == 0.0f && std::fabs(st.effectiveDockWidth((float)LW, mainW) - defaultDock) < 0.01f,
              "double-clicking the dock divider restores the automatic width");
        st.dispatch("files-action");
        canvas->repaint();
        check(!st.filesDock, "files dock still closes normally after resizing");

        // ---- SFTP drag & drop (dual-pane view) ----
        st.applyScene("sftp");
        canvas->repaint();
        check(st.view == MainView::Sftp && st.sftp.localEntries() && st.sftp.remoteEntries(),
              "sftp scene is ready for drag & drop");
        QPoint localRow1 = centerOf(ui, "sftp:row-local:1");    // hosts-inventory.csv
        QPoint remoteRow5 = centerOf(ui, "sftp:row-remote:5");  // deploy.sh
        check(localRow1 != QPoint(-1, -1) && remoteRow5 != QPoint(-1, -1), "sftp rows have hit rects");
        size_t transfersBefore = st.sftp.transfers.size();
        movePtr(localRow1);
        pressPtr(localRow1);
        movePtr(QPoint(localRow1.x() + 3, localRow1.y()));
        check(st.sftp.drag.phase == SftpDragPhase::Pending, "movement under the threshold keeps the press pending");
        movePtr(QPoint(localRow1.x() + 8, localRow1.y()));
        check(st.sftp.drag.phase == SftpDragPhase::Dragging, "movement past the threshold starts the drag");
        check(!st.sftp.drag.targetValid && st.sftp.drag.target == Side::Remote,
              "dragging within the source pane is not a valid drop");
        movePtr(remoteRow5);
        check(st.sftp.drag.targetValid && st.sftp.drag.target == Side::Remote && st.sftp.drag.targetFolder == -1,
              "hovering the Remote pane marks it as a valid drop target");
        check(canvas->cursor().shape() == Qt::DragCopyCursor, "valid drop target shows the copy cursor");
        releasePtr(remoteRow5);
        QTest::qWait(20);
        check(st.sftp.transfers.size() == transfersBefore + 1, "dropping on the Remote pane queues a transfer");
        if (st.sftp.transfers.size() > transfersBefore) {
            const Transfer& tr = st.sftp.transfers.back();
            check(tr.name == "hosts-inventory.csv" && tr.dir == TransferDir::Upload && tr.destSide == Side::Remote &&
                      tr.destPath == "/home/deploy" && tr.destLabel == "/home/deploy",
                  "local -> remote drop queues an upload into the remote pane's current directory");
        }
        check(st.sftp.localSel && *st.sftp.localSel == "prod-backup-2026-12-20.tar.gz",
              "dragging a row does not change the source selection");
        check(!st.toasts.empty() && st.toasts.back().text.find("Uploading") != std::string::npos,
              "drop shows the same upload toast as the toolbar button");
        // Remote file -> Local pane downloads.
        canvas->repaint();
        size_t beforeDownload = st.sftp.transfers.size();
        dragRow(centerOf(ui, "sftp:row-remote:5"), centerOf(ui, "sftp:row-local:0"));
        QTest::qWait(10);
        check(st.sftp.transfers.size() == beforeDownload + 1,
              "dropping a remote row on the Local pane queues a transfer");
        if (st.sftp.transfers.size() > beforeDownload) {
            const Transfer& tr = st.sftp.transfers.back();
            check(tr.name == "deploy.sh" && tr.dir == TransferDir::Download && tr.destSide == Side::Local &&
                      tr.destPath == "/Users/you/Downloads" && tr.destLabel == "Downloads",
                  "remote -> local drop queues a download into the local pane's current directory");
        }
        // Folder row as drop target.
        canvas->repaint();
        size_t beforeFolderDrop = st.sftp.transfers.size();
        QPoint localRow2 = centerOf(ui, "sftp:row-local:2");       // incident-2026-12-18.log
        QPoint remoteFolder0 = centerOf(ui, "sftp:row-remote:0");  // logs/
        movePtr(localRow2);
        pressPtr(localRow2);
        movePtr(remoteFolder0);
        check(st.sftp.drag.targetValid && st.sftp.drag.targetFolder == 0,
              "hovering a folder row marks it as the drop folder");
        releasePtr(remoteFolder0);
        QTest::qWait(10);
        check(st.sftp.transfers.size() == beforeFolderDrop + 1 &&
                  st.sftp.transfers.back().name == "incident-2026-12-18.log" &&
                  st.sftp.transfers.back().destPath == "/home/deploy/logs" &&
                  st.sftp.transfers.back().destLabel == "/home/deploy/logs",
              "dropping on a folder row uploads into that folder");
        // Escape cancels the drag.
        canvas->repaint();
        size_t beforeEscape = st.sftp.transfers.size();
        std::string selBeforeEscape = st.sftp.localSel.value_or("");
        movePtr(localRow1);
        pressPtr(localRow1);
        movePtr(remoteRow5);
        check(st.sftp.drag.active(), "drag is active before Escape");
        QTest::keyClick(canvas.get(), Qt::Key_Escape);
        check(st.sftp.drag.phase == SftpDragPhase::None, "Escape cancels the drag");
        releasePtr(remoteRow5);
        QTest::qWait(10);
        check(st.sftp.transfers.size() == beforeEscape && st.sftp.localSel.value_or("") == selBeforeEscape,
              "Escape + release neither queues a transfer nor fires the row click");
        // Releasing back on the source pane cancels.
        canvas->repaint();
        size_t beforeBack = st.sftp.transfers.size();
        movePtr(localRow1);
        pressPtr(localRow1);
        movePtr(remoteRow5);
        movePtr(localRow1);
        releasePtr(localRow1);
        QTest::qWait(10);
        check(st.sftp.transfers.size() == beforeBack && st.sftp.localSel &&
                  *st.sftp.localSel == "prod-backup-2026-12-20.tar.gz",
              "releasing back on the source pane cancels without selecting");
        // Dropping outside either pane cancels.
        canvas->repaint();
        size_t beforeInvalid = st.sftp.transfers.size();
        movePtr(localRow1);
        pressPtr(localRow1);
        movePtr(QPoint(120, 400));
        check(!st.sftp.drag.targetValid, "dragging over the sidebar is not a valid drop target");
        releasePtr(QPoint(120, 400));
        QTest::qWait(10);
        check(st.sftp.transfers.size() == beforeInvalid, "dropping on an invalid area cancels the drag");
        // Plain clicks (below the threshold) still select rows.
        canvas->repaint();
        QPoint localRow4 = centerOf(ui, "sftp:row-local:4");  // cppterm-release-notes.md
        QTest::mouseClick(canvas.get(), Qt::LeftButton, Qt::NoModifier, localRow4);
        QTest::qWait(10);
        check(st.sftp.localSel && *st.sftp.localSel == "cppterm-release-notes.md",
              "plain clicks still select rows after adding drag & drop");

        // ---- External OS file drag & drop (Explorer/Finder) into the Remote pane ----
        canvas->repaint();
        check(canvas->acceptDrops(), "canvas accepts OS file drops");
        std::error_code dropEc;
        const fs::path dropRoot = fs::temp_directory_path() / "cppterm_qt_drop_test";
        fs::remove_all(dropRoot, dropEc);
        fs::create_directories(dropRoot, dropEc);
        auto pathUtf8 = [](const fs::path& p) {
            auto u = p.u8string();
            return std::string((const char*)u.data(), u.size());
        };
        const std::string dropFileA = pathUtf8(dropRoot / "alpha.txt");
        const std::string dropFileB = pathUtf8(dropRoot / "beta.md");
        const std::string dropFolder = pathUtf8(dropRoot / "folder");
        const std::string dropMissing = pathUtf8(dropRoot / "missing.txt");
        {
            std::ofstream a(fs::u8path(dropFileA), std::ios::binary);
            a << "alpha";
            std::ofstream b(fs::u8path(dropFileB), std::ios::binary);
            b << "beta file";
        }
        fs::create_directories(fs::u8path(dropFolder), dropEc);
        auto mimeFor = [](const std::vector<std::string>& paths) {
            auto mime = std::make_unique<QMimeData>();
            QList<QUrl> urls;
            for (const auto& p : paths)
                urls << QUrl::fromLocalFile(QString::fromUtf8(p.data(), (int)p.size()));
            mime->setUrls(urls);
            return mime;
        };
        auto sendDragEnter = [&](QPointF p, QMimeData& mime) {
            QDragEnterEvent ev(p.toPoint(), Qt::CopyAction | Qt::MoveAction, &mime, Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(canvas.get(), &ev);
            return ev.isAccepted();
        };
        auto sendDragMove = [&](QPointF p, QMimeData& mime) {
            QDragMoveEvent ev(p.toPoint(), Qt::CopyAction | Qt::MoveAction, &mime, Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(canvas.get(), &ev);
            return ev.isAccepted();
        };
        auto sendDragLeave = [&]() {
            QDragLeaveEvent ev;
            QApplication::sendEvent(canvas.get(), &ev);
        };
        auto sendDrop = [&](QPointF p, QMimeData& mime, Qt::DropAction* actionOut = nullptr) {
            QDropEvent ev(p, Qt::CopyAction | Qt::MoveAction, &mime, Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(canvas.get(), &ev);
            if (actionOut)
                *actionOut = ev.dropAction();
            return ev.isAccepted();
        };
        QPoint extRemoteFile = centerOf(ui, "sftp:row-remote:4");  // backup-2026-12-24.tar.gz
        QPoint extRemoteFolder = centerOf(ui, "sftp:row-remote:0");
        QPoint extLocalRow = centerOf(ui, "sftp:row-local:1");
        check(extRemoteFile != QPoint(-1, -1) && extRemoteFolder != QPoint(-1, -1) && extLocalRow != QPoint(-1, -1),
              "sftp rows expose hits for external drop tests");
        auto filesMime = mimeFor({dropFileA, dropFileB});
        check(sendDragEnter(QPointF(extRemoteFile), *filesMime),
              "dragEnter of local files is accepted over the Remote pane");
        check(st.sftp.externalDrag.active && st.sftp.externalDrag.targetValid &&
                  st.sftp.externalDrag.targetFolder == -1,
              "hovering the Remote pane marks it as a valid external drop target");
        sendDragMove(QPointF(extRemoteFolder), *filesMime);
        check(st.sftp.externalDrag.active && st.sftp.externalDrag.targetValid && st.sftp.externalDrag.targetFolder == 0,
              "hovering a remote folder row selects it as the external drop folder");
        sendDragMove(QPointF(120.0, 400.0), *filesMime);
        check(st.sftp.externalDrag.active && !st.sftp.externalDrag.targetValid,
              "hovering the sidebar clears the external drop target");
        sendDragMove(QPointF(extLocalRow), *filesMime);
        check(st.sftp.externalDrag.active && !st.sftp.externalDrag.targetValid,
              "the Local pane is not an external drop target");
        sendDragLeave();
        check(!st.sftp.externalDrag.active && !st.sftp.externalDrag.targetValid, "dragLeave clears the external hover");

        canvas->repaint();
        size_t beforeExternalDrop = st.sftp.transfers.size();
        auto twoFiles = mimeFor({dropFileA, dropFileB});
        sendDragEnter(QPointF(extRemoteFile), *twoFiles);
        Qt::DropAction dropAction = Qt::IgnoreAction;
        bool extAccepted = sendDrop(QPointF(extRemoteFile), *twoFiles, &dropAction);
        check(extAccepted && dropAction == Qt::CopyAction, "external drop accepts with CopyAction");
        check(!st.sftp.externalDrag.active, "dropping clears the external hover");
        check(st.sftp.transfers.size() == beforeExternalDrop + 2,
              "dropping 2 external files on Remote queues 2 uploads");
        if (st.sftp.transfers.size() == beforeExternalDrop + 2) {
            const Transfer& a = st.sftp.transfers[beforeExternalDrop];
            const Transfer& b = st.sftp.transfers[beforeExternalDrop + 1];
            check(a.name == "alpha.txt" && a.dir == TransferDir::Upload && a.destSide == Side::Remote &&
                      a.destPath == "/home/deploy" && a.destLabel == "/home/deploy" &&
                      a.status == TransferStatus::Active,
                  "first dropped file queues an upload into the remote current directory");
            check(b.name == "beta.md" && b.dir == TransferDir::Upload && b.destSide == Side::Remote &&
                      b.destPath == "/home/deploy" && b.total >= 1,
                  "second dropped file queues an upload into the remote current directory");
        }
        check(!st.toasts.empty() && st.toasts.back().text.find("Uploading 2 files") != std::string::npos,
              "multi-file external drop shows a summary toast");

        canvas->repaint();
        size_t beforeExtFolderDrop = st.sftp.transfers.size();
        auto folderRowMime = mimeFor({dropFileA});
        sendDragEnter(QPointF(extRemoteFolder), *folderRowMime);
        check(sendDrop(QPointF(extRemoteFolder), *folderRowMime) &&
                  st.sftp.transfers.size() == beforeExtFolderDrop + 1 &&
                  st.sftp.transfers.back().destPath == "/home/deploy/logs",
              "dropping an external file on a remote folder row uploads into that folder");
        check(!st.toasts.empty() && st.toasts.back().kind == ToastKind::Info &&
                  st.toasts.back().text.find("Uploading") != std::string::npos &&
                  st.toasts.back().text.find("alpha.txt") != std::string::npos &&
                  st.toasts.back().text.find("/home/deploy/logs") != std::string::npos,
              "single external drop toast names the file and destination folder");

        size_t beforeFolderExternal = st.sftp.transfers.size();
        auto folderMime = mimeFor({dropFolder});
        sendDragEnter(QPointF(extRemoteFile), *folderMime);
        bool folderAccepted = sendDrop(QPointF(extRemoteFile), *folderMime);
        check(!folderAccepted && st.sftp.transfers.size() == beforeFolderExternal,
              "dropping a folder does not queue a transfer");
        check(!st.toasts.empty() && st.toasts.back().text == "Folder transfer isn't supported yet.",
              "folder external drop explains folder transfers are unsupported");

        auto missingMime = mimeFor({dropMissing});
        sendDragEnter(QPointF(extRemoteFile), *missingMime);
        bool missingAccepted = sendDrop(QPointF(extRemoteFile), *missingMime);
        check(!missingAccepted && st.sftp.transfers.size() == beforeFolderExternal,
              "dropping a missing local file does not queue a transfer");
        check(!st.toasts.empty() && st.toasts.back().kind == ToastKind::Danger &&
                  st.toasts.back().text.find("file not found") != std::string::npos,
              "missing external file shows a danger toast");

        canvas->repaint();
        size_t beforeInvalidExternal = st.sftp.transfers.size();
        auto invalidMime = mimeFor({dropFileA});
        sendDragEnter(QPointF(120.0, 400.0), *invalidMime);
        bool invalidExtAccepted = sendDrop(QPointF(120.0, 400.0), *invalidMime);
        check(!invalidExtAccepted && st.sftp.transfers.size() == beforeInvalidExternal,
              "dropping external files outside the Remote pane is ignored");

        // ---- SFTP drag & drop inside the docked Files panel (stacked Remote above Local) ----
        st.applyScene("workspace");
        SftpState dockSftp = SftpState::demo();
        dockSftp.transfers.clear();  // full-height panes: more rows visible without scrolling
        st.sftp = dockSftp;
        st.filesDock = true;
        canvas->repaint();
        check(filesDockSideBySide(st, (float)LW), "dock is side-by-side for the stacked-pane drag test");
        auto visibleRemoteRow = [&](int row) -> QPoint {
            canvas->repaint();
            QPoint p = centerOf(ui, "sftp:row-remote:" + std::to_string(row));
            if (p != QPoint(-1, -1))
                return p;
            // Narrow docks clip lower rows; scroll the remote list so the row is inside the viewport.
            ui.scrollOffsets["sftp-list-remote"] = 6.0f + (float)row * 35.0f - 16.0f;
            canvas->repaint();
            return centerOf(ui, "sftp:row-remote:" + std::to_string(row));
        };
        auto resetRemoteScroll = [&]() {
            ui.scrollOffsets.erase("sftp-list-remote");
            canvas->repaint();
        };
        QPoint dockRemote4 = visibleRemoteRow(4);  // backup-2026-12-24.tar.gz
        QPoint dockLocal0 = centerOf(ui, "sftp:row-local:0");
        check(dockRemote4 != QPoint(-1, -1) && dockLocal0 != QPoint(-1, -1),
              "dock panes expose row hits for drag & drop");
        size_t beforeDockDrop = st.sftp.transfers.size();
        dragRow(dockRemote4, dockLocal0);
        QTest::qWait(10);
        check(st.sftp.transfers.size() == beforeDockDrop + 1 && st.sftp.transfers.back().dir == TransferDir::Download &&
                  st.sftp.transfers.back().name == "backup-2026-12-24.tar.gz" &&
                  st.sftp.transfers.back().destPath == "/Users/you/Downloads",
              "dragging from the dock's Remote pane down to its Local pane downloads");
        resetRemoteScroll();
        // External OS drop onto the docked panel's Remote pane queues an upload.
        QPoint dockRemoteDrop = visibleRemoteRow(4);
        auto dockMime = mimeFor({dropFileA});
        check(dockRemoteDrop != QPoint(-1, -1) && sendDragEnter(QPointF(dockRemoteDrop), *dockMime) &&
                  st.sftp.externalDrag.active && st.sftp.externalDrag.targetValid &&
                  st.sftp.externalDrag.targetFolder == -1,
              "hovering the docked Remote pane marks it as a valid external drop target");
        size_t beforeDockExternal = st.sftp.transfers.size();
        check(dockRemoteDrop != QPoint(-1, -1) && sendDrop(QPointF(dockRemoteDrop), *dockMime) &&
                  st.sftp.transfers.size() == beforeDockExternal + 1 && st.sftp.transfers.back().name == "alpha.txt" &&
                  st.sftp.transfers.back().dir == TransferDir::Upload &&
                  st.sftp.transfers.back().destPath == "/home/deploy",
              "dropping an external file on the docked Files panel uploads to Remote");
        resetRemoteScroll();
        // Dragging a folder row is allowed but refused with a toast, matching toolbar behavior.
        QPoint dockRemoteFolder = visibleRemoteRow(0);
        dockLocal0 = centerOf(ui, "sftp:row-local:0");
        size_t beforeFolderRefusal = st.sftp.transfers.size();
        dragRow(dockRemoteFolder, dockLocal0);
        QTest::qWait(10);
        check(st.sftp.transfers.size() == beforeFolderRefusal && !st.toasts.empty() &&
                  st.toasts.back().text.find("Folder transfer") != std::string::npos,
              "dropping a folder row explains that folder transfers are not supported yet");
        resetRemoteScroll();
        st.filesDock = false;
        canvas->repaint();
        fs::remove_all(dropRoot, dropEc);

        // ---- Maximize / split terminal and SFTP layout modes ----
        st.applyScene("workspace");
        canvas->repaint();
        check(st.view == MainView::Terminal && !st.filesDock && !st.tabs.empty(),
              "workspace starts in the terminal-only layout");
        st.dispatch("split-action");
        canvas->repaint();
        check(st.overlay == Overlay::SplitMenu && hasHit(ui, "layout:terminal") && hasHit(ui, "layout:split") &&
                  hasHit(ui, "layout:sftp"),
              "Split menu exposes terminal, split and SFTP maximize choices");
        QPoint menuSftp = centerOf(ui, "layout:sftp");
        QTest::mouseClick(canvas.get(), Qt::LeftButton, Qt::NoModifier, menuSftp);
        QTest::qWait(10);
        canvas->repaint();
        check(st.overlay == Overlay::None && st.view == MainView::Sftp && !st.filesDock,
              "Maximize SFTP from the menu opens full-window SFTP");
        check(hasHit(ui, "layout:split") && hasHit(ui, "layout:terminal") && st.sftpPaneAreaValid[(int)Side::Remote],
              "full-window SFTP header offers Split and Maximize terminal");
        QPoint headerSplit = centerOf(ui, "layout:split");
        QTest::mouseClick(canvas.get(), Qt::LeftButton, Qt::NoModifier, headerSplit);
        QTest::qWait(10);
        canvas->repaint();
        check(st.view == MainView::Terminal && st.filesDock && filesDockSideBySide(st, (float)LW),
              "Split button from full SFTP docks Files beside the terminal");
        check(hasHit(ui, "layout:sftp") && hasHit(ui, "layout:terminal"),
              "docked Files header offers Maximize SFTP and Maximize terminal");
        QPoint dockMaxButton = centerOf(ui, "layout:sftp");
        QTest::mouseClick(canvas.get(), Qt::LeftButton, Qt::NoModifier, dockMaxButton);
        QTest::qWait(10);
        canvas->repaint();
        check(st.view == MainView::Sftp && !st.filesDock && hasHit(ui, "layout:terminal"),
              "docked maximize button expands Files to full-window SFTP");
        QPoint maxTerm = centerOf(ui, "layout:terminal");
        QTest::mouseClick(canvas.get(), Qt::LeftButton, Qt::NoModifier, maxTerm);
        QTest::qWait(10);
        canvas->repaint();
        check(st.view == MainView::Terminal && !st.filesDock && hasHit(ui, "files-action"),
              "Maximize terminal returns to the terminal-only layout");
        st.dispatch("layout:split");
        canvas->repaint();
        check(st.view == MainView::Terminal && st.filesDock, "layout:split command opens the split layout");
        st.dispatch("layout:terminal");
        canvas->repaint();
        check(st.view == MainView::Terminal && !st.filesDock, "layout:terminal command restores terminal only");
    } else {
        // GPU-backed canvas: verify a real GL context renders the UI and reacts to input/animation.
        check(dynamic_cast<cppterm::qt::GlCanvas*>(canvas.get()) != nullptr, "GL canvas instantiated");
        QImage gl0 = shot();
        check(!gl0.isNull() && gl0.width() >= 960 && gl0.height() >= 540, "QOpenGLWidget framebuffer captured");
        check(gl0.pixelColor(10, 400) != QColor(Qt::black) && gl0.pixelColor(10, 400) != QColor(Qt::white),
              "GL framebuffer has rendered UI content");
        canvas->setFocus();
        QTest::keyClick(canvas.get(), Qt::Key_K, Qt::ControlModifier);
        check(st.overlay == Overlay::Palette && ctl->overlayStarts == 1,
              "GL canvas input opens palette with animation");
        QTest::qWait(70);
        check(ui.overlayAnim > 0.05f && ui.overlayAnim < 0.999f, "GL overlay animation in progress");
        QImage glMid = shot();
        QTest::qWait(220);
        check(ui.overlayAnim >= 0.999f, "GL overlay animation completes");
        QImage glEnd = shot();
        // Palette panel is centered: compare the middle 60% x 70% of the framebuffer.
        check(diffPixelsRegion(glMid, glEnd, glMid.width() / 5, glMid.height() / 8, glMid.width() * 3 / 5,
                               glMid.height() * 7 / 10) > 2000,
              "GL overlay animation visibly changes rendered pixels");
        canvas->repaint();
        QTest::keyClicks(canvas.get(), "prod");
        check(st.palette.query == "prod", "GL canvas typing reaches palette input");
    }

    canvas->hide();
    gfx.shutdown();
    std::printf("%s (%d passed, %d failed)\n", g_fail == 0 ? "ALL PASSED" : "FAILED", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
