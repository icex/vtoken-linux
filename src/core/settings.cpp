// SPDX-License-Identifier: GPL-3.0-or-later
#include "settings.h"

#include "log.h"

#include <KConfigGroup>

#include <kconfig_version.h>

namespace vtoken {

namespace {

KConfigGroup server(const KSharedConfig::Ptr &config)
{
    return config->group(QStringLiteral("Server"));
}

KConfigGroup session(const KSharedConfig::Ptr &config)
{
    return config->group(QStringLiteral("Session"));
}

} // namespace

Settings::Settings()
    : m_config(KSharedConfig::openConfig(QStringLiteral("vtokenrc")))
{
}

QUrl Settings::rootUrl() const
{
    return QUrl(server(m_config).readEntry("RootUrl", QStringLiteral("https://websign.ro")));
}

QString Settings::compatVersion() const
{
    return server(m_config).readEntry("CompatVersion", QStringLiteral("1.0.9581.20968"));
}

QString Settings::caFile() const
{
    return server(m_config).readEntry("CaFile", QString());
}

QString Settings::clientId() const
{
    return session(m_config).readEntry("ClientId", QString());
}

void Settings::setClientId(const QString &id)
{
    KConfigGroup group = session(m_config);
    if (id.isEmpty())
        group.deleteEntry("ClientId");
    else
        group.writeEntry("ClientId", id);
    save();
}

bool Settings::isSessionKept() const
{
    return session(m_config).readEntry("Kept", false);
}

void Settings::setSessionKept(bool isKept)
{
    session(m_config).writeEntry("Kept", isKept);
    save();
}

bool Settings::isSessionLeftOver() const
{
    return session(m_config).readEntry("Leftover", false);
}

void Settings::setSessionLeftOver(bool isLeftOver)
{
    session(m_config).writeEntry("Leftover", isLeftOver);
    save();
}

void Settings::save()
{
#if KCONFIG_VERSION >= QT_VERSION_CHECK(6, 33, 0)
    const bool written = m_config->syncNow();
#else
    const bool written = m_config->sync();
#endif
    if (!written)
        qCWarning(lcCore, "vtokenrc cannot be written, so it still says what it said before");
}

} // namespace vtoken
