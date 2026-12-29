// Qt 6 desktop front-end: native window / IME / clipboard / file dialogs + GPU (QOpenGLWidget + QPainter)
// or raster rendering of the CppTerm UI. Reuses the complete application, paint and backend layers.
#include "app_qt.h"
#include "core/updater.h"
#include "persistence/vault.h"

#include <QApplication>
#include <QIcon>
#include <QSurfaceFormat>
#include <QTimer>
#include <QStyleHints>
#include <QElapsedTimer>
#include <QDir>
#include <QFile>
#include <QTextStream>
#include <QDateTime>
#include <QScreen>
#include <QMutex>
#include <cstdio>
#include <cmath>
#include <ctime>
#include <cstdlib>
#include <cstring>
#include <memory>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {
QString uiLogPath() {
    return QDir(QDir::tempPath()).filePath("cppterm-ui.log");
}
void uiLog(const QString& msg) {
    QFile f(uiLogPath());
    if (f.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
        QTextStream ts(&f);
        ts << QDateTime::currentDateTime().toString(Qt::ISODate) << " " << msg << "\n";
    }
}
void uiMsgHandler(QtMsgType type, const QMessageLogContext&, const QString& msg) {
    static QMutex m;
    QMutexLocker lk(&m);
    const char* tag = type == QtDebugMsg      ? "debug"
                      : type == QtInfoMsg     ? "info"
                      : type == QtWarningMsg  ? "warn"
                      : type == QtCriticalMsg ? "crit"
                                              : "fatal";
    uiLog(QString("qt-%1: %2").arg(tag, msg));
    std::fprintf(stderr, "qt-%s: %s\n", tag, msg.toLocal8Bit().constData());
}
QIcon loadAppIcon(const std::string& assetsDir) {
    const QString branding = QString::fromStdString(assetsDir) + "/branding/";
    QIcon icon;
    // Load every native size so the Windows taskbar, Task Manager, Alt-Tab and title bars can pick
    // a crisp small icon instead of downscaling the 256 px artwork.
    for (const char* size : {"16", "24", "32", "48", "64", "128", "256"}) {
        const QString path = branding + "icon-" + size + ".png";
        if (QFile::exists(path))
            icon.addFile(path);
    }
    if (icon.isNull()) {
        const QString ico = branding + "favicon.ico";
        if (QFile::exists(ico))
            icon.addFile(ico);
    }
    return icon;
}
#ifdef _WIN32
// Stable taskbar identity: the single-file launcher runs the extracted copy from a
// version-specific %LOCALAPPDATA%\CppTerm\runtime\<bundleId>\cppterm.exe, so without an explicit
// AppUserModelID Windows treats each update as a different app. shell32 is already linked by Qt.
void setAppUserModelId() {
    using SetAumidFn = HRESULT(WINAPI*)(PCWSTR);
    HMODULE shell = GetModuleHandleW(L"shell32.dll");
    if (!shell)
        shell = LoadLibraryW(L"shell32.dll");
    if (!shell)
        return;
    auto setAumid = reinterpret_cast<SetAumidFn>(GetProcAddress(shell, "SetCurrentProcessExplicitAppUserModelID"));
    if (setAumid)
        setAumid(L"OmSoft.CppTerm");
}
#endif
}  // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
    setAppUserModelId();
