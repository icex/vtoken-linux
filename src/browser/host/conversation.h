// SPDX-License-Identifier: GPL-3.0-or-later
//
// What the extension says and what it is told; the messages are listed under
// "Browser extension and native host" in docs/design.md.
#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QString>
#include <QTemporaryFile>

#include <memory>
#include <optional>

class Conversation
{
public:
    /// The answer to a message, if it is one that gets an answer.
    std::optional<QJsonObject> handle(const QByteArray &message);

private:
    /// A PDF on its way in. Its file is deleted together with this object
    /// unless vtoken-sign has taken it over.
    struct Transfer
    {
        QString name;
        qint64 size = 0;
        bool isRefetched = false; ///< may differ from what the user has seen
        QTemporaryFile file;
        QLatin1StringView problem; ///< told once everything has arrived
    };

    std::optional<QJsonObject> begin(const QJsonObject &message);
    std::optional<QJsonObject> append(const QJsonObject &message);
    QJsonObject finish();

    std::unique_ptr<Transfer> transfer_;
};
