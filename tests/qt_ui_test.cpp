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
#include <climits>
#include <cmath>
#include <cstdio>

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
