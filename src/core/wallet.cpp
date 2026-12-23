// SPDX-License-Identifier: GPL-3.0-or-later
#include "wallet.h"

#include "certificatefiles.h"
#include "log.h"

#include <algorithm>

namespace vtoken {

namespace {

QList<X509Certificate> parseAll(const QList<QByteArray> &encoded)
{
    QList<X509Certificate> certificates;
    for (const QByteArray &der : encoded) {
        const auto certificate = X509Certificate::parse(der);
        if (!certificate)
            qCWarning(lcCore, "Skipping %lld bytes from webSIGN that are not a certificate", qlonglong(der.size()));
        else if (std::ranges::none_of(certificates, [&](const auto &other) { return other.id == certificate->id; }))
            certificates.append(*certificate);
    }
    return certificates;
}

/// Those worth offering: with an RSA key, and not expired unless all are.
QList<X509Certificate> usable(const QList<X509Certificate> &all)
{
    QList<X509Certificate> valid;
    QList<X509Certificate> expired;
    for (const X509Certificate &certificate : all) {
        const bool isExpired = certificate.notAfter < QDateTime::currentDateTimeUtc();
        if (certificate.isRsa())
            (isExpired ? expired : valid).append(certificate);
        qCInfo(lcCore, "Certificate %s: %s, %s on %s", certificate.shortId().constData(),
               certificate.isRsa() ? "RSA" : "not RSA and therefore skipped", isExpired ? "expired" : "expires",
               qUtf8Printable(certificate.notAfter.toString(Qt::ISODate)));
    }
    return valid.isEmpty() ? expired : valid;
}

} // namespace

Wallet::Wallet(const CoreOptions &options)
    : m_issuers(options.issuerFetch)
{
}

void Wallet::load()
{
    const QList<X509Certificate> holders = usable(certificatefiles::load());
    show(holders);
    // The cache may have been cleaned, or the last search may have failed.
    m_issuers.search(holders, [this, holders] { show(holders); });
}

void Wallet::replace(const QList<QByteArray> &certificates, std::function<void()> done)
{
    const QList<X509Certificate> all = parseAll(certificates);
    const QList<X509Certificate> holders = usable(all);
    m_issuers.search(holders, [this, all, holders, done = std::move(done)] {
        certificatefiles::save(all);
        show(holders);
        done();
    });
}

void Wallet::cancelReplace()
{
    m_issuers.cancel();
}

void Wallet::clear()
{
    m_issuers.clear();
    certificatefiles::removeAll();
    show({});
}

void Wallet::show(const QList<X509Certificate> &holders)
{
    const Token token(holders, m_issuers.knownIssuers(holders));
    if (token.generation() == m_token.generation())
        return;
    m_token = token;
    qCInfo(lcCore, "The token has %lld certificates, generation %08x", qlonglong(m_token.entries().size()),
           m_token.generation());
    Q_EMIT changed();
}

} // namespace vtoken
