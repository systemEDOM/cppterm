// Qt 6 (QPainter on QOpenGLWidget or raster QWidget/QImage) backend for the Gfx drawing API.
// Implements the logical-coordinate drawing surface shared by the whole UI.
#include "platform/gfx.h"
#include <QPainter>
#include <QPainterPath>
#include <QImage>
#include <QFont>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QPen>
#include <QBrush>
#include <QLinearGradient>
#include <QTransform>
#include <QString>
#include <QByteArray>
#include <QPolygonF>
#include <QColor>
#include <QDir>
#include <QFileInfo>
#include <QStringList>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <memory>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace {

QColor qc(Color c) {
    return QColor(c.r, c.g, c.b, c.a);
}
QFont::Weight weightFor(FontFace f) {
    switch (f) {
        case FontFace::SansMedium:
            return QFont::Weight(500);
        case FontFace::SansSemiBold:
            return QFont::Weight(600);
        case FontFace::SansBold:
            return QFont::Weight(700);
        case FontFace::MonoMedium:
            return QFont::Weight(500);
        case FontFace::MonoBold:
            return QFont::Weight(700);
        default:
            return QFont::Weight(400);
    }
}
const char* faceFileQt(FontFace f) {
    switch (f) {
        case FontFace::SansRegular:
            return "Montserrat-Regular.ttf";
        case FontFace::SansMedium:
            return "Montserrat-Medium.ttf";
        case FontFace::SansSemiBold:
            return "Montserrat-SemiBold.ttf";
        case FontFace::SansBold:
            return "Montserrat-Bold.ttf";
        case FontFace::MonoRegular:
            return "JetBrainsMono-Regular.ttf";
        case FontFace::MonoMedium:
            return "JetBrainsMono-Medium.ttf";
        case FontFace::MonoBold:
            return "JetBrainsMono-Bold.ttf";
    }
    return "Montserrat-Regular.ttf";
}
QString qs(const std::string& s) {
    return QString::fromUtf8(s.data(), (int)s.size());
}
std::string toUtf8(const QString& s) {
    QByteArray b = s.toUtf8();
    return std::string(b.data(), (size_t)b.size());
}

// ---------------- SVG path parser ----------------
struct QPathBuilder {
    QPainterPath* path = nullptr;
    float cx = 0, cy = 0, sx = 0, sy = 0;
    float lastCtrlX = 0, lastCtrlY = 0;
    wchar_t lastCmd = 0;
    bool hasCurrent = false;

