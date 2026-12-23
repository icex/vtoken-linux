// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QList>
#include <QString>
#include <QUrl>

#include <openssl/types.h>

#include <memory>
#include <optional>

namespace vtoken {

/// A certificate with everything the app wants to know about it.
struct X509Certificate {
    /// Reads DER, or PEM, which some CAs publish although RFC 5280 asks for
    /// DER. Nothing if it is neither, or damaged.
    static std::optional<X509Certificate> parse(const QByteArray &bytes);

    QByteArray der;
    QByteArray id;     ///< SHA-256 of der
    QByteArray issuer; ///< DER, like serial and subject
    QByteArray serial;
    QByteArray subject;
    QString subjectName; ///< common name, fit to be shown and never empty
    QString issuerName;
    QDateTime notBefore;
    QDateTime notAfter;
    QByteArray modulus; ///< big-endian; empty unless this is an RSA key
    QByteArray exponent;
    QList<QUrl> issuerUrls; ///< where the CA publishes the issuer's certificate

    bool isRsa() const { return !modulus.isEmpty(); }
    bool isSelfIssued() const { return issuer == subject; }
    /// Whether `other` is named as the issuer and its key verifies the signature.
    bool isIssuedBy(const X509Certificate &other) const;

    /// A few digits of the id: how logs tell certificates apart without names.
    QByteArray shortId() const { return id.first(4).toHex(); }

    std::shared_ptr<X509> x509;
};

} // namespace vtoken
