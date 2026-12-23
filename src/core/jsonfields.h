// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>
#include <QUrl>

namespace vtoken {

/// Reads the fields we need from one of webSIGN's answers. Whether they are
/// called and shaped like this has only been read off the original app, so
/// error() describes the first deviation in enough detail to correct us. It
/// names the fields but not what is in them, such as somebody's name.
///
/// webSIGN wraps most of its answers in an object called "response", but not all
/// of them. That is taken off here, so it makes no difference.
///
/// Paths look like "keyId.value". Strings and numbers may stand in for each
/// other, as they do for the original.
class JsonFields
{
public:
    explicit JsonFields(const QByteArray &body);
    explicit JsonFields(const QJsonObject &object) : m_root(object) {}

    QString text(QLatin1StringView path);
    qint64 number(QLatin1StringView path);
    bool flag(QLatin1StringView path);
    QJsonArray list(QLatin1StringView path);
    /// An address that is not https counts as missing.
    QUrl httpsUrl(QLatin1StringView path);

    /// Null if there is no such field. That is not an error.
    QJsonValue optional(QLatin1StringView path) const;

    /// Messages for the user, which can accompany any answer: lists of strings,
    /// called "errorNotifications", "warningNotifications" and so on.
    const QJsonObject &notifications() const { return m_notifications; }

    /// Empty if every field was there.
    const QString &error() const { return m_error; }

private:
    QJsonValue find(QLatin1StringView path, QString *error) const;
    QJsonValue required(QLatin1StringView path);
    void complain(QLatin1StringView path, const QJsonValue &value, const char *expected);

    QJsonValue m_root;
    QJsonObject m_notifications;
    QString m_error;
};

} // namespace vtoken
