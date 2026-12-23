// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <KSharedConfig>

#include <QString>
#include <QUrl>

namespace vtoken {

/// The core's part of vtokenrc, see "User data" in docs/design.md.
class Settings
{
public:
    Settings();

    QUrl rootUrl() const;
    /// Version of the original app that we speak like.
    QString compatVersion() const;
    /// PEM file with an extra root certificate, for tests. Usually empty.
    QString caFile() const;

    /// The account webSIGN remembers us by. Empty before the first sign-in.
    QString clientId() const;
    void setClientId(const QString &id);

private:
    const KSharedConfig::Ptr m_config;
};

} // namespace vtoken
