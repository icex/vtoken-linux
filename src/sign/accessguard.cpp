// SPDX-License-Identifier: GPL-3.0-or-later
#include "accessguard.h"

#include <QRandomGenerator>

#include <algorithm>
#include <array>
#include <secport.h>

namespace vtoken::sign {

namespace {

/// 256 random bits in a form that fits into an address and a header.
QByteArray randomSecret()
{
    std::array<quint32, 8> bits;
    QRandomGenerator::system()->fillRange(bits.data(), bits.size());
    return QByteArray(reinterpret_cast<const char *>(bits.data()), sizeof bits)
        .toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
}

/// Takes the same time wherever the difference is.
bool sameSecret(QByteArrayView a, QByteArrayView b)
{
    return a.size() == b.size() && NSS_SecureMemcmp(a.data(), b.data(), size_t(a.size())) == 0;
}

} // namespace

AccessGuard::AccessGuard(quint16 port, std::function<Clock::time_point()> now)
    : m_authority("127.0.0.1:" + QByteArray::number(port))
    , m_launchCode(randomSecret())
    , m_sessionKey(randomSecret())
    , m_now(std::move(now))
    , m_launchCodeExpiry(m_now() + LaunchCodeLifetime)
{
}

QString AccessGuard::launchUrl() const
{
    return QString::fromLatin1("http://" + m_authority + "/#" + m_launchCode);
}

QByteArray AccessGuard::openSession(QByteArrayView launchCode)
{
    const std::lock_guard lock(m_mutex);
    if (m_launchCodeUsed || m_now() >= m_launchCodeExpiry || !sameSecret(launchCode, m_launchCode))
        throw errors::badCode;
    m_launchCodeUsed = true;
    return m_sessionKey;
}

bool AccessGuard::admits(const HttpRequest &request) const
{
    if (!comesFromOurPage(request))
        return false;
    // The page itself holds no secrets, and it needs the key only after it
    // has asked for one.
    if (!request.path.startsWith(QStringLiteral("/api/")) || request.path == QStringLiteral("/api/session"))
        return true;
    const auto keys = request.headers.values("x-vtoken-key");
    return keys.size() == 1 && sameSecret(keys.constFirst(), m_sessionKey);
}

bool AccessGuard::comesFromOurPage(const HttpRequest &request) const
{
    // A host name that an attacker makes resolve to 127.0.0.1 shows up here.
    const auto hosts = request.headers.values("host");
    if (hosts.size() != 1 || hosts.constFirst() != m_authority)
        return false;

    // Browsers send these two; other programs may leave them out.
    const auto origins = request.headers.values("origin");
    const auto sites = request.headers.values("sec-fetch-site");
    return std::ranges::all_of(origins, [this](const QByteArray &origin) { return origin == "http://" + m_authority; })
        && std::ranges::all_of(sites, [](const QByteArray &site) { return site == "same-origin" || site == "none"; });
}

} // namespace vtoken::sign
