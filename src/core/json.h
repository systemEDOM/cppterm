// Thin helpers over Qt's JSON types (QJsonDocument/QJsonObject/QJsonArray).
// App strings stay UTF-8 std::string; conversions happen at the JSON boundary.
#pragma once
#include <QByteArray>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>
#include <cstdint>
#include <string>

namespace cppterm::json {

// UTF-8 std::string <-> QString / QByteArray.
QString qs(const std::string& s);
std::string us(const QString& s);
std::string bytesToString(const QByteArray& bytes);

// JSON value constructors for common app types (UTF-8 strings, integers).
QJsonValue str(const std::string& s);
QJsonValue str(const char* s);
QJsonValue integer(int64_t v);

// Typed lookups: return the default when the key is missing or has another type.
std::string strOr(const QJsonObject& o, const char* key, const std::string& def = {});
qint64 intOr(const QJsonObject& o, const char* key, qint64 def = 0);
bool boolOr(const QJsonObject& o, const char* key, bool def = false);
double doubleOr(const QJsonObject& o, const char* key, double def = 0.0);

// Compact UTF-8 JSON serialization (QJsonDocument::Compact).
QByteArray dump(const QJsonObject& o);
QByteArray dump(const QJsonArray& a);
std::string dumpString(const QJsonObject& o);
std::string dumpString(const QJsonArray& a);

// Strict parse; returns a null QJsonDocument on invalid input.
QJsonDocument parse(const char* data, size_t size);
inline QJsonDocument parse(const std::string& text) {
    return parse(text.data(), text.size());
}

// Settings rows are JSON text: per data-formats.md, "app.settings.v1" is a JSON string
// whose contents are a JSON object. encodeSettingsRow writes that double-encoded form;
// decodeSettingsRow also accepts a directly stored object.
std::string encodeSettingsRow(const QJsonObject& o);
bool decodeSettingsRow(const std::string& raw, QJsonObject& out);

}  // namespace cppterm::json
