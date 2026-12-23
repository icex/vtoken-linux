// SPDX-License-Identifier: GPL-3.0-or-later
//
// The public certificates on disk, see "User data" in docs/design.md. Problems
// are logged and otherwise treated like missing files.
#pragma once

#include "x509certificate.h"

#include <QList>

namespace vtoken::certificatefiles {

/// Those of the last sign-in.
QList<X509Certificate> load();
void save(const QList<X509Certificate> &certificates);

/// Issuers that were downloaded once. Not to be trusted without a look at the
/// signature: anything could be in a cache.
QList<X509Certificate> loadIssuers();
void saveIssuer(const X509Certificate &issuer);

/// Deletes all of the above.
void removeAll();

} // namespace vtoken::certificatefiles
