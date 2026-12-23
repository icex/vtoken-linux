// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QObject>
#include <QProcess>
#include <QTemporaryDir>

namespace vtoken {

/// Runs tests/mock/websign_mock.py and its small certificate authority.
class MockServer : public QObject
{
    Q_OBJECT

public:
    /// Returns when the server is ready.
    MockServer();
    ~MockServer() override;

    QString root() const { return m_root; }
    QString caFile() const { return pki("tls-ca.pem"); }
    /// One of the files that tests/mock/pki.py describes.
    QString pki(const char *file) const { return m_pki.filePath(QLatin1StringView(file)); }
    /// The key id of the certificate "user", "other", …
    QByteArray keyId(const char *certificate) const;

    /// These wait for the answer. Meanwhile the core goes on with its work.
    void configure(const QJsonObject &changes);
    /// "approve", "deny", "expire", "revoke" or "reset".
    void command(const char *name);

    /// How often the core has called this, e.g. "authorize".
    int count(const char *call);
    /// What the original app would not have sent.
    QStringList violations();

private:
    QByteArray request(const QString &path, const QByteArray *body = nullptr);

    QTemporaryDir m_pki;
    QProcess m_process;
    QString m_root;
    QNetworkAccessManager m_network;
};

} // namespace vtoken
