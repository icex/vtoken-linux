// SPDX-License-Identifier: GPL-3.0-or-later
//
// What may be signed, and whether it was signed correctly.
#pragma once

#include "wire.h"
#include "x509certificate.h"

namespace vtoken {

/// Whether webSIGN can sign this with the certificate's key: for PKCS#1 v1.5 a
/// DigestInfo of SHA-1, SHA-256, SHA-384 or SHA-512, for PSS a bare hash of one
/// of them, with MGF1 over the same hash.
bool isSignable(const wire::SignRequest &request, const X509Certificate &certificate);

/// webSIGN's name for the hash of a signable request, such as "sha256".
QString hashName(const wire::SignRequest &request);

/// Whether this is the requested signature, by this certificate's key.
bool verifies(const QByteArray &signature, const wire::SignRequest &request, const X509Certificate &certificate);

/// Whether this certificate's key made a signature of the requested kind, even
/// if it is over something else or with another salt length. To tell in the
/// log what went wrong.
bool madeByKeyOf(const X509Certificate &certificate, const QByteArray &signature, const wire::SignRequest &request);

} // namespace vtoken
