// SPDX-License-Identifier: GPL-3.0-or-later
//
// The JSON of the HTTP API, see docs/design.md.
#pragma once

#include "documentstore.h"
#include "signingdesk.h"
#include "token.h"

#include <QJsonObject>

namespace vtoken::sign {

QJsonObject toJson(const Certificate &certificate);
QJsonObject toJson(const Document &document);
QJsonObject toJson(const SigningStatus &status);

/// Throws errors::badRequest if this is not a JSON object.
QJsonObject parseObject(const QByteArray &json);

/// A SignRequest for this document. Throws errors::badRequest if it does not
/// make sense, errors::otherDocument if it was made for another document,
/// errors::changesForbidden or errors::ambiguous if it cannot be signed, and
/// errors::unknownCertificate if the certificate is not there.
SigningJob readSignRequest(const QJsonObject &request, const DocumentPtr &document,
                           const QList<Certificate> &certificates);

} // namespace vtoken::sign
