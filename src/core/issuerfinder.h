// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "coreoptions.h"
#include "x509certificate.h"

#include <QNetworkAccessManager>
#include <QObject>
#include <QSet>

#include <functional>
#include <memory>

namespace vtoken {

/// Finds the certificates between those of the user and the root. Browsers
/// need them: a site names the authorities it accepts, and that may be one
/// further up than the direct issuer.
class IssuerFinder : public QObject
{
    Q_OBJECT

public:
    explicit IssuerFinder(CoreOptions::Duration timeout);

    /// Those that were found before, also by an earlier run of the app.
    QList<X509Certificate> knownIssuers(const QList<X509Certificate> &certificates) const;

    /// Asks the authorities' servers for the missing ones, one after the other.
    /// Replaces a search that is still running. `done` is called later, also
    /// if nothing can be found.
    void search(const QList<X509Certificate> &certificates, std::function<void()> done);
    void cancel();

    /// Cancels, and forgets what was found.
    void clear();

private:
    struct Chains {
        QList<X509Certificate> issuers;
        QList<X509Certificate> withoutIssuer; ///< where a chain breaks off
    };
    Chains follow(const QList<X509Certificate> &certificates) const;
    void searchNext();
    void fetch(const QUrl &url, const X509Certificate &issued);

    const CoreOptions::Duration m_timeout;
    QNetworkAccessManager m_network;
    QList<X509Certificate> m_known;

    struct Search : QObject {
        QList<X509Certificate> certificates;
        std::function<void()> done;
        QSet<QUrl> tried;
    };
    std::unique_ptr<Search> m_search;
};

} // namespace vtoken