    void moveTo(float x, float y) {
        path->moveTo(x, y);
        cx = sx = x;
        cy = sy = y;
        hasCurrent = true;
    }
    void lineTo(float x, float y) {
        if (!hasCurrent)
            moveTo(x, y);
        else
            path->lineTo(x, y);
        cx = x;
        cy = y;
    }
    void cubicTo(float c1x, float c1y, float c2x, float c2y, float x, float y) {
        if (!hasCurrent)
            moveTo(c1x, c1y);
        path->cubicTo(c1x, c1y, c2x, c2y, x, y);
        cx = x;
        cy = y;
        lastCtrlX = c2x;
        lastCtrlY = c2y;
    }
    void quadTo(float qx, float qy, float x, float y) {
        if (!hasCurrent)
            moveTo(qx, qy);
        path->quadTo(qx, qy, x, y);
        cx = x;
        cy = y;
        lastCtrlX = qx;
        lastCtrlY = qy;
    }
    void close() {
        if (hasCurrent) {
            path->closeSubpath();
            cx = sx;
            cy = sy;
        }
    }
    void arcTo(float rx, float ry, float rotDeg, int largeArc, int sweep, float x, float y) {
        if (!hasCurrent) {
            moveTo(x, y);
            return;
        }
        float x1 = cx, y1 = cy;
        if (std::fabs(x1 - x) < 1e-6f && std::fabs(y1 - y) < 1e-6f)
            return;
        rx = std::fabs(rx);
        ry = std::fabs(ry);
        if (rx < 1e-6f || ry < 1e-6f) {
            lineTo(x, y);
            return;
        }
        const float PI = 3.14159265358979323846f;
        float phi = rotDeg * PI / 180.0f;
        float cosP = std::cos(phi), sinP = std::sin(phi);
        float dx = (x1 - x) * 0.5f, dy = (y1 - y) * 0.5f;
        float x1p = cosP * dx + sinP * dy;
        float y1p = -sinP * dx + cosP * dy;
        float lambda = (x1p * x1p) / (rx * rx) + (y1p * y1p) / (ry * ry);
        if (lambda > 1.0f) {
            float s = std::sqrt(lambda);
            rx *= s;
            ry *= s;
        }
        float sign = (largeArc != sweep) ? 1.0f : -1.0f;
        float num = rx * rx * ry * ry - rx * rx * y1p * y1p - ry * ry * x1p * x1p;
        float den = rx * rx * y1p * y1p + ry * ry * x1p * x1p;
        float co = den == 0 ? 0 : std::sqrt(std::max(0.0f, num / den)) * sign;
        float cxp = co * (rx * y1p / ry);
        float cyp = co * (-ry * x1p / rx);
        float ccx = cosP * cxp - sinP * cyp + (x1 + x) * 0.5f;
        float ccy = sinP * cxp + cosP * cyp + (y1 + y) * 0.5f;
        auto angle = [](float ux, float uy, float vx, float vy) {
            float dot = ux * vx + uy * vy;
            float len = std::sqrt((ux * ux + uy * uy) * (vx * vx + vy * vy));
            float a = std::acos(std::clamp(len == 0 ? 1.0f : dot / len, -1.0f, 1.0f));
            if (ux * vy - uy * vx < 0)
                a = -a;
            return a;
        };
        float theta1 = angle(1, 0, (x1p - cxp) / rx, (y1p - cyp) / ry);
        float dtheta = angle((x1p - cxp) / rx, (y1p - cyp) / ry, (-x1p - cxp) / rx, (-y1p - cyp) / ry);
        if (!sweep && dtheta > 0)
            dtheta -= 2.0f * PI;
        if (sweep && dtheta < 0)
            dtheta += 2.0f * PI;
        int segs = std::max(1, (int)std::ceil(std::fabs(dtheta) / (PI * 0.5f)));
        float delta = dtheta / segs;
        float k = 4.0f / 3.0f * std::tan(delta / 4.0f);
        auto pt = [&](float a) {
            float ca = std::cos(a), sa = std::sin(a);
            float px = rx * ca, py = ry * sa;
            return std::pair<float, float>{cosP * px - sinP * py + ccx, sinP * px + cosP * py + ccy};
        };
        auto der = [&](float a) {
            float ca = std::cos(a), sa = std::sin(a);
            float px = -rx * sa, py = ry * ca;
            return std::pair<float, float>{cosP * px - sinP * py, sinP * px + cosP * py};
        };
        float a0 = theta1;
        for (int i = 0; i < segs; ++i) {
            float a1 = a0 + delta;
            auto p0 = pt(a0), p1 = pt(a1), d0 = der(a0), d1 = der(a1);
            path->cubicTo(p0.first + k * d0.first, p0.second + k * d0.second, p1.first - k * d1.first,
                          p1.second - k * d1.second, p1.first, p1.second);
            a0 = a1;
        }
        cx = x;
        cy = y;
    }
};

