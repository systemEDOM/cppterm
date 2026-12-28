#include "core/json.h"
#include <QLatin1StringView>

namespace cppterm::json {

namespace {

std::string bytesToString(const QByteArray& bytes) {
    return std::string(bytes.constData(), static_cast<size_t>(bytes.size()));
}

// QJsonDocument only accepts objects or arrays at the top level, so a standalone JSON
// string literal is encoded/decoded by temporarily wrapping it in a one-element array.
QByteArray encodeStringLiteral(const QByteArray& utf8) {
    QJsonArray wrapper;
    wrapper.append(QString::fromUtf8(utf8));
    const QByteArray encoded = QJsonDocument(wrapper).toJson(QJsonDocument::Compact);
    return encoded.mid(1, encoded.size() - 2);
}

bool decodeStringLiteral(const QByteArray& literal, QByteArray& utf8Out) {
    QByteArray wrapped;
    wrapped.reserve(literal.size() + 2);
    wrapped.append('[').append(literal).append(']');
    const QJsonDocument doc = QJsonDocument::fromJson(wrapped);
    if (!doc.isArray())
        return false;
    const QJsonArray array = doc.array();
    if (array.size() != 1 || !array.at(0).isString())
        return false;
    utf8Out = array.at(0).toString().toUtf8();
    return true;
}

}  // namespace

QString qs(const std::string& s) {
    return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size()));
}

std::string us(const QString& s) {
    return bytesToString(s.toUtf8());
}

QJsonValue str(const std::string& s) {
    return QJsonValue(qs(s));
}

QJsonValue str(const char* s) {
    return QJsonValue(QString::fromUtf8(s));
}

QJsonValue integer(int64_t v) {
    return QJsonValue(static_cast<qint64>(v));
}

std::string strOr(const QJsonObject& o, const char* key, const std::string& def) {
    const QJsonValue v = o.value(QLatin1StringView(key));
    return v.isString() ? us(v.toString()) : def;
}

qint64 intOr(const QJsonObject& o, const char* key, qint64 def) {
    const QJsonValue v = o.value(QLatin1StringView(key));
    return v.isDouble() ? v.toInteger(def) : def;
}

bool boolOr(const QJsonObject& o, const char* key, bool def) {
    const QJsonValue v = o.value(QLatin1StringView(key));
    return v.isBool() ? v.toBool() : def;
}

double doubleOr(const QJsonObject& o, const char* key, double def) {
    const QJsonValue v = o.value(QLatin1StringView(key));
    return v.isDouble() ? v.toDouble(def) : def;
}

QByteArray dump(const QJsonObject& o) {
    return QJsonDocument(o).toJson(QJsonDocument::Compact);
}

QByteArray dump(const QJsonArray& a) {
    return QJsonDocument(a).toJson(QJsonDocument::Compact);
}

std::string dumpString(const QJsonObject& o) {
    return bytesToString(dump(o));
}

std::string dumpString(const QJsonArray& a) {
    return bytesToString(dump(a));
}

QJsonDocument parse(const char* data, size_t size) {
    if (!data || size == 0)
        return {};
    return QJsonDocument::fromJson(QByteArray::fromRawData(data, static_cast<qsizetype>(size)));
}

std::string encodeSettingsRow(const QJsonObject& o) {
    return bytesToString(encodeStringLiteral(dump(o)));
}

bool decodeSettingsRow(const std::string& raw, QJsonObject& out) {
    const QJsonDocument doc = parse(raw);
    if (doc.isObject()) {
        out = doc.object();
        return true;
    }
    QByteArray inner;
    const QByteArray literal = QByteArray::fromRawData(raw.data(), static_cast<qsizetype>(raw.size()));
    if (!decodeStringLiteral(literal, inner))
        return false;
    const QJsonDocument innerDoc = QJsonDocument::fromJson(inner);
    if (!innerDoc.isObject())
        return false;
    out = innerDoc.object();
    return true;
}

}  // namespace cppterm::json
