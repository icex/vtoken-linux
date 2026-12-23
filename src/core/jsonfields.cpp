// SPDX-License-Identifier: GPL-3.0-or-later
#include "jsonfields.h"

#include "log.h"

#include <QJsonDocument>
#include <QStringTokenizer>

#include <algorithm>
#include <utility>

namespace vtoken {

namespace {

const char *typeName(const QJsonValue &value)
{
    switch (value.type()) {
    case QJsonValue::Null:
        return "null";
    case QJsonValue::Bool:
        return "a boolean";
    case QJsonValue::Double:
        return "a number";
    case QJsonValue::String:
        return "a string";
    case QJsonValue::Array:
        return "a list";
    case QJsonValue::Object:
        return "an object";
    case QJsonValue::Undefined:
        return "missing";
    }
    Q_UNREACHABLE_RETURN("");
}

} // namespace

JsonFields::JsonFields(const QByteArray &body)
{
    const QJsonDocument document = QJsonDocument::fromJson(body);
    if (document.isObject())
        m_root = document.object();
    else if (document.isArray())
        m_root = document.array();
    else if (const QByteArray text = body.trimmed(); text.startsWith('{') || text.startsWith('['))
        m_error = QStringLiteral("%1 bytes of broken JSON").arg(body.size());
    else
        m_error = QStringLiteral("no JSON but: ") + loggable(body);

    m_notifications = m_root[u"notifications"].toObject();
    if (const QJsonValue wrapped = m_root[u"response"]; wrapped.isObject() || wrapped.isArray())
        m_root = wrapped;
}

QString JsonFields::text(QLatin1StringView path)
{
    const QJsonValue value = required(path);
    const QString text = value.isDouble() ? value.toVariant().toString() : value.toString();
    if (text.isEmpty())
        complain(path, value, "a string with something in it");
    return text;
}

qint64 JsonFields::number(QLatin1StringView path)
{
    const QJsonValue value = required(path);
    bool isNumber = value.isDouble();
    // Within what a double can count, because converting 1e300 is undefined.
    const qint64 number = isNumber ? qint64(std::clamp(value.toDouble(), -0x1p53, 0x1p53))
                                   : value.toString().toLongLong(&isNumber);
    if (!isNumber)
        complain(path, value, "a number");
    return number;
}

bool JsonFields::flag(QLatin1StringView path)
{
    const QJsonValue value = required(path);
    const QString text = value.toString().toLower();
    const bool isTrue = text == QLatin1StringView("true");
    if (!value.isBool() && !isTrue && text != QLatin1StringView("false"))
        complain(path, value, "a boolean");
    return value.toBool(isTrue);
}

QJsonArray JsonFields::list(QLatin1StringView path)
{
    const QJsonValue value = required(path);
    if (!value.isArray())
        complain(path, value, "a list");
    return value.toArray();
}

QUrl JsonFields::httpsUrl(QLatin1StringView path)
{
    const QJsonValue value = required(path);
    const QUrl url(value.toString(), QUrl::StrictMode);
    if (url.scheme() == QLatin1StringView("https") && !url.host().isEmpty())
        return url;
    complain(path, value, "an https address");
    return {};
}

QJsonValue JsonFields::optional(QLatin1StringView path) const
{
    QString ignored;
    return find(path, &ignored);
}

QJsonValue JsonFields::find(QLatin1StringView path, QString *error) const
{
    QJsonValue value = m_root;
    for (const QLatin1StringView name : qTokenize(path, u'.')) {
        const QJsonValue parent = value;
        value = parent.toObject().value(name);
        if (value.isUndefined()) {
            // The names that are there may tell what the field is called now.
            const QJsonObject present = (parent.isArray() ? parent.toArray().first() : parent).toObject();
            *error = QStringLiteral("%1 is missing, instead there is %2 with: %3")
                         .arg(path, QLatin1StringView(typeName(parent)),
                              loggable(present.keys().join(QStringLiteral(", ")).toUtf8()));
            return {};
        }
    }
    return value;
}

QJsonValue JsonFields::required(QLatin1StringView path)
{
    QString error;
    const QJsonValue value = find(path, &error);
    if (m_error.isEmpty())
        m_error = std::move(error);
    return value;
}

void JsonFields::complain(QLatin1StringView path, const QJsonValue &value, const char *expected)
{
    if (m_error.isEmpty())
        m_error = QStringLiteral("%1 is %2 instead of %3")
                      .arg(path, QLatin1StringView(typeName(value)), QLatin1StringView(expected));
}

} // namespace vtoken