void parsePathQt(const std::string& d, QPainterPath* out) {
    QPathBuilder b;
    b.path = out;
    const char* p = d.c_str();
    auto skipSep = [&]() {
        while (*p && (*p == ' ' || *p == ',' || *p == '\t' || *p == '\n' || *p == '\r'))
            ++p;
    };
    auto isCmd = [](char c) {
        return std::strchr("MmLlHhVvCcSsQqTtAaZz", c) != nullptr;
    };
    auto readNum = [&](float& v) -> bool {
        skipSep();
        if (!*p)
            return false;
        char* end = nullptr;
        v = std::strtof(p, &end);
        if (end == p)
            return false;
        p = end;
        return true;
    };
    char cmd = 0;
    while (true) {
        skipSep();
        if (!*p)
            break;
        if (isCmd(*p))
            cmd = *p++;
        else if (!cmd)
            break;
        bool rel = std::islower((unsigned char)cmd) != 0;
        char c = (char)std::toupper((unsigned char)cmd);
        float ox = rel ? b.cx : 0.0f, oy = rel ? b.cy : 0.0f;
        if (c == 'M') {
            float x, y;
            if (!readNum(x) || !readNum(y))
                break;
            b.moveTo(x + ox, y + oy);
            cmd = rel ? 'l' : 'L';
        } else if (c == 'L') {
            float x, y;
            if (!readNum(x) || !readNum(y))
                break;
            b.lineTo(x + (rel ? b.cx : 0), y + (rel ? b.cy : 0));
        } else if (c == 'H') {
            float x;
            if (!readNum(x))
                break;
            b.lineTo(x + (rel ? b.cx : 0), b.cy);
        } else if (c == 'V') {
            float y;
            if (!readNum(y))
                break;
            b.lineTo(b.cx, y + (rel ? b.cy : 0));
        } else if (c == 'C') {
            float x1, y1, x2, y2, x, y;
            if (!readNum(x1) || !readNum(y1) || !readNum(x2) || !readNum(y2) || !readNum(x) || !readNum(y))
                break;
            float bx = rel ? b.cx : 0, by = rel ? b.cy : 0;
            b.cubicTo(x1 + bx, y1 + by, x2 + bx, y2 + by, x + bx, y + by);
            b.lastCmd = 'C';
        } else if (c == 'S') {
            float x2, y2, x, y;
            if (!readNum(x2) || !readNum(y2) || !readNum(x) || !readNum(y))
                break;
            float bx = rel ? b.cx : 0, by = rel ? b.cy : 0, x1 = b.cx, y1 = b.cy;
            if (b.lastCmd == 'C' || b.lastCmd == 'S') {
                x1 = 2 * b.cx - b.lastCtrlX;
                y1 = 2 * b.cy - b.lastCtrlY;
            }
            b.cubicTo(x1, y1, x2 + bx, y2 + by, x + bx, y + by);
            b.lastCmd = 'S';
        } else if (c == 'Q') {
            float qx, qy, x, y;
            if (!readNum(qx) || !readNum(qy) || !readNum(x) || !readNum(y))
                break;
            float bx = rel ? b.cx : 0, by = rel ? b.cy : 0;
            b.quadTo(qx + bx, qy + by, x + bx, y + by);
            b.lastCmd = 'Q';
        } else if (c == 'T') {
            float x, y;
            if (!readNum(x) || !readNum(y))
                break;
            float bx = rel ? b.cx : 0, by = rel ? b.cy : 0, qx = b.cx, qy = b.cy;
            if (b.lastCmd == 'Q' || b.lastCmd == 'T') {
                qx = 2 * b.cx - b.lastCtrlX;
                qy = 2 * b.cy - b.lastCtrlY;
            }
            b.quadTo(qx, qy, x + bx, y + by);
            b.lastCmd = 'T';
        } else if (c == 'A') {
            float rx, ry, rot, la, sw, x, y;
            if (!readNum(rx) || !readNum(ry) || !readNum(rot) || !readNum(la) || !readNum(sw) || !readNum(x) ||
                !readNum(y))
                break;
            float bx = rel ? b.cx : 0, by = rel ? b.cy : 0;
            b.arcTo(rx, ry, rot, (int)std::lround(la), (int)std::lround(sw), x + bx, y + by);
            b.lastCmd = 'A';
        } else if (c == 'Z') {
            b.close();
            cmd = 0;
            continue;
        } else
            break;
        if (c != 'C' && c != 'S')
            b.lastCmd = c;
    }
}

struct Line {
    QString text;
    float width = 0.0f;
};

}  // namespace

struct Gfx::Impl {
    struct FontEntry {
        QFont font;
        QFontMetricsF metrics;
        FontEntry(const QFont& f) : font(f), metrics(f) {}
    };
    std::string assetsDir;
    QImage image;
    std::unique_ptr<QPainter> ownedPainter;
    QPainter* p = nullptr;
    float scale = 1.0f;
    int deviceW = 0, deviceH = 0;
    std::vector<char> clipStack;
    std::vector<char> layerStack;
    QString family[7];
    bool familyLoaded[7] = {};
    std::unordered_map<uint64_t, FontEntry> fontCache;
    std::unordered_map<std::string, QPainterPath> svgCache;
    std::unordered_map<std::string, float> widthCache;
    std::unordered_map<std::string, std::vector<Line>> layoutCache;
    std::unordered_map<std::string, std::pair<QString, float>> elideCache;

    void applyPainterHints() {
        p->setRenderHint(QPainter::Antialiasing, true);
        p->setRenderHint(QPainter::TextAntialiasing, true);
        p->setRenderHint(QPainter::SmoothPixmapTransform, true);
        p->setRenderHint(QPainter::LosslessImageRendering, false);
    }

