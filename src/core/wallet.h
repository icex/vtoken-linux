// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "coreoptions.h"
#include "issuerfinder.h"
#include "token.h"

#include <QObject>

#include <functional>

namespace vtoken {

/// The certificates of the account, and what the virtual token shows of them.
/// Outlives the sign-in, and the app.
class Wallet : public QObject
{
    Q_OBJECT

public:
    explicit Wallet(const CoreOptions &options);

    const Token &token() const { return m_token; }

    /// What the last sign-in left on disk.
    void load();

    /// Takes over the certificates (DER) of an account that has just signed in.
    /// This happens, and `done` is called, once their issuers are known or
    /// cannot be found: programs should not see the token change twice.
    void replace(const QList<QByteArray> &certificates, std::function<void()> done);
    void cancelReplace();

    /// Forgets everything, also on disk.
    void clear();

Q_SIGNALS:
    void changed();

private:
    void show(const QList<X509Certificate> &holders);

    IssuerFinder m_issuers;
    Token m_token;
};

} // namespace vtoken
