// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QSslServer>

namespace vtoken {

/// A webSIGN that takes every request and answers whatever the test wants, for
/// what tests/mock/websign_mock.py is too well-behaved to do.
///
/// Calls go by the name that they have in their path: "appConfig",
/// "CheckVersion", "device", "token", "certificates", "CreateSession",
/// "uploadjson", "sign", "signingParams", "resendAuthorizationCode", "authorize",
/// "download". Unless told otherwise it lets everybody in, and signs with zeros.
class OddServer : public QObject
{
    Q_OBJECT

public:
    struct Request {
        QString call;
        QByteArray line;                          ///< "GET /path HTTP/1.1"
        QHash<QByteArray, QByteArray> headers;    ///< names in lower case
        QByteArray body;
        int connection = 0; ///< a number, to see which requests share one
    };
    struct Answer {
        int status = 200;
        QByteArray body = {};
        QByteArray header = {}; ///< one more, such as "Location: …"
        /// Ends the connection instead, after this many bytes of the body.
        int cutAfter = -1;
        int delay = 0; ///< in ms
    };

    /// `pki` is a directory made by tests/mock/pki.py.
    explicit OddServer(const QString &pki);

    QString root() const;
    /// The usual answer to a call, to change a detail of it.
    QJsonObject usual(const QString &call) const;

    /// Answers to a call, one after the other. The last one stays.
    void answer(const QString &call, const QList<Answer> &answers) { m_answers.insert(call, answers); }
    void answer(const QString &call, const QJsonObject &body);
    void answerAsUsual() { m_answers.clear(); }

    QList<Request> requests;
    int count(const QString &call) const;
    Request last(const QString &call) const;

private:
    void serve(QTcpSocket *connection);
    Answer answerTo(const Request &request);

    QString m_pki;
    QSslServer m_server;
    int m_connections = 0;
    QHash<QString, QList<Answer>> m_answers;
};

} // namespace vtoken