    const FontEntry& fontFor(const TextStyle& st) {
        int pxKey = (int)std::lround(st.px * 100.0f);
        uint64_t key = (uint64_t)(uint32_t)(int)st.face << 32 | (uint32_t)pxKey;
        auto it = fontCache.find(key);
        if (it != fontCache.end())
            return it->second;
        QFont f;
        if (familyLoaded[(int)st.face])
            f = QFont(family[(int)st.face]);
        else {
            bool mono =
                st.face == FontFace::MonoRegular || st.face == FontFace::MonoMedium || st.face == FontFace::MonoBold;
            f = QFont(mono ? "Consolas" : "Segoe UI");
        }
        // logical DPI is 96 under Qt's high-DPI scaling; point size 0.75*px == px logical pixels
        f.setPointSizeF(std::max(1.0f, st.px * 0.75f));
        f.setWeight(weightFor(st.face));
        f.setStyleStrategy(QFont::PreferAntialias);
        f.setHintingPreference(QFont::PreferNoHinting);
        f.setKerning(true);
        return fontCache.emplace(std::piecewise_construct, std::forward_as_tuple(key), std::forward_as_tuple(f))
            .first->second;
    }

    static void appendKey(std::string& key, const void* data, size_t n) {
        key.append(static_cast<const char*>(data), n);
    }
    static std::string styleKey(const TextStyle& st, const QString& text, float maxW = -1.0f) {
        // Pack the style metadata into one 8-byte prefix and hash the UTF-16 code units directly
        // (avoids a UTF-8 conversion plus temporary QByteArray allocation on every text lookup).
        uint64_t meta = (uint64_t)(uint32_t)(int)st.face;
        int pxKey = (int)std::lround(st.px * 100.0f);
        int mwKey = (int)std::lround(maxW * 10.0f);
        meta |= (uint64_t)(uint32_t)pxKey << 8;
        meta |= (uint64_t)(uint32_t)mwKey << 32;
        std::string key;
        key.reserve(sizeof(meta) + (size_t)text.size() * sizeof(QChar));
        appendKey(key, &meta, sizeof(meta));
        appendKey(key, text.utf16(), (size_t)text.size() * sizeof(QChar));
        return key;
    }

    float lineWidth(const QString& s, const TextStyle& st) {
        if (s.isEmpty())
            return 0.0f;
        return (float)fontFor(st).metrics.horizontalAdvance(s);
    }

    float cachedWidth(const QString& s, const TextStyle& st) {
        if (s.isEmpty())
            return 0.0f;
        std::string key = styleKey(st, s);
        auto it = widthCache.find(key);
        if (it != widthCache.end())
            return it->second;
        float w = (float)fontFor(st).metrics.horizontalAdvance(s);
        if (widthCache.size() > 12000)
            widthCache.clear();
        widthCache.emplace(std::move(key), w);
        return w;
    }

    const std::vector<Line>& layoutFor(const QString& text, const TextStyle& st, float maxW, bool wrap) {
        std::string key = styleKey(st, text, wrap ? maxW : 0.0f);
        key.push_back(wrap ? '\1' : '\0');
        auto it = layoutCache.find(key);
        if (it != layoutCache.end())
            return it->second;
        auto lines = layoutLines(text, st, maxW, wrap);
        if (layoutCache.size() > 6000)
            layoutCache.clear();
        return layoutCache.emplace(std::move(key), std::move(lines)).first->second;
    }

    std::pair<QString, float> elided(const QString& text, const TextStyle& st, float maxW) {
        std::string key = styleKey(st, text, maxW);
        auto it = elideCache.find(key);
        if (it != elideCache.end())
            return it->second;
        const QFontMetricsF& fm = fontFor(st).metrics;
        QString e = fm.elidedText(text, Qt::ElideRight, maxW);
        float w = (float)fm.horizontalAdvance(e);
        if (elideCache.size() > 4000)
            elideCache.clear();
        return elideCache.emplace(std::move(key), std::make_pair(e, w)).first->second;
    }

