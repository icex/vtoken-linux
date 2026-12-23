// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "vtoken_ipc.h"
#include "x509certificate.h"

#include <QList>

namespace vtoken {

/// What programs find on the virtual token. Does not change once made: when
/// the certificates change there is a new one.
class Token
{
public:
    struct Entry {
        vtk_cert_kind kind;
        QString label; ///< unique within the token, without ':'
        X509Certificate certificate;
    };

    Token() = default;
    Token(const QList<X509Certificate> &holders, const QList<X509Certificate> &issuers);

    /// The holders' certificates first, then their issuers.
    const QList<Entry> &entries() const { return m_entries; }
    bool isEmpty() const { return m_entries.isEmpty(); }

    /// The same for the same certificates, also after a restart. 0 if empty.
    quint32 generation() const { return m_generation; }

    /// Of a holder's certificate, i.e. one that can sign. Null if there is none.
    const Entry *findKey(const QByteArray &keyId) const;

    /// The payload that answers VTK_LIST.
    const QByteArray &listing() const { return m_listing; }

private:
    QList<Entry> m_entries;
    quint32 m_generation = 0;
    QByteArray m_listing;
};

} // namespace vtoken
