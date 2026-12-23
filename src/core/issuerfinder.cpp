// SPDX-License-Identifier: GPL-3.0-or-later
#include "issuerfinder.h"

#include "certificatefiles.h"
#include "log.h"

#include <QNetworkReply>
#include <QTimer>

#include <algorithm>

namespace vtoken {

namespace {

constexpr int maxLevels = 4;
constexpr int maxRedirects = 3;
constexpr qint64 maxSize = 64 * 1024;

} // namespace

IssuerFinder::IssuerFinder(CoreOptions::Duration timeout)
    : m_timeout(timeout)
    , m_known(certificatefiles::loadIssuers())
{
}

IssuerFinder::Chains IssuerFinder::follow(const QList<X509Certificate> &certificates) const
{
    Chains chains;
    for (X509Certificate certificate : certificates) {
        for (int level = 0; level < maxLevels; ++level) {
            const auto issuer = std::ranges::find_if(
                m_known, [&](const X509Certificate &known) { return certificate.isIssuedBy(known); });
            if (issuer == m_known.end()) {
                chains.withoutIssuer.append(certificate);
                break;
            }
            // Browsers have their own opinion about roots.
            if (issuer->isSelfIssued())
                break;
            const auto sameAsIssuer = [&](const X509Certificate &other) { return other.id == issuer->id; };
            if (std::ranges::none_of(chains.issuers, sameAsIssuer))
                chains.issuers.append(*issuer);
            certificate = *issuer;
        }
    }
    return chains;
}

QList<X509Certificate> IssuerFinder::knownIssuers(const QList<X509Certificate> &certificates) const
{
    return follow(certificates).issuers;
}

void IssuerFinder::search(const QList<X509Certificate> &certificates, std::function<void()> done)
{
    m_search = std::make_unique<Search>();
    m_search->certificates = certificates;
    m_search->done = std::move(done);
    QMetaObject::invokeMethod(m_search.get(), [this] { searchNext(); }, Qt::QueuedConnection);
}

void IssuerFinder::cancel()
{
    m_search.reset();
}

void IssuerFinder::clear()
{
    cancel();
    m_known.clear();
}

/// Follows the chains from the beginning each time, because a certificate that
/// was just found may continue more than one of them.
void IssuerFinder::searchNext()
{
    const QList<X509Certificate> withoutIssuer = follow(m_search->certificates).withoutIssuer;
    for (const X509Certificate &certificate : withoutIssuer) {
        for (const QUrl &url : certificate.issuerUrls) {
            if (!m_search->tried.contains(url)) {
                m_search->tried.insert(url);
                fetch(url, certificate);
                return;
            }
        }
    }
    for (const X509Certificate &certificate : withoutIssuer)
        qCInfo(lcCore).noquote() << "Going on without the issuer of certificate" << certificate.shortId();
    const std::unique_ptr<Search> finished = std::move(m_search);
    finished->done();
}

void IssuerFinder::fetch(const QUrl &url, const X509Certificate &issued)
{
    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setMaximumRedirectsAllowed(maxRedirects);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);

    QNetworkReply *reply = m_network.get(request);
    reply->setParent(m_search.get()); // so that it ends together with the search
    QTimer::singleShot(m_timeout, reply, &QNetworkReply::abort);
    connect(reply, &QNetworkReply::readyRead, reply, [reply] {
        if (reply->bytesAvailable() > maxSize)
            reply->abort();
    });
    connect(reply, &QNetworkReply::finished, m_search.get(), [this, reply, issued] {
        reply->setParent(nullptr);
        reply->deleteLater();
        const bool downloaded = reply->error() == QNetworkReply::NoError;
        const auto issuer = X509Certificate::parse(downloaded ? reply->readAll() : QByteArray());
        QString outcome;
        if (!downloaded) {
            outcome = masked(reply->errorString());
        } else if (!issuer) {
            outcome = QStringLiteral("not a certificate");
        } else if (!issued.isIssuedBy(*issuer)) {
            outcome = QStringLiteral("not the issuer, its key does not verify the signature");
        } else {
            outcome = QStringLiteral("found, ") + QString::fromLatin1(issuer->shortId());
            m_known.append(*issuer);
            certificatefiles::saveIssuer(*issuer);
        }
        qCInfo(lcCore).noquote().nospace() << "Issuer of certificate " << issued.shortId() << " from "
                                           << reply->url().host() << ": " << outcome;
        searchNext();
    });
}

} // namespace vtoken