    std::vector<Line> wrapParagraph(const QString& para, const TextStyle& st, float maxW) {
        std::vector<Line> out;
        if (para.isEmpty()) {
            out.push_back({QString(), 0.0f});
            return out;
        }
        float pw = lineWidth(para, st);
        if (pw <= maxW + 0.25f || maxW <= 0) {
            out.push_back({para, pw});
            return out;
        }
        QString cur;
        int i = 0, n = (int)para.size();
        while (i < n) {
            while (i < n && para[i] == ' ') {
                cur.append(' ');
                ++i;
            }
            if (i >= n)
                break;
            int j = i;
            while (j < n && para[j] != ' ')
                ++j;
            QString word = para.mid(i, j - i);
            QString cand = cur + word;
            if (lineWidth(cand, st) <= maxW + 0.25f) {
                cur = cand;
                i = j;
                continue;
            }
            if (!cur.trimmed().isEmpty()) {
                out.push_back({cur, lineWidth(cur, st)});
                cur.clear();
            }
            if (lineWidth(word, st) <= maxW + 0.25f) {
                cur = word;
                i = j;
                continue;
            }
            QString part;
            for (int k = 0; k < word.size(); ++k) {
                QString test = part + word[k];
                if (!part.isEmpty() && lineWidth(test, st) > maxW + 0.25f) {
                    out.push_back({part, lineWidth(part, st)});
                    part.clear();
                }
                part.append(word[k]);
            }
            cur = part;
            i = j;
        }
        if (!cur.isEmpty())
            out.push_back({cur, lineWidth(cur, st)});
        if (out.empty())
            out.push_back({QString(), 0.0f});
        return out;
    }

    std::vector<Line> layoutLines(const QString& text, const TextStyle& st, float maxW, bool wrap) {
        std::vector<Line> lines;
        int pos = 0, n = (int)text.size();
        while (true) {
            int nl = text.indexOf('\n', pos);
            QString para = (nl < 0) ? text.mid(pos) : text.mid(pos, nl - pos);
            if (wrap) {
                auto wl = wrapParagraph(para, st, maxW);
                lines.insert(lines.end(), wl.begin(), wl.end());
            } else {
                lines.push_back({para, lineWidth(para, st)});
            }
            if (nl < 0)
                break;
            pos = nl + 1;
            if (pos == n) {
                lines.push_back({QString(), 0.0f});
                break;
            }
        }
        return lines;
    }

    const QPainterPath& svgPath(const std::string& d) {
        auto it = svgCache.find(d);
        if (it != svgCache.end())
            return it->second;
        QPainterPath path;
        parsePathQt(d, &path);
        return svgCache.emplace(d, std::move(path)).first->second;
    }
};

Gfx::Gfx() : d(new Impl()) {}
Gfx::~Gfx() {
    shutdown();
}

bool Gfx::init(const std::string& assetsDir) {
    d->assetsDir = assetsDir;
    for (int i = 0; i < 7; ++i) {
        const QString path =
            QDir(QString::fromStdString(assetsDir)).filePath(QString("fonts/") + faceFileQt((FontFace)i));
        int id = QFontDatabase::addApplicationFont(path);
        if (id >= 0) {
            QStringList fams = QFontDatabase::applicationFontFamilies(id);
            if (!fams.isEmpty()) {
                d->family[i] = fams.first();
                d->familyLoaded[i] = true;
            }
        }
    }
    return true;
}

void Gfx::shutdown() {
    d->ownedPainter.reset();
    d->p = nullptr;
    d->image = QImage();
    d->fontCache.clear();
    d->svgCache.clear();
    d->widthCache.clear();
    d->layoutCache.clear();
    d->elideCache.clear();
    d->clipStack.clear();
}

void Gfx::beginFrame(int wpx, int hpx, float scale) {
    d->scale = scale;
    d->deviceW = wpx;
    d->deviceH = hpx;
    d->ownedPainter.reset();
    d->p = nullptr;
    d->image = QImage(wpx, hpx, QImage::Format_ARGB32_Premultiplied);
    d->image.fill(Qt::transparent);
    d->ownedPainter = std::make_unique<QPainter>(&d->image);
    d->p = d->ownedPainter.get();
    d->applyPainterHints();
    d->p->scale(scale, scale);
}

void Gfx::beginFrameQt(void* painter, int wpx, int hpx, float scale) {
    d->scale = scale;
    d->deviceW = wpx;
    d->deviceH = hpx;
    d->ownedPainter.reset();
    d->p = static_cast<QPainter*>(painter);
    d->applyPainterHints();
    if (scale != 1.0f)
        d->p->scale(scale, scale);
}

void Gfx::endFrameQt() {
    d->ownedPainter.reset();
    d->p = nullptr;
}

void Gfx::clear(Color c) {
    if (!d->p)
        return;
    d->p->save();
    d->p->resetTransform();
    d->p->setClipping(false);
    d->p->fillRect(QRect(0, 0, d->p->device()->width(), d->p->device()->height()), qc(c));
    d->p->restore();
}

bool Gfx::savePng(const std::string& path) {
    if (d->image.isNull())
        return false;
    return d->image.save(QString::fromStdString(path), "PNG");
}

