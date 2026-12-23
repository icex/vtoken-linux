// SPDX-License-Identifier: GPL-3.0-or-later
//
// The virtual token as NSS and Poppler see it. NSS keeps one state for the
// whole process, so these are functions and not a class.
#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QList>
#include <QString>

namespace vtoken::sign {

struct Certificate {
    QByteArray id;    ///< SHA-256 of the DER certificate, as in the app
    QString nickname; ///< how NSS calls it: "<token>:<label>"
    QString label;
    QString name;     ///< common name of the holder
    QString issuer;   ///< common name of the issuer
    QDateTime notAfter;
};

/// What the module offers besides PKCS#11, see "Between module and app" in
/// docs/design.md. Both can be called from any thread.
struct TokenControls {
    void (*setDocument)(const char *utf8);
    void (*cancelPending)();
};

/// Loads the PKCS#11 module into this process, after initialisePoppler().
/// Throws std::runtime_error.
TokenControls loadToken(const QString &modulePath);

/// The certificates that can sign, expired ones included.
QList<Certificate> listCertificates();

} // namespace vtoken::sign