#endif
    qInstallMessageHandler(uiMsgHandler);
    QFile::remove(uiLogPath());
    uiLog("=== CppTerm Qt start ===");
    QApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
    QApplication qapp(argc, argv);
    QCoreApplication::setApplicationName("CppTerm");
    QCoreApplication::setOrganizationName("CppTerm");
    QCoreApplication::setApplicationVersion(QString::fromLatin1(CURRENT_VERSION));

    const QStringList args = QCoreApplication::arguments();
    // Raster is the default: it paints through Qt's raster backing store on every desktop/session
    // and never depends on the OpenGL driver. GPU (QOpenGLWidget) is opt-in via --render gl or
    // CPPTERM_RENDER=gl and falls back to raster if no frame gets presented.
    std::string scene, snapPath, treePath, shotPath, sizeStr = "1280x800", renderer = "raster";
    if (const char* renv = std::getenv("CPPTERM_RENDER"); renv && *renv)
        renderer = renv;
    float scale = -1.0f;
    int benchFrames = 0;
    bool listScenes = false, help = false, liveFlag = false, demoFlag = false;
    for (int i = 1; i < args.size(); ++i) {
        const QString& a = args[i];
        auto next = [&]() -> QString {
            return (i + 1 < args.size()) ? args[++i] : QString();
        };
        if (a == "--scene")
            scene = next().toStdString();
        else if (a == "--snap")
            snapPath = next().toStdString();
        else if (a == "--tree")
            treePath = next().toStdString();
        else if (a == "--shot")
            shotPath = next().toStdString();
        else if (a == "--size")
            sizeStr = next().toStdString();
        else if (a == "--scale") {
            bool ok = false;
            float v = next().toFloat(&ok);
            if (ok)
                scale = v;
        } else if (a == "--bench-frames")
            benchFrames = next().toInt();
        else if (a == "--render")
            renderer = next().toStdString();
        else if (a.startsWith("--render="))
            renderer = a.mid(9).toStdString();
        else if (a == "--list-scenes")
            listScenes = true;
        else if (a == "--help" || a == "-h")
            help = true;
        else if (a == "--live")
            liveFlag = true;
        else if (a == "--demo")
            demoFlag = true;
        else if (a.startsWith("--scene="))
            scene = a.mid(8).toStdString();
    }
    if (help) {
        std::printf(
            "CppTerm (C++ / Qt 6) " CPPTERM_VERSION
            "\nUsage: cppterm [--scene <name>] [--snap out.png] [--size 1280x800] [--scale "
            "2] [--demo|--live] [--render raster|gl] [--shot out.png] [--bench-frames N] [--list-scenes]\n"
            "  --render raster  QWidget raster canvas (default: works on every desktop/session, lowest RAM, fastest "
            "startup)\n"
            "  --render gl      GPU-backed QOpenGLWidget canvas (opt-in; falls back to raster if no frame gets "
            "presented)\n"
            "  CPPTERM_RENDER=raster|gl selects the renderer via environment; --render overrides it.\n");
        return 0;
    }
    if (listScenes) {
        for (auto* s : cppterm::qt::SCENES)
            std::printf("%s\n", s);
        return 0;
    }
    int winW = 1280, winH = 800;
    {
        int w = 0, h = 0;
        if (std::sscanf(sizeStr.c_str(), "%dx%d", &w, &h) == 2 && w > 0 && h > 0) {
            winW = w;
            winH = h;
        }
    }

    bool envDemo = false;
    if (const char* d = std::getenv("CPPTERM_DEMO"))
        envDemo = (d[0] == '1' || d[0] == 't' || d[0] == 'T');
    const bool demo = demoFlag || envDemo || !scene.empty() || !snapPath.empty();
    uiLog(QString("args_renderer=%1 demo=%2").arg(QString::fromStdString(renderer)).arg(demo));

    const bool interactiveLive = !demo && shotPath.empty() && benchFrames == 0;
    bool updaterAllowed = interactiveLive;
    if (const char* noUpd = std::getenv("CPPTERM_NO_UPDATER"))
        if (noUpd[0] && std::strcmp(noUpd, "0") != 0)
            updaterAllowed = false;
    auto processArgs = []() {
        std::vector<std::string> out;
        const QStringList a = QCoreApplication::arguments();
        for (int i = 1; i < a.size(); ++i) {
            const QByteArray b = a.at(i).toUtf8();
            out.emplace_back(b.constData(), static_cast<size_t>(b.size()));
        }
        return out;
    };
    if (updaterAllowed) {
        const cppterm::AppPaths paths = cppterm::AppPaths::discover();
        const QByteArray exeUtf8 = QCoreApplication::applicationFilePath().toUtf8();
        const std::string exe(exeUtf8.constData(), static_cast<size_t>(exeUtf8.size()));
        const auto outcome = cppterm::updater::applyOnStartup(exe, CURRENT_VERSION, paths.updaterStateFile);
        if (outcome.kind == cppterm::updater::ApplyKind::Applied ||
            outcome.kind == cppterm::updater::ApplyKind::RolledBack) {
            // The staged executable was swapped in (or restored): relaunch it and exit this process.
            if (cppterm::updater::restartInto(exe, processArgs()).ok())
                return 0;
            if (outcome.kind == cppterm::updater::ApplyKind::Applied)
                cppterm::updater::rollbackUnconfirmed(exe, paths.updaterStateFile);
        }
    }

    std::string assetsDir = cppterm::qt::findAssetsDir();

    Gfx gfx;
    gfx.init(assetsDir);
    App app;
    Ui ui;
    if (demo)
        app.applyScene(scene.empty() ? "workspace" : scene);
    else
        app.liveBoot();
    app.nativeDialogs = true;
    if (updaterAllowed && app.live && app.backend)
        app.backend->updaterEnabled = true;

    if (benchFrames > 0) {
        float sc = scale > 0 ? scale : 1.0f;
        int pw = (int)std::lround(winW * sc), ph = (int)std::lround(winH * sc);
        // Warm up fonts/glyph/path/layout caches.
        for (int i = 0; i < 2; ++i) {
            gfx.beginFrame(pw, ph, sc);
            Palette pal = app.colors();
            ui.beginFrame(gfx, pal, -10000, -10000);
            app.paint(ui);
            ui.endFrame();
        }
        QElapsedTimer et;
        et.start();
        const std::clock_t cpu0 = std::clock();
        for (int i = 0; i < benchFrames; ++i) {
            gfx.beginFrame(pw, ph, sc);
            Palette pal = app.colors();
            ui.beginFrame(gfx, pal, -10000, -10000);
            app.paint(ui);
            ui.endFrame();
        }
        const double avgCpu = 1000.0 * (double)(std::clock() - cpu0) / CLOCKS_PER_SEC / benchFrames;
        double avg = (double)et.nsecsElapsed() / 1e6 / benchFrames;
        std::printf("bench scene=%s scale=%.1f frames=%d avg_ms=%.2f cpu_ms=%.2f\n",
                    (scene.empty() ? "workspace" : scene.c_str()), sc, benchFrames, avg, avgCpu);
        gfx.shutdown();
        return 0;
    }

    if (!snapPath.empty()) {
        float sc = scale > 0 ? scale : 2.0f;
        int pw = (int)std::lround(winW * sc), ph = (int)std::lround(winH * sc);
        gfx.beginFrame(pw, ph, sc);
        Palette pal = app.colors();
        ui.beginFrame(gfx, pal, -10000, -10000);
        app.paint(ui);
        ui.endFrame();
        if (!gfx.savePng(snapPath)) {
            std::fprintf(stderr, "Failed to save snapshot: %s\n", snapPath.c_str());
            return 1;
        }
        gfx.shutdown();
        return 0;
    }

    QIcon icon = loadAppIcon(assetsDir);
    if (!icon.isNull())
        QApplication::setWindowIcon(icon);

    bool usingGl = renderer == "gl";
    cppterm::qt::CanvasController* ctlPtr = nullptr;
    std::unique_ptr<QWidget> canvas;
    auto buildCanvas = [&](bool gl) {
        if (gl) {
            auto* c = new cppterm::qt::GlCanvas(app, ui, gfx);
            ctlPtr = &c->ctl;
            canvas.reset(c);
        } else {
            auto* c = new cppterm::qt::RasterCanvas(app, ui, gfx);
            ctlPtr = &c->ctl;
            canvas.reset(c);
        }
        canvas->setWindowIcon(icon);
        uiLog(QString("build_canvas %1").arg(gl ? "gl" : "raster"));
    };
    if (usingGl) {
        QSurfaceFormat fmt = QSurfaceFormat::defaultFormat();
        fmt.setSwapInterval(1);
        QSurfaceFormat::setDefaultFormat(fmt);
    }
    WId styledHwnd = 0;
    auto applyTitleBar = [&]() {
        if (!canvas)
            return;
        WId hw = canvas->winId();
        if (!hw || hw == styledHwnd)
            return;
        // Match the native caption bar to the app's brand-navy sidebar with light text/glyphs.
        Palette sb = app.colors().sidebar();
        unsigned cap = (unsigned(sb.bg.r) << 16) | (unsigned(sb.bg.g) << 8) | unsigned(sb.bg.b);
        unsigned txt = (unsigned(sb.text.r) << 16) | (unsigned(sb.text.g) << 8) | unsigned(sb.text.b);
        platform::styleNativeTitleBar(reinterpret_cast<void*>(static_cast<uintptr_t>(hw)), cap, txt, true);
        styledHwnd = hw;
        uiLog(QString("titlebar #%1 text #%2 hwnd=%3")
                  .arg(cap, 6, 16, QChar('0'))
                  .arg(txt, 6, 16, QChar('0'))
                  .arg((quintptr)hw));
    };
    buildCanvas(usingGl);
    canvas->show();
    applyTitleBar();
    QTimer::singleShot(0, applyTitleBar);
    {
        const QScreen* scr = QGuiApplication::primaryScreen();
        uiLog(QString("show: screen=%1x%2 dpr=%3 avail=%4x%5")
                  .arg(scr ? scr->size().width() : 0)
                  .arg(scr ? scr->size().height() : 0)
                  .arg(scr ? scr->devicePixelRatio() : 0.0)
                  .arg(scr ? scr->availableSize().width() : 0)
                  .arg(scr ? scr->availableSize().height() : 0));
    }
    // Kick off repaints once the window is mapped: some GL drivers leave the first swap buffered
    // if the initial expose races with context creation, which shows up as a black window.
    auto kickRepaint = [&]() {
        if (canvas)
            canvas->update();
    };
    QTimer::singleShot(0, kickRepaint);
    QTimer::singleShot(80, kickRepaint);
    QTimer::singleShot(250, kickRepaint);
    if (usingGl) {
        // QOpenGLWidget creates its context on first show/paint. If no frame has actually been
        // presented shortly after (no valid context, or paintGL ran but swap never happened),
        // transparently fall back to the raster canvas so the UI never stays black.
        QTimer::singleShot(900, [&]() {
            auto* gc = dynamic_cast<cppterm::qt::GlCanvas*>(canvas.get());
            if (!gc || gc->presented)
                return;
            uiLog(QString("GL fallback: no present (valid=%1 renderCount=%2)")
                      .arg(gc->isValid())
                      .arg(gc->ctl.renderCount));
            std::fprintf(stderr, "OpenGL frame was not presented; falling back to the raster renderer.\n");
            usingGl = false;
            buildCanvas(false);
            canvas->show();
            applyTitleBar();
            kickRepaint();
        });
    }
    // Post-startup diagnostics (temp dir\cppterm-ui.log) to debug black-window reports.
    QTimer::singleShot(1500, [&]() {
        if (!canvas)
            return;
        QString s = QString("status: canvas=%1 visible=%2 renderCount=%3 size=%4x%5 dpr=%6")
                        .arg(usingGl ? "gl" : "raster")
                        .arg(canvas->isVisible())
                        .arg(ctlPtr ? ctlPtr->renderCount : -1)
                        .arg(canvas->width())
                        .arg(canvas->height())
                        .arg(canvas->devicePixelRatioF());
        if (auto* gc = dynamic_cast<cppterm::qt::GlCanvas*>(canvas.get()))
            s += QString(" glValid=%1 presented=%2").arg(gc->isValid()).arg(gc->presented);
        uiLog(s);
    });
    if (!shotPath.empty()) {
        QTimer::singleShot(700, [&]() {
            QImage img;
            if (auto* gc = dynamic_cast<cppterm::qt::GlCanvas*>(canvas.get()))
                img = gc->grabFrame();
            else if (auto* rc = dynamic_cast<cppterm::qt::RasterCanvas*>(canvas.get()))
                img = rc->grabFrame();
            img.save(QString::fromStdString(shotPath));
            qapp.quit();
        });
    }

    QTimer timer;
    timer.setTimerType(Qt::PreciseTimer);
    QObject::connect(&timer, &QTimer::timeout, [&]() {
        if (app.quitRequested) {
            qapp.quit();
            return;
        }
        applyTitleBar();  // re-applies if the native HWND gets (re)created after show
        ctlPtr->tick();
    });
    timer.start(16);

    // Follow OS light/dark appearance live ("System" theme preference; Qt 6.5+ exposes scheme changes).
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    QObject::connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, [&](Qt::ColorScheme) {
        app.systemDark = platform::systemPrefersDark();
        canvas->update();
    });
#endif

    const int rc = qapp.exec();
    timer.stop();
    gfx.shutdown();
    return rc;
}