int Gfx::pixelWidth() const {
    return d->deviceW;
}
int Gfx::pixelHeight() const {
    return d->deviceH;
}
float Gfx::scale() const {
    return d->scale;
}

void Gfx::pushClip(Rect r) {
    if (!d->p)
        return;
    d->p->save();
    d->p->setClipRect(QRectF(r.x, r.y, std::max(0.0f, r.w), std::max(0.0f, r.h)), Qt::IntersectClip);
    d->clipStack.push_back(1);
}
void Gfx::popClip() {
    if (!d->p || d->clipStack.empty())
        return;
    d->p->restore();
    d->clipStack.pop_back();
}

void Gfx::pushLayer(float opacity, float offsetX, float offsetY) {
    if (!d->p)
        return;
    d->p->save();
    d->p->setOpacity(d->p->opacity() * std::clamp(opacity, 0.0f, 1.0f));
    if (offsetX != 0.0f || offsetY != 0.0f)
        d->p->translate(offsetX, offsetY);
    d->layerStack.push_back(1);
}
void Gfx::popLayer() {
    if (!d->p || d->layerStack.empty())
        return;
    d->p->restore();
    d->layerStack.pop_back();
}

void Gfx::fillRect(Rect r, Color c) {
    if (!d->p || r.w <= 0 || r.h <= 0 || c.a == 0)
        return;
    d->p->fillRect(QRectF(r.x, r.y, r.w, r.h), qc(c));
}

void Gfx::fillRound(Rect r, float radius, Color c) {
    if (!d->p || r.w <= 0 || r.h <= 0 || c.a == 0)
        return;
    float rad = std::min(radius, std::min(r.w, r.h) * 0.5f);
    d->p->setPen(Qt::NoPen);
    d->p->setBrush(qc(c));
    d->p->drawRoundedRect(QRectF(r.x, r.y, r.w, r.h), rad, rad);
}

void Gfx::strokeRound(Rect r, float radius, Color c, float width) {
    if (!d->p || r.w <= 0 || r.h <= 0 || c.a == 0)
        return;
    float hw = width * 0.5f;
    Rect rr(r.x + hw, r.y + hw, r.w - width, r.h - width);
    if (rr.w < 0 || rr.h < 0)
        return;
    float rad = std::max(0.0f, std::min(radius - hw, std::min(rr.w, rr.h) * 0.5f));
    QPen pen(qc(c), width);
    pen.setCapStyle(Qt::RoundCap);
    pen.setJoinStyle(Qt::RoundJoin);
    d->p->setPen(pen);
    d->p->setBrush(Qt::NoBrush);
    d->p->drawRoundedRect(QRectF(rr.x, rr.y, rr.w, rr.h), rad, rad);
}

void Gfx::fillCircle(float cx, float cy, float radius, Color c) {
    if (!d->p || radius <= 0 || c.a == 0)
        return;
    d->p->setPen(Qt::NoPen);
    d->p->setBrush(qc(c));
    d->p->drawEllipse(QPointF(cx, cy), radius, radius);
}

void Gfx::strokeCircle(float cx, float cy, float radius, Color c, float width) {
    if (!d->p || radius <= 0 || c.a == 0)
        return;
    d->p->setBrush(Qt::NoBrush);
    QPen pen(qc(c), width);
    d->p->setPen(pen);
    d->p->drawEllipse(QPointF(cx, cy), radius, radius);
}

void Gfx::line(float x1, float y1, float x2, float y2, Color c, float width) {
    if (!d->p || c.a == 0)
        return;
    QPen pen(qc(c), width);
    pen.setCapStyle(Qt::RoundCap);
    d->p->setPen(pen);
    d->p->drawLine(QPointF(x1, y1), QPointF(x2, y2));
}

void Gfx::fillPolygon(const std::vector<std::pair<float, float>>& pts, Color c) {
    if (!d->p || pts.size() < 3)
        return;
    QPolygonF poly;
    for (auto& pt : pts)
        poly << QPointF(pt.first, pt.second);
    d->p->setPen(Qt::NoPen);
    d->p->setBrush(qc(c));
    d->p->drawPolygon(poly);
}

void Gfx::strokePolyline(const std::vector<std::pair<float, float>>& pts, Color c, float width, bool closed) {
    if (!d->p || pts.size() < 2)
        return;
    QPolygonF poly;
    for (auto& pt : pts)
        poly << QPointF(pt.first, pt.second);
    QPen pen(qc(c), width);
    pen.setCapStyle(Qt::RoundCap);
    pen.setJoinStyle(Qt::RoundJoin);
    d->p->setPen(pen);
    d->p->setBrush(Qt::NoBrush);
    d->p->drawPolyline(poly);
    if (closed)
        d->p->drawLine(poly.back(), poly.front());
}

