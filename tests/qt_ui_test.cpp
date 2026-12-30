// In-process GUI smoke test for the Qt front-end: real QWidget/QOpenGLWidget window, real Qt input
// events, hover repaint, clipboard, IME commit, overlay + toast animations and frame output.
#include "platform/qt/app_qt.h"
#include "persistence/vault_crypto.h"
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
    for (auto it = ui.prevHits.rbegin(); it != ui.prevHits.rend(); ++it) {
        if (it->id == id)
            return QPoint((int)std::lround(it->rect.x + it->rect.w * 0.5f),
                          (int)std::lround(it->rect.y + it->rect.h * 0.5f));
    }
    return QPoint(-1, -1);
}

static bool hasHit(Ui& ui, const std::string& id) {
    return centerOf(ui, id) != QPoint(-1, -1);
}

static Rect rectOfHit(Ui& ui, const std::string& id) {
    for (auto it = ui.prevHits.rbegin(); it != ui.prevHits.rend(); ++it) {
        if (it->id == id)
            return it->rect;
    }
    return Rect(-1, -1, 0, 0);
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
        for (auto& h : ui.prevHits)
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

        // ---- Palette search field: caret, selection, clipboard, word jumps ----
        {
            auto press = [&](Qt::Key k, Qt::KeyboardModifiers m = Qt::NoModifier) {
                QTest::keyClick(canvas.get(), k, m);
            };
            press(Qt::Key_K, Qt::ControlModifier);
            canvas->repaint();
            check(st.overlay == Overlay::Palette && ui.focus == "palette-query" &&
                      ui.focusedInput() == &st.palette.query && !ui.focusedInputIsMultiline(),
                  "palette query field is focused and single-line");
            check(st.palette.query.empty() && ui.inputCaretPos() == 0 && ui.inputAnchorPos() == 0,
                  "palette query starts empty with caret at 0");

            QTest::keyClicks(canvas.get(), "abcd");
            check(st.palette.query == "abcd" && ui.inputCaretPos() == 4 && ui.inputAnchorPos() == 4,
                  "typing appends at the caret in the palette field");
            press(Qt::Key_Left);
            press(Qt::Key_Left);
            check(ui.inputCaretPos() == 2 && ui.inputAnchorPos() == 2, "Left arrow moves the caret by codepoint");
            QTest::keyClicks(canvas.get(), "X");
            check(st.palette.query == "abXcd" && ui.inputCaretPos() == 3 && ui.inputAnchorPos() == 3,
                  "typing inserts at the caret position");
            press(Qt::Key_Home);
            QTest::keyClicks(canvas.get(), "Y");
            check(st.palette.query == "YabXcd" && ui.inputCaretPos() == 1 && ui.inputAnchorPos() == 1,
                  "Home moves to the start of the palette field");
            press(Qt::Key_End);
            press(Qt::Key_Backspace);
            check(st.palette.query == "YabXc" && ui.inputCaretPos() == 5 && ui.inputAnchorPos() == 5,
                  "End + Backspace deletes the last character");
            press(Qt::Key_Left, Qt::ShiftModifier);
            press(Qt::Key_Left, Qt::ShiftModifier);
            check(ui.inputCaretPos() == 3 && ui.inputAnchorPos() == 5 && ui.selectedFocusedText() == "Xc",
                  "Shift+Left extends a selection backward");
            QTest::keyClicks(canvas.get(), "Z");
            check(st.palette.query == "YabZ" && ui.inputCaretPos() == 4 && ui.inputAnchorPos() == 4,
                  "typing replaces the selected text");
            press(Qt::Key_A, Qt::ControlModifier);
            check(ui.inputAnchorPos() == 0 && ui.inputCaretPos() == st.palette.query.size() &&
                      ui.selectedFocusedText() == "YabZ",
                  "Ctrl+A selects the whole query");
            QTest::keyClicks(canvas.get(), "Q");
            check(st.palette.query == "Q" && ui.inputCaretPos() == 1 && ui.inputAnchorPos() == 1,
                  "typing replaces the whole selection");

            // Clipboard: copy, cut, paste and paste-over-selection.
            press(Qt::Key_A, Qt::ControlModifier);
            press(Qt::Key_C, Qt::ControlModifier);
            check(QApplication::clipboard()->text() == QStringLiteral("Q") && st.palette.query == "Q",
                  "Ctrl+C copies the selected query text without changing it");
            press(Qt::Key_A, Qt::ControlModifier);
            QTest::keyClicks(canvas.get(), "alpha beta");
            check(st.palette.query == "alpha beta" && ui.inputCaretPos() == 10 && ui.inputAnchorPos() == 10,
                  "query can be retyped after selecting all");
            press(Qt::Key_A, Qt::ControlModifier);
            press(Qt::Key_X, Qt::ControlModifier);
            check(QApplication::clipboard()->text() == QStringLiteral("alpha beta") && st.palette.query.empty() &&
                      ui.inputCaretPos() == 0 && ui.inputAnchorPos() == 0,
                  "Ctrl+X copies the selection and removes it");
            press(Qt::Key_V, Qt::ControlModifier);
            check(st.palette.query == "alpha beta" && ui.inputCaretPos() == 10 && ui.inputAnchorPos() == 10,
                  "Ctrl+V pastes at the caret after a cut");
            press(Qt::Key_Left, Qt::ControlModifier);
            check(ui.inputCaretPos() == 6 && ui.inputAnchorPos() == 6, "Ctrl+Left jumps to the start of the word");
            press(Qt::Key_Left, Qt::ControlModifier);
            check(ui.inputCaretPos() == 0 && ui.inputAnchorPos() == 0, "Ctrl+Left again jumps to the previous word");
            press(Qt::Key_Right, Qt::ControlModifier);
            check(ui.inputCaretPos() == 6 && ui.inputAnchorPos() == 6, "Ctrl+Right jumps to the next word");
            press(Qt::Key_Right, Qt::ControlModifier);
            check(ui.inputCaretPos() == 10 && ui.inputAnchorPos() == 10, "Ctrl+Right again reaches the end");
            press(Qt::Key_Left, Qt::ControlModifier);
            press(Qt::Key_End, Qt::ShiftModifier);
            check(ui.inputAnchorPos() == 6 && ui.inputCaretPos() == 10 && ui.selectedFocusedText() == "beta",
                  "Shift+End selects to the end of the query");
            QApplication::clipboard()->setText("XYZ");
            QTest::qWait(10);
            press(Qt::Key_V, Qt::ControlModifier);
            check(st.palette.query == "alpha XYZ" && ui.inputCaretPos() == 9 && ui.inputAnchorPos() == 9,
                  "Ctrl+V replaces the selection with the clipboard text");

            // Word deletion.
            press(Qt::Key_A, Qt::ControlModifier);
            QTest::keyClicks(canvas.get(), "one two three");
            press(Qt::Key_Backspace, Qt::ControlModifier);
            check(st.palette.query == "one two " && ui.inputCaretPos() == 8 && ui.inputAnchorPos() == 8,
                  "Ctrl+Backspace deletes the previous word");
            press(Qt::Key_Backspace, Qt::ControlModifier);
            check(st.palette.query == "one " && ui.inputCaretPos() == 4 && ui.inputAnchorPos() == 4,
                  "Ctrl+Backspace again deletes the previous word and space");
            press(Qt::Key_A, Qt::ControlModifier);
            QTest::keyClicks(canvas.get(), "one two three");
            press(Qt::Key_Home);
            press(Qt::Key_Delete, Qt::ControlModifier);
            check(st.palette.query == "two three" && ui.inputCaretPos() == 0 && ui.inputAnchorPos() == 0,
                  "Ctrl+Delete deletes the next word");
            press(Qt::Key_Delete, Qt::ControlModifier);
            check(st.palette.query == "three" && ui.inputCaretPos() == 0 && ui.inputAnchorPos() == 0,
                  "Ctrl+Delete again deletes the next word and space");

            // Delete in the middle, and swallowed undo/redo.
            press(Qt::Key_A, Qt::ControlModifier);
            QTest::keyClicks(canvas.get(), "abc");
            press(Qt::Key_Home);
            press(Qt::Key_Right);
            press(Qt::Key_Delete);
            check(st.palette.query == "ac" && ui.inputCaretPos() == 1 && ui.inputAnchorPos() == 1,
                  "Delete removes the character at the caret");
            press(Qt::Key_Z, Qt::ControlModifier);
            press(Qt::Key_Y, Qt::ControlModifier);
            check(st.palette.query == "ac", "Ctrl+Z / Ctrl+Y are swallowed without typing control characters");

            // Single-line Up/Down must still navigate palette results.
            press(Qt::Key_A, Qt::ControlModifier);
            QTest::keyClicks(canvas.get(), "prod");
            canvas->repaint();
            check(st.palette.selected == 0 && st.palette.query == "prod",
                  "editing the query resets the palette highlight");
            press(Qt::Key_Down);
            check(st.palette.selected == 1 && st.palette.query == "prod" && ui.inputCaretPos() == 4,
                  "Down still moves the palette highlight while the query field is focused");
            press(Qt::Key_Up);
            check(st.palette.selected == 0 && ui.inputCaretPos() == 4,
                  "Up still moves the palette highlight while the query field is focused");

            press(Qt::Key_Escape);
            QTest::qWait(20);
            check(st.overlay == Overlay::None, "Escape closes the palette after the editing tests");
        }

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

        // ================= Host identities, multi-user editor and key import =================
        // ---- Sidebar identity expansion + per-user tabs ----
        st.applyScene("workspace");
        canvas->repaint();
        {
            Host* prod = st.hostByLabel("prod-web-01");
            check(prod && prod->identities.size() == 2, "workspace host prod-web-01 has two identities");
            if (prod) {
                const std::string hid = prod->id;
                const HostIdentity* defIdent = prod->defaultIdentity();
                const HostIdentity* rootIdent = prod->identityByUsername("root");
                check(defIdent && defIdent->username == "deploy" && defIdent->is_default,
                      "prod-web-01 default identity is deploy");
                check(rootIdent && rootIdent->username == "root" && !rootIdent->is_default,
                      "prod-web-01 also has a non-default root identity");
                if (defIdent && rootIdent) {
                    const std::string deployIdentId = defIdent->id;
                    const std::string rootIdentId = rootIdent->id;
                    check(hasHit(ui, "host-identities:" + hid), "multi-user host exposes an identities chevron hit");
                    check(!hasHit(ui, "host-identity:" + hid + ":" + deployIdentId) &&
                              !hasHit(ui, "host-identity:" + hid + ":" + rootIdentId),
                          "identity rows are hidden until the host is expanded");
                    QPoint chev = centerOf(ui, "host-identities:" + hid);
                    QTest::mouseClick(canvas.get(), Qt::LeftButton, Qt::NoModifier, chev);
                    QTest::qWait(20);
                    canvas->repaint();
                    check(st.expandedHosts.count(hid) == 1, "clicking the chevron expands the host identities");
                    QPoint deployRow = centerOf(ui, "host-identity:" + hid + ":" + deployIdentId);
                    QPoint rootRow = centerOf(ui, "host-identity:" + hid + ":" + rootIdentId);
                    check(deployRow != QPoint(-1, -1) && rootRow != QPoint(-1, -1) && rootRow.y() > deployRow.y(),
                          "expanded host lists the deploy and root identity rows");
                    const size_t tabsBefore = st.tabs.size();
                    Tab* deployTab = st.terminalTabForIdentity(hid, "deploy");
                    const int deployTabId = deployTab ? deployTab->id : -1;
                    check(deployTabId >= 0 && st.activeTab.value_or(-1) == deployTabId,
                          "workspace starts with the deploy session active");
                    // Opening the host row activates the existing default (deploy) session.
                    QPoint hostRow = centerOf(ui, "host-row:" + hid);
                    QTest::mouseClick(canvas.get(), Qt::LeftButton, Qt::NoModifier, hostRow);
                    QTest::qWait(20);
                    check(st.tabs.size() == tabsBefore && st.activeTab.value_or(-1) == deployTabId,
                          "opening the host row reuses the existing deploy tab");
                    // Root opens its own tab on the same host.
                    canvas->repaint();
                    rootRow = centerOf(ui, "host-identity:" + hid + ":" + rootIdentId);
                    QTest::mouseClick(canvas.get(), Qt::LeftButton, Qt::NoModifier, rootRow);
                    QTest::qWait(20);
                    Tab* rootTab = st.terminalTabForIdentity(hid, "root");
                    check(st.tabs.size() == tabsBefore + 1 && rootTab && rootTab->profile.username == "root" &&
                              rootTab->profile.host_id && *rootTab->profile.host_id == hid,
                          "clicking the root identity opens a separate session tab for the same host");
                    check(rootTab && rootTab->profile.identity_id && *rootTab->profile.identity_id == rootIdentId,
                          "the new session profile records the chosen identity id");
                    check(rootTab && st.activeTab.value_or(-1) == rootTab->id, "the new root session becomes active");
                    const int rootTabId = rootTab ? rootTab->id : -1;
                    // The deploy identity row reuses the original deploy tab (no duplicate session).
                    canvas->repaint();
                    deployRow = centerOf(ui, "host-identity:" + hid + ":" + deployIdentId);
                    QTest::mouseClick(canvas.get(), Qt::LeftButton, Qt::NoModifier, deployRow);
                    QTest::qWait(20);
                    check(st.tabs.size() == tabsBefore + 1 && st.activeTab.value_or(-1) == deployTabId,
                          "clicking the deploy identity reuses the existing deploy tab");
                    // Clean up the extra tab and collapse the identity list.
                    if (rootTabId >= 0)
                        st.dispatch("tab-close:" + std::to_string(rootTabId));
                    canvas->repaint();
                    check(st.tabs.size() == tabsBefore && !st.terminalTabForIdentity(hid, "root"),
                          "closing the extra tab leaves only the deploy session");
                    QPoint chev2 = centerOf(ui, "host-identities:" + hid);
                    QTest::mouseClick(canvas.get(), Qt::LeftButton, Qt::NoModifier, chev2);
                    QTest::qWait(20);
                    canvas->repaint();
                    check(st.expandedHosts.count(hid) == 0, "clicking the chevron again collapses the identities");
                    check(!hasHit(ui, "host-identity:" + hid + ":" + rootIdentId),
                          "collapsed host hides its identity rows again");
                }
            }
        }

        // ---- Multi-user host editor: add user, type username, set default, remove, save ----
        st.applyScene("workspace");
        canvas->repaint();
        {
            Host* prod = st.hostByLabel("prod-web-01");
            if (prod) {
                const std::string hid = prod->id;
                const HostIdentity* depBefore = prod->identityByUsername("deploy");
                const std::string deployIdBefore = depBefore ? depBefore->id : "";
                const int64_t deployStampBefore = depBefore ? depBefore->created_at : 0;
                st.dispatch("host-edit:" + hid);
                canvas->repaint();
                check(st.overlay == Overlay::HostEditor && st.hostForm.identities.size() == 2 &&
                          st.hostForm.selectedIdentity == 0 && st.hostForm.identities[0].username == "deploy" &&
                          st.hostForm.identities[0].isDefault && st.hostForm.identities[1].username == "root" &&
                          !st.hostForm.identities[1].isDefault,
                      "host editor loads one draft per identity with the default selected");
                check(hasHit(ui, "host-editor:identity:0") && hasHit(ui, "host-editor:identity:1") &&
                          hasHit(ui, "host-editor:identity-add") && hasHit(ui, "host-editor:save"),
                      "multi-user editor exposes identity chips, Add user and Save hits");
                // Authentication method tabs switch the selected identity draft.
                QPoint pwTab = centerOf(ui, "host-editor:auth:0");
                QPoint keyTab = centerOf(ui, "host-editor:auth:1");
                QPoint agentTab = centerOf(ui, "host-editor:auth:2");
                check(pwTab != QPoint(-1, -1) && keyTab != QPoint(-1, -1) && agentTab != QPoint(-1, -1),
                      "host editor exposes Password, SSH key and Agent authentication tabs");
                QTest::mouseClick(canvas.get(), Qt::LeftButton, Qt::NoModifier, keyTab);
                QTest::qWait(20);
                canvas->repaint();
                check(st.hostForm.identities[0].auth == "key" && hasHit(ui, "host-editor:key:0"),
                      "clicking SSH key switches authentication to key and shows the key list");
                agentTab = centerOf(ui, "host-editor:auth:2");
                QTest::mouseClick(canvas.get(), Qt::LeftButton, Qt::NoModifier, agentTab);
                QTest::qWait(20);
                canvas->repaint();
                check(st.hostForm.identities[0].auth == "agent",
                      "clicking Agent switches authentication to agent");
                pwTab = centerOf(ui, "host-editor:auth:0");
                QTest::mouseClick(canvas.get(), Qt::LeftButton, Qt::NoModifier, pwTab);
                QTest::qWait(20);
                canvas->repaint();
                check(st.hostForm.identities[0].auth == "password" && hasHit(ui, "host-editor:password"),
                      "clicking Password switches authentication back to password");
                QPoint addUser = centerOf(ui, "host-editor:identity-add");
                QTest::mouseClick(canvas.get(), Qt::LeftButton, Qt::NoModifier, addUser);
                QTest::qWait(20);
                canvas->repaint();
                check(st.hostForm.identities.size() == 3 && st.hostForm.selectedIdentity == 2,
                      "Add user appends a draft and selects it");
                QPoint unameField = centerOf(ui, "host-editor:username");
                check(unameField != QPoint(-1, -1), "the selected identity username field has a hit");
                QTest::mouseClick(canvas.get(), Qt::LeftButton, Qt::NoModifier, unameField);
                QTest::qWait(10);
                canvas->setFocus();
                QTest::keyClicks(canvas.get(), "ops");
                QTest::qWait(20);
                check(st.hostForm.identities.size() == 3 && st.hostForm.identities[2].username == "ops",
                      "typing edits the selected identity draft");
                canvas->repaint();
                QPoint setDefault = centerOf(ui, "host-editor:identity-default");
                check(setDefault != QPoint(-1, -1), "a non-default user exposes the Set default action");
                QTest::mouseClick(canvas.get(), Qt::LeftButton, Qt::NoModifier, setDefault);
                QTest::qWait(20);
                check(st.hostForm.identities[2].isDefault && !st.hostForm.identities[0].isDefault &&
                          !st.hostForm.identities[1].isDefault,
                      "Set default moves the default flag to the selected user");
                st.dispatch("host-editor:identity-add");
                check(st.hostForm.identities.size() == 4 && st.hostForm.selectedIdentity == 3,
                      "Add user again appends a fourth empty draft");
                st.dispatch("host-editor:identity-remove");
                check(st.hostForm.identities.size() == 3 && st.hostForm.selectedIdentity == 2,
                      "Remove user drops the selected draft and clamps the selection");
                st.dispatch("host-editor:save");
                canvas->repaint();
                Host* saved = st.hostById(hid);
                HostIdentity* dep = saved ? saved->identityByUsername("deploy") : nullptr;
                HostIdentity* rt = saved ? saved->identityByUsername("root") : nullptr;
                HostIdentity* ops = saved ? saved->identityByUsername("ops") : nullptr;
                check(st.overlay == Overlay::None && saved && saved->identities.size() == 3 && dep && rt && ops,
                      "saving the host persists all three identities and closes the editor");
                check(ops && ops->is_default && dep && !dep->is_default && rt && !rt->is_default,
                      "the saved host keeps exactly one default identity (ops)");
                check(dep && dep->id == deployIdBefore && dep->created_at == deployStampBefore,
                      "editing preserves existing identity ids and timestamps");
            }
        }

        // ---- Duplicate username (case-insensitive) is rejected, host unchanged ----
        st.applyScene("workspace");
        {
            Host* prod = st.hostByLabel("prod-web-01");
            const std::string hid = prod ? prod->id : "";
            if (prod) {
                st.dispatch("host-edit:" + hid);
                st.dispatch("host-editor:identity-add");
                st.hostForm.identities[2].username = "ROOT";
                st.dispatch("host-editor:save");
                check(st.overlay == Overlay::HostEditor && st.hostForm.identities.size() == 3 &&
                          st.hostForm.selectedIdentity == 2 &&
                          st.hostForm.identities[2].usernameError == "Each user can appear only once on this host.",
                      "duplicate username (case-insensitive) selects the draft and reports the error");
                check(st.hostById(hid) && st.hostById(hid)->identities.size() == 2,
                      "failed validation leaves the saved host unchanged");
                st.dispatch("overlay:close");
            }
        }

        // ---- New host: duplicate server rejected; multi-user new host saves ----
        st.applyScene("workspace");
        {
            const size_t hostsBefore = st.data.hosts.size();
            st.dispatch("new-host");
            check(st.overlay == Overlay::HostEditor && st.hostForm.identities.size() == 1 &&
                      st.hostForm.identities[0].isDefault,
                  "new host editor starts with one default user draft");
            st.hostForm.label = "prod-web-01-second";
            st.hostForm.hostname = "10.24.8.11";
            st.hostForm.port = "22";
            st.hostForm.identities[0].username = "deploy";
            st.dispatch("host-editor:save");
            check(st.overlay == Overlay::HostEditor &&
                      st.hostForm.actionError ==
                          "A host with 10.24.8.11:22 already exists (prod-web-01). Edit that host to add another "
                          "user." &&
                      st.data.hosts.size() == hostsBefore,
                  "a second host for the same server is rejected with an actionable message");
            st.hostForm.label = "build-agent-09";
            st.hostForm.hostname = "10.24.99.9";
            st.hostForm.port = "2200";
            st.hostForm.identities[0].username = "deploy";
            st.dispatch("host-editor:identity-add");
            st.hostForm.identities[1].username = "ops";
            st.dispatch("host-editor:save");
            Host* added = st.hostByLabel("build-agent-09");
            check(st.overlay == Overlay::None && added && added->port == 2200 && added->identities.size() == 2 &&
                      added->identities[0].username == "deploy" && added->identities[1].username == "ops" &&
                      added->identities[0].is_default && !added->identities[1].is_default,
                  "a new host saves multiple users with exactly one default identity");
        }

        // ---- Keychain import form: choose/scan controls, candidate pick, error and cancel ----
        st.applyScene("workspace");
        canvas->repaint();
        {
            st.dispatch("tool-keys");
            canvas->repaint();
            QPoint importTab = centerOf(ui, "key-form:import");
            check(st.overlay == Overlay::Keychain && importTab != QPoint(-1, -1),
                  "keychain exposes the Import key tab");
            QTest::mouseClick(canvas.get(), Qt::LeftButton, Qt::NoModifier, importTab);
            QTest::qWait(20);
            canvas->repaint();
            check(st.keychain.form == KeyForm::Import, "clicking Import key opens the import form");
            check(hasHit(ui, "key-form:pick-file") && hasHit(ui, "key-form:scan-ssh"),
                  "import form exposes Choose private key and Scan ~/.ssh buttons");
            // Scroll the detail column to the bottom so the submit row is visible on short windows too.
            ui.scrollOffsets["keychain-detail"] = 10000.0f;
            canvas->repaint();
            check(hasHit(ui, "keychain:name") && hasHit(ui, "keychain:passphrase") &&
                      hasHit(ui, "keychain:submit-form"),
                  "import form exposes name, passphrase and Import key controls");
            ui.scrollOffsets["keychain-detail"] = 0.0f;
            canvas->repaint();
            // Pick a scanned candidate from the list.
            KeyImportCandidate cand;
            cand.path = "C:/fake/ssh/id_ui_test";
            cand.name = "id_ui_test";
            cand.key_type = "ssh-ed25519";
            cand.fingerprint_sha256 = "SHA256:uiTestFakeFingerprint000000000000000000000000";
            cand.encrypted = true;
            cand.already_imported = false;
            st.keychain.importCandidates = {cand};
            canvas->repaint();
            QPoint candRow = centerOf(ui, "key-import-pick:0");
            check(candRow != QPoint(-1, -1), "scanned candidates render as clickable rows");
            QTest::mouseClick(canvas.get(), Qt::LeftButton, Qt::NoModifier, candRow);
            QTest::qWait(20);
            canvas->repaint();
            check(st.keychain.importPath == cand.path && st.keychain.importKeyType == "ssh-ed25519" &&
                      st.keychain.importFingerprint == cand.fingerprint_sha256 && st.keychain.importEncrypted &&
                      st.keychain.name == "id_ui_test" && st.keychain.actionError.empty(),
                  "picking a candidate fills the import preview and key name");
            // An unreadable key file reports an error and clears any stale preview.
            st.keychain.importPath = "C:/definitely/missing/cppterm-id_test";
            st.dispatch("key-form:pick-file");
            check(!st.keychain.actionError.empty() && st.keychain.importFingerprint.empty() &&
                      st.keychain.importKeyType.empty() && st.keychain.importPublicKey.empty() &&
                      !st.keychain.importEncrypted,
                  "choosing an unreadable key file reports an error and clears the preview");
            // Cancel clears the form state.
            st.dispatch("key-form:cancel");
            check(st.keychain.form == KeyForm::None && st.keychain.importPath.empty() &&
                      st.keychain.importCandidates.empty() && st.keychain.importFingerprint.empty() &&
                      st.keychain.actionError.empty(),
                  "Cancel clears the import form and its candidates");
            st.dispatch("overlay:close");
            canvas->repaint();
            check(st.overlay == Overlay::None, "keychain closes cleanly after the import test");
        }

        // ---- Keychain import form: click places the caret inside a textField ----
        st.applyScene("workspace");
        canvas->repaint();
        {
            st.dispatch("tool-keys");
            canvas->repaint();
            check(st.overlay == Overlay::Keychain, "keychain overlay opens for the caret click test");
            QPoint importTab = centerOf(ui, "key-form:import");
            check(importTab != QPoint(-1, -1), "keychain Import key tab is present for the caret click test");
            QTest::mouseClick(canvas.get(), Qt::LeftButton, Qt::NoModifier, importTab);
            QTest::qWait(20);
            canvas->repaint();
            check(st.keychain.form == KeyForm::Import, "keychain import form opens for the caret click test");
            st.keychain.name = "abcd";
            ui.scrollOffsets["keychain-detail"] = 10000.0f;
            canvas->repaint();
            Rect nameR = rectOfHit(ui, "keychain:name");
            check(nameR.w > 0, "keychain name field is visible in the scrolled import form");
            float xAfterAb = nameR.x + 10.0f + gfx.textWidth("ab", ts::BODY);
            QPoint clickPos((int)std::lround(xAfterAb), (int)std::lround(nameR.y + nameR.h * 0.5f));
            QTest::mouseClick(canvas.get(), Qt::LeftButton, Qt::NoModifier, clickPos);
            QTest::qWait(20);
            canvas->repaint();
            check(ui.focus == "keychain:name" && ui.inputCaretPos() == 2 && ui.inputAnchorPos() == 2,
                  "clicking a text field places the caret at the nearest character boundary");
            QTest::keyClicks(canvas.get(), "X");
            check(st.keychain.name == "abXcd" && ui.inputCaretPos() == 3 && ui.inputAnchorPos() == 3,
                  "typing after a click inserts at the clicked position (not appended)");

            // Drag-select inside the field, then replace the selection.
            canvas->repaint();
            nameR = rectOfHit(ui, "keychain:name");
            float xStart = nameR.x + 10.0f;
            float xEnd = nameR.x + 10.0f + gfx.textWidth("abXcd", ts::BODY);
            int cy = (int)std::lround(nameR.y + nameR.h * 0.5f);
            movePtr(QPoint((int)std::lround(xStart), cy));
            pressPtr(QPoint((int)std::lround(xStart), cy));
            movePtr(QPoint((int)std::lround(xEnd), cy));
            releasePtr(QPoint((int)std::lround(xEnd), cy));
            QTest::qWait(10);
            canvas->repaint();
            check(ui.selectedFocusedText() == "abXcd", "dragging across a text field selects the dragged range");
            QTest::keyClicks(canvas.get(), "Z");
            check(st.keychain.name == "Z" && ui.inputCaretPos() == 1 && ui.inputAnchorPos() == 1,
                  "typing replaces the dragged selection");

            // Drag selection with a paint between press and drag: the anchor must stay at the press.
            st.keychain.name = "abcdef";
            canvas->repaint();
            nameR = rectOfHit(ui, "keychain:name");
            xStart = nameR.x + 10.0f + gfx.textWidth("ab", ts::BODY);
            xEnd = nameR.x + 10.0f + gfx.textWidth("abcdef", ts::BODY);
            cy = (int)std::lround(nameR.y + nameR.h * 0.5f);
            QPoint pressPt((int)std::lround(xStart), cy);
            QPoint dragPt((int)std::lround(xEnd), cy);
            movePtr(pressPt);
            pressPtr(pressPt);
            canvas->repaint();  // a paint between press and drag consumes the click pointer
            check(ui.inputCaretPos() == 2 && ui.inputAnchorPos() == 2,
                  "press paint places the caret at the pressed position");
            movePtr(dragPt);
            canvas->repaint();  // drag update after a paint still anchors at the press point
            check(ui.inputAnchorPos() == 2 && ui.inputCaretPos() == 6 && ui.selectedFocusedText() == "cdef",
                  "drag selection keeps the original press anchor across a paint");
            releasePtr(dragPt);
            QTest::qWait(10);
            canvas->repaint();
            check(ui.inputAnchorPos() == 2 && ui.inputCaretPos() == 6,
                  "selection anchor and caret persist after releasing the drag");
            QTest::keyClicks(canvas.get(), "W");
            check(st.keychain.name == "abW" && ui.inputCaretPos() == 3 && ui.inputAnchorPos() == 3,
                  "typing replaces the selection after a drag with an intermediate paint");
            ui.scrollOffsets["keychain-detail"] = 0.0f;
            st.dispatch("overlay:close");
            canvas->repaint();
            check(st.overlay == Overlay::None, "keychain closes after the text field caret test");
        }

        // ---- Masked secure field: arrows/selection/click map to the underlying value ----
        st.applyScene("locked");
        canvas->repaint();
        {
            Rect pwR = rectOfHit(ui, "locked-password");
            check(pwR.w > 0 && st.mode == AppMode::Locked, "locked scene shows the masked password field");
            QPoint pwCenter((int)std::lround(pwR.cx()), (int)std::lround(pwR.cy()));
            QTest::mouseClick(canvas.get(), Qt::LeftButton, Qt::NoModifier, pwCenter);
            QTest::qWait(20);
            canvas->repaint();
            check(ui.focus == "locked-password" && st.locked.password.empty(),
                  "clicking the password field focuses it");
            QTest::keyClicks(canvas.get(), "abcd");
            check(st.locked.password == "abcd" && ui.inputCaretPos() == 4 && ui.inputAnchorPos() == 4,
                  "typing fills the masked password field");
            QTest::keyClick(canvas.get(), Qt::Key_Left);
            check(ui.inputCaretPos() == 3 && ui.inputAnchorPos() == 3, "Left moves the masked field caret");
            QTest::keyClick(canvas.get(), Qt::Key_Left, Qt::ShiftModifier);
            check(ui.inputCaretPos() == 2 && ui.inputAnchorPos() == 3 && ui.selectedFocusedText() == "c",
                  "Shift+Left selects a character in the masked field");
            QTest::keyClicks(canvas.get(), "Z");
            check(st.locked.password == "abZd" && ui.inputCaretPos() == 3 && ui.inputAnchorPos() == 3,
                  "typing replaces the selection in the masked field");
            canvas->repaint();
            pwR = rectOfHit(ui, "locked-password");
            float bulletW = gfx.textWidth("\xE2\x80\xA2", ts::BODY);
            QPoint clickAfter2((int)std::lround(pwR.x + 10.0f + 2.0f * bulletW), (int)std::lround(pwR.cy()));
            QTest::mouseClick(canvas.get(), Qt::LeftButton, Qt::NoModifier, clickAfter2);
            QTest::qWait(20);
            canvas->repaint();
            check(ui.inputCaretPos() == 2 && ui.inputAnchorPos() == 2,
                  "clicking a masked field places the caret by bullet position");
            QTest::keyClicks(canvas.get(), "Q");
            check(st.locked.password == "abQZd" && ui.inputCaretPos() == 3 && ui.inputAnchorPos() == 3,
                  "typing in the masked field inserts at the clicked position");
            st.locked.password = "\xC3\xA9"
                                 "a";
            canvas->repaint();
            QTest::keyClick(canvas.get(), Qt::Key_Home);
            QTest::keyClick(canvas.get(), Qt::Key_Delete);
            check(st.locked.password == "a" && ui.inputCaretPos() == 0 && ui.inputAnchorPos() == 0,
                  "Delete removes a whole UTF-8 codepoint in the masked field");
        }
        st.applyScene("workspace");
        canvas->repaint();

        // ---- Multiline textArea: Home/End/Up/Down, selection and newline normalization ----
        st.applyScene("workspace");
        canvas->repaint();
        {
            st.dispatch("tool-snippets");
            canvas->repaint();
            check(st.overlay == Overlay::Snippets && hasHit(ui, "snippets:command"),
                  "snippets overlay exposes the multiline command field");
            st.snippet.command = "alpha\nbeta\ngamma";
            canvas->repaint();
            Rect cmdR = rectOfHit(ui, "snippets:command");
            QPoint cmdClick((int)std::lround(cmdR.cx()), (int)std::lround(cmdR.cy()));
            QTest::mouseClick(canvas.get(), Qt::LeftButton, Qt::NoModifier, cmdClick);
            QTest::qWait(20);
            canvas->repaint();
            check(ui.focus == "snippets:command" && ui.focusedInput() == &st.snippet.command &&
                      ui.focusedInputIsMultiline(),
                  "clicking the command textArea focuses a multiline input");
            QTest::keyClick(canvas.get(), Qt::Key_Home, Qt::ControlModifier);
            check(ui.inputCaretPos() == 0 && ui.inputAnchorPos() == 0, "Ctrl+Home jumps to the document start");
            QTest::keyClick(canvas.get(), Qt::Key_End);
            check(ui.inputCaretPos() == 5 && ui.inputAnchorPos() == 5, "End jumps to the logical line end");
            QTest::keyClick(canvas.get(), Qt::Key_Down);
            check(ui.inputCaretPos() == 10 && ui.inputAnchorPos() == 10,
                  "Down moves to the next logical line, clamping the column");
            QTest::keyClick(canvas.get(), Qt::Key_Home);
            check(ui.inputCaretPos() == 6 && ui.inputAnchorPos() == 6, "Home jumps to the logical line start");
            QTest::keyClicks(canvas.get(), "X");
            check(st.snippet.command == "alpha\nXbeta\ngamma" && ui.inputCaretPos() == 7 && ui.inputAnchorPos() == 7,
                  "typing inserts in the middle of a multiline value");
            QTest::keyClick(canvas.get(), Qt::Key_End, Qt::ShiftModifier);
            check(ui.inputCaretPos() == 11 && ui.inputAnchorPos() == 7 && ui.selectedFocusedText() == "beta",
                  "Shift+End selects to the logical line end in a textArea");
            QTest::keyClicks(canvas.get(), "Y");
            check(st.snippet.command == "alpha\nXY\ngamma" && ui.inputCaretPos() == 8 && ui.inputAnchorPos() == 8,
                  "typing replaces the multiline selection");
            QTest::keyClick(canvas.get(), Qt::Key_Up);
            check(ui.inputCaretPos() == 2 && ui.inputAnchorPos() == 2,
                  "Up moves to the previous logical line keeping the column");
            QTest::keyClicks(canvas.get(), "?");
            check(st.snippet.command == "al?pha\nXY\ngamma" && ui.inputCaretPos() == 3,
                  "typing after Up inserts on the previous line");
            QTest::keyClick(canvas.get(), Qt::Key_End, Qt::ControlModifier);
            check(ui.inputCaretPos() == st.snippet.command.size(), "Ctrl+End jumps to the document end");
            QTest::keyClick(canvas.get(), Qt::Key_Home, Qt::ControlModifier);
            check(ui.inputCaretPos() == 0, "Ctrl+Home returns to the document start");

            // Paste normalizes CRLF/CR to '\n' and replaces the selection.
            QApplication::clipboard()->setText("p\r\nq");
            QTest::keyClick(canvas.get(), Qt::Key_A, Qt::ControlModifier);
            QTest::keyClick(canvas.get(), Qt::Key_V, Qt::ControlModifier);
            check(st.snippet.command == "p\nq" && ui.inputCaretPos() == 3 && ui.inputAnchorPos() == 3,
                  "multiline paste replaces the selection and normalizes CRLF to LF");
            QTest::keyClick(canvas.get(), Qt::Key_Home, Qt::ControlModifier);
            QTest::keyClick(canvas.get(), Qt::Key_End);
            check(ui.inputCaretPos() == 1 && ui.inputAnchorPos() == 1, "End stays on the first logical line");
            QTest::keyClick(canvas.get(), Qt::Key_Down);
            check(ui.inputCaretPos() == 3 && ui.inputAnchorPos() == 3, "Down clamps to the second line length");
            QTest::keyClick(canvas.get(), Qt::Key_Up);
            check(ui.inputCaretPos() == 1 && ui.inputAnchorPos() == 1, "Up restores the original column when possible");

            // Single-line fields strip newlines from pasted text.
            st.snippet.name.clear();
            canvas->repaint();
            Rect nameR = rectOfHit(ui, "snippets:name");
            QTest::mouseClick(canvas.get(), Qt::LeftButton, Qt::NoModifier,
                              QPoint((int)std::lround(nameR.cx()), (int)std::lround(nameR.cy())));
            QTest::qWait(20);
            canvas->repaint();
            check(ui.focus == "snippets:name" && !ui.focusedInputIsMultiline(),
                  "single-line snippet name field is focused");
            QApplication::clipboard()->setText("x\r\ny\nz");
            QTest::keyClick(canvas.get(), Qt::Key_V, Qt::ControlModifier);
            check(st.snippet.name == "xyz" && ui.inputCaretPos() == 3 && ui.inputAnchorPos() == 3,
                  "single-line paste strips newlines");
            QTest::keyClick(canvas.get(), Qt::Key_Escape);
            QTest::qWait(20);
            check(st.overlay == Overlay::None, "Escape closes the snippets overlay after textArea tests");
        }

        // ---- Keychain empty-state scroll regression: scrolling down moves the form up ----
        st.applyScene("workspace");
        canvas->repaint();
        {
            st.data.keys.clear();
            ui.scrollOffsets.erase("keychain-empty");
            ui.scrollOffsets.erase("keychain-detail");
            st.openKeychain("tool-keys");
            canvas->repaint();
            check(st.overlay == Overlay::Keychain && st.data.keys.empty() && !st.keychain.selected,
                  "empty keychain can be opened for the scroll regression test");
            st.dispatch("key-form:import");
            canvas->repaint();
            check(st.keychain.form == KeyForm::Import, "empty keychain opens the import form");
            KeyImportCandidate cand;
            cand.path = "C:/fake/ssh/id_scroll_test";
            cand.name = "id_scroll_test";
            cand.key_type = "ssh-ed25519";
            cand.fingerprint_sha256 = "SHA256:scrollRegression000000000000000000000000000000000";
            cand.encrypted = true;
            cand.already_imported = false;
            st.keychain.importCandidates = {cand};
            st.keychain.importPath = cand.path;
            st.keychain.importKeyType = cand.key_type;
            st.keychain.importFingerprint = cand.fingerprint_sha256;
            st.keychain.importPublicKey =
                "ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAIScrollRegressionPublicKeyPlaceholder0000000000000000";
            st.keychain.importEncrypted = true;
            st.keychain.name = "id_scroll_test";
            canvas->repaint();
            const char* watchIds[] = {"key-form:pick-file", "key-import-pick:0", "keychain:name", "keychain:passphrase",
                                      "keychain:submit-form"};
            std::vector<std::pair<std::string, float>> before;
            for (const char* id : watchIds) {
                Rect r = rectOfHit(ui, id);
                before.emplace_back(id, r.w > 0 ? r.y : -10000.0f);
            }
            ui.scrollOffsets["keychain-empty"] = 10000.0f;
            canvas->repaint();
            Rect dlg = rectOfHit(ui, "keychain:dialog");
            Rect submitR = rectOfHit(ui, "keychain:submit-form");
            Rect nameR = rectOfHit(ui, "keychain:name");
            Rect passR = rectOfHit(ui, "keychain:passphrase");
            check(dlg.w > 0 && submitR.w > 0 && nameR.w > 0 && passR.w > 0,
                  "scrolled empty keychain form exposes name, passphrase and submit hits");
            auto inDialog = [&](const Rect& r) {
                return r.w > 0 && r.y >= dlg.y - 0.5f && r.b() <= dlg.b() + 0.5f;
            };
            check(inDialog(submitR) && inDialog(nameR) && inDialog(passR),
                  "scrolled import form hits stay inside the dialog viewport");
            bool movedUp = false, compared = false;
            for (size_t i = 0; i < before.size(); ++i) {
                Rect now = rectOfHit(ui, before[i].first);
                if (before[i].second > -9999.0f && now.w > 0) {
                    compared = true;
                    std::printf("info scroll key=%s before=%.1f after=%.1f\n", before[i].first.c_str(),
                                before[i].second, now.y);
                    if (now.y < before[i].second - 1.0f)
                        movedUp = true;
                }
            }
            check(compared && movedUp, "scrolling down moved the import form content up");
            ui.scrollOffsets["keychain-empty"] = 0.0f;
            st.dispatch("overlay:close");
            canvas->repaint();
            check(st.overlay == Overlay::None, "empty keychain closes after the scroll regression test");
        }

        // ---- Tab right-click context menu ----
        st.applyScene("workspace");
        canvas->repaint();
        check(st.tabs.size() >= 1, "workspace has a tab for the context menu test");
        if (!st.tabs.empty()) {
            int tabId = st.tabs.front().id;
            QPoint tabPt = centerOf(ui, "tab:" + std::to_string(tabId));
            check(tabPt != QPoint(-1, -1), "tab chip hit is present");
            QTest::mouseClick(canvas.get(), Qt::RightButton, Qt::NoModifier, tabPt);
            QTest::qWait(10);
            canvas->repaint();
            check(st.overlay == Overlay::TabMenu && hasHit(ui, "tab-menu:close") && hasHit(ui, "tab-menu:close-all"),
                  "right-clicking a tab opens Close / Close all menu");
            QPoint closeAllPt = centerOf(ui, "tab-menu:close-all");
            QTest::mouseClick(canvas.get(), Qt::LeftButton, Qt::NoModifier, closeAllPt);
            QTest::qWait(10);
            canvas->repaint();
            check(st.overlay == Overlay::None && st.tabs.empty(), "Close all closes every tab");
        }
        st.applyScene("workspace");
        st.dispatch("host-row:" + st.data.hosts[1].id);
        canvas->repaint();
        size_t tabsBeforeClose = st.tabs.size();
        check(tabsBeforeClose >= 2, "second host opens a second tab");
        if (tabsBeforeClose >= 2) {
            int tabId = st.tabs.back().id;
            QPoint tabPt = centerOf(ui, "tab:" + std::to_string(tabId));
            QTest::mouseClick(canvas.get(), Qt::RightButton, Qt::NoModifier, tabPt);
            QTest::qWait(10);
            canvas->repaint();
            QPoint closePt = centerOf(ui, "tab-menu:close");
            QTest::mouseClick(canvas.get(), Qt::LeftButton, Qt::NoModifier, closePt);
            QTest::qWait(10);
            canvas->repaint();
            check(st.overlay == Overlay::None && st.tabs.size() == tabsBeforeClose - 1,
                  "Close closes only the clicked tab");
        }

        // ---- Wheel over nested SSH-key radio list chains to the outer editor scroll ----
        st.applyScene("workspace");
        st.dispatch("host-edit:" + st.data.hosts.front().id);
        ui.scrollOffsets.erase("host-editor-body");
        ui.scrollOffsets.erase("host-editor-key-list");
        canvas->repaint();
        if (!hasHit(ui, "host-editor:key:0")) {
            QPoint keyTab = centerOf(ui, "host-editor:auth:1");
            if (keyTab != QPoint(-1, -1)) {
                QTest::mouseClick(canvas.get(), Qt::LeftButton, Qt::NoModifier, keyTab);
                QTest::qWait(10);
                canvas->repaint();
            }
        }
        for (int i = 0; i < 20 && !hasHit(ui, "host-editor:key:0"); ++i) {
            ui.scrollOffsets["host-editor-body"] += 40.0f;
            canvas->repaint();
        }
        QPoint keyRowPt = centerOf(ui, "host-editor:key:0");
        check(keyRowPt != QPoint(-1, -1), "SSH key radio row is visible in host editor");
        if (keyRowPt != QPoint(-1, -1)) {
            float beforeOuter = ui.scrollOffsets["host-editor-body"];
            for (int i = 0; i < 4; ++i) {
                QWheelEvent w(QPointF(keyRowPt), canvas->mapToGlobal(keyRowPt), QPoint(), QPoint(0, -120),
                              Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
                QApplication::sendEvent(canvas.get(), &w);
                canvas->repaint();
            }
            check(ui.scrollOffsets["host-editor-body"] > beforeOuter,
                  "wheel over the SSH key radio list still scrolls the host editor");
        }
        st.closeOverlay();
        st.applyScene("workspace");
        canvas->repaint();

        // ---- Keychain ~/.ssh scan runs off the UI thread ----
        {
            std::error_code scanEc;
            fs::path fakeHome = fs::temp_directory_path() / "cppterm_ui_sshscan_home";
            fs::remove_all(fakeHome, scanEc);
            fs::create_directories(fakeHome / ".ssh", scanEc);
            SshKey scanKey;
            std::string scanArmor;
            check(cppterm::generateEd25519OpenSshKey("id_scan_test", "scan@test", scanKey, scanArmor),
                  "test key generated for async scan");
            {
                std::ofstream f(fakeHome / ".ssh" / "id_scan_test", std::ios::binary | std::ios::trunc);
                f.write(scanArmor.data(), (std::streamsize)scanArmor.size());
            }
            const QByteArray oldHome = qgetenv("HOME");
            const QByteArray oldProfile = qgetenv("USERPROFILE");
            const QByteArray fakePath = QByteArray::fromStdString(fakeHome.string());
            qputenv("HOME", fakePath);
            qputenv("USERPROFILE", fakePath);
            st.applyScene("workspace");
            st.dispatch("tool-keys");
            st.dispatch("key-form:import");
            canvas->repaint();
            st.dispatch("key-form:scan-ssh");
            check(st.keychain.scanning && st.keychain.importCandidates.empty(),
                  "scan returns immediately and marks the scan active");
            for (int i = 0; i < 400 && st.keychain.scanning; ++i) {
                st.tick(cppterm::qt::monoNow());
                QTest::qWait(2);
            }
            check(!st.keychain.scanning && st.keychain.importCandidates.size() == 1 &&
                      st.keychain.importCandidates[0].name == "id_scan_test" &&
                      st.keychain.importPath == st.keychain.importCandidates[0].path,
                  "worker scan result fills the import form on the UI tick");
            qputenv("HOME", oldHome);
            qputenv("USERPROFILE", oldProfile);
            fs::remove_all(fakeHome, scanEc);
            st.dispatch("overlay:close");
            canvas->repaint();
        }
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