void Gfx::shadow(Rect r, float radius, float dy, Color c) {
    for (int i = 4; i >= 1; --i) {
        float e = i * 2.0f;
        Color cc = c;
        cc.a = (uint8_t)(c.a / (i + 1));
        fillRound(Rect(r.x - e * 0.5f, r.y + dy - e * 0.35f, r.w + e, r.h + e * 0.7f), radius + e * 0.5f, cc);
    }
}

void Gfx::linearGradient(Rect r, Color top, Color bottom) {
    if (!d->p)
        return;
    QLinearGradient g(QPointF(r.x, r.y), QPointF(r.x, r.b()));
    g.setColorAt(0.0, qc(top));
    g.setColorAt(1.0, qc(bottom));
    d->p->fillRect(QRectF(r.x, r.y, r.w, r.h), g);
}

float Gfx::textWidth(const std::string& utf8, const TextStyle& style) {
    return d->cachedWidth(qs(utf8), style);
}

TextMetrics Gfx::measureText(const std::string& utf8, const TextStyle& style, float maxWidth, unsigned flags) {
    TextMetrics tm;
    if (utf8.empty())
        return tm;
    QString text = qs(utf8);
    bool wrap = (flags & (unsigned)TextFlags::Wrap) != 0;
    float mw = maxWidth > 0 ? maxWidth : 1e9f;
    const auto& lines = d->layoutFor(text, style, mw, wrap);
    for (auto& ln : lines)
        tm.width = std::max(tm.width, ln.width);
    if (!wrap)
        tm.width = std::min(tm.width, maxWidth > 0 ? maxWidth : tm.width);
    tm.lines = (int)lines.size();
    tm.height = tm.lines * style.lh;
    return tm;
}

TextMetrics Gfx::drawText(Rect r, const std::string& utf8, const TextStyle& style, Color color, HAlign halign,
                          VAlign valign, unsigned flags) {
    TextMetrics tm;
    if (!d->p || utf8.empty())
        return tm;
    bool wrap = (flags & (unsigned)TextFlags::Wrap) != 0;
    bool ellipsis = (flags & (unsigned)TextFlags::Ellipsis) != 0;
    float maxW = r.w > 0 ? r.w : 1e9f;
    QString text = qs(utf8);
    const auto& fe = d->fontFor(style);
    const QFontMetricsF& fm = fe.metrics;
    if (!wrap && text.indexOf('\n') < 0) {
        // Common single-line label path: measure from the shared width cache and avoid the
        // wrapped layout cache entry (and its line vector) entirely.
        float lw = d->cachedWidth(text, style);
        const QString* shown = &text;
        QString elided;
        if (ellipsis && lw > maxW + 0.25f) {
            auto e = d->elided(text, style, maxW);
            elided = e.first;
            lw = e.second;
            shown = &elided;
        }
        TextMetrics single;
        single.lines = 1;
        single.height = style.lh;
        single.width = r.w > 0 ? std::min(lw, std::max(r.w, 0.0f)) : lw;
        float startY = r.y;
        if (valign == VAlign::Middle)
            startY = r.y + (r.h - single.height) * 0.5f;
        else if (valign == VAlign::Bottom)
            startY = r.b() - single.height;
        float lx;
        if (r.w <= 0) {
            if (halign == HAlign::Center)
                lx = r.x - lw * 0.5f;
            else if (halign == HAlign::Right)
                lx = r.x - lw;
            else
                lx = r.x;
        } else {
            if (halign == HAlign::Center)
                lx = r.x + (r.w - lw) * 0.5f;
            else if (halign == HAlign::Right)
                lx = r.x + r.w - lw;
            else
                lx = r.x;
        }
        const float asc = (float)fm.ascent(), desc = (float)fm.descent();
        float baseline = startY + (style.lh - (asc + desc)) * 0.5f + asc + 0.5f;
        d->p->setFont(fe.font);
        d->p->setPen(qc(color));
        d->p->drawText(QPointF(lx, baseline), *shown);
        return single;
    }
    const auto& lines = d->layoutFor(text, style, maxW, wrap);
    tm.lines = (int)lines.size();
    tm.height = tm.lines * style.lh;
    float totalH = tm.height;
    float startY = r.y;
    if (valign == VAlign::Middle)
        startY = r.y + (r.h - totalH) * 0.5f;
    else if (valign == VAlign::Bottom)
        startY = r.b() - totalH;

    // Single-line elided text already fits the rect width; only wrapped or multi-line text can
    // spill outside the clip box, so skip save/restore for the common label case.
    bool clip = (r.w > 0) && (wrap || (ellipsis && lines.size() > 1));
    if (clip) {
        d->p->save();
        d->p->setClipRect(QRectF(r.x, r.y, r.w, r.h), Qt::IntersectClip);
    }
    d->p->setFont(fe.font);
    d->p->setPen(qc(color));
    const float asc = (float)fm.ascent(), desc = (float)fm.descent();
    const float optical = 0.5f;
    for (int i = 0; i < (int)lines.size(); ++i) {
        const Line& ln = lines[i];
        float lw = ln.width;
        const QString* shown = &ln.text;
        QString elided;
        if (ellipsis && !wrap && lw > maxW + 0.25f) {
            auto e = d->elided(ln.text, style, maxW);
            elided = e.first;
            lw = e.second;
            shown = &elided;
        }
        tm.width = std::max(tm.width, std::min(lw, r.w > 0 ? std::max(r.w, 0.0f) : lw));
        float lx;
        if (r.w <= 0) {
            if (halign == HAlign::Center)
                lx = r.x - lw * 0.5f;
            else if (halign == HAlign::Right)
                lx = r.x - lw;
            else
                lx = r.x;
        } else {
            if (halign == HAlign::Center)
                lx = r.x + (r.w - lw) * 0.5f;
            else if (halign == HAlign::Right)
                lx = r.x + r.w - lw;
            else
                lx = r.x;
        }
        float lineTop = startY + i * style.lh;
        float baseline = lineTop + (style.lh - (asc + desc)) * 0.5f + asc + optical;
        d->p->drawText(QPointF(lx, baseline), *shown);
    }
    if (clip)
        d->p->restore();
    return tm;
}

float Gfx::drawTextAt(float x, float y, const std::string& utf8, const TextStyle& style, Color color) {
    if (!d->p || utf8.empty())
        return 0.0f;
    // Hot path for terminal cells and free-positioned labels: skip the wrapping/ellipsis layout
    // cache and draw the cached-width single line directly at its baseline.
    QString text = qs(utf8);
    if (text.indexOf('\n') >= 0) {
        auto tm = drawText(Rect(x, y, 0, style.lh), utf8, style, color, HAlign::Left, VAlign::Top);
        return tm.width;
    }
    const auto& fe = d->fontFor(style);
    float w = d->cachedWidth(text, style);
    d->p->setFont(fe.font);
    d->p->setPen(qc(color));
    const QFontMetricsF& fm = fe.metrics;
    float asc = (float)fm.ascent(), desc = (float)fm.descent();
    float baseline = y + (style.lh - (asc + desc)) * 0.5f + asc + 0.5f;
    d->p->drawText(QPointF(x, baseline), text);
    return w;
}

float Gfx::drawRuns(float x, float y, const std::vector<Run>& runs) {
    float cx = x;
    for (auto& r : runs)
        cx += drawTextAt(cx, y, r.text, r.style, r.color);
    return cx - x;
}

void Gfx::drawSvgPath(const std::string& svgPath, float viewBox, Rect target, Color stroke, float strokeWidth,
                      Color fill) {
    if (!d->p)
        return;
    const QPainterPath& path = d->svgPath(svgPath);
    if (path.isEmpty())
        return;
    float sx = target.w / viewBox, sy = target.h / viewBox;
    QTransform t(sx, 0, 0, sy, target.x, target.y);
    QPainterPath mapped = t.map(path);
    if (fill.a > 0) {
        d->p->setPen(Qt::NoPen);
        d->p->setBrush(qc(fill));
        d->p->drawPath(mapped);
    }
    if (stroke.a > 0 && strokeWidth > 0) {
        QPen pen(qc(stroke), strokeWidth);
        pen.setCapStyle(Qt::RoundCap);
        pen.setJoinStyle(Qt::RoundJoin);
        d->p->setPen(pen);
        d->p->setBrush(Qt::NoBrush);
        d->p->drawPath(mapped);
    }
}

bool Gfx::drawPng(const std::string& path, Rect target) {
    if (!d->p)
        return false;
    QImage img(QString::fromStdString(path));
    if (img.isNull())
        return false;
    d->p->drawImage(QRectF(target.x, target.y, target.w, target.h), img);
    return true;
}
