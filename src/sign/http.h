// SPDX-License-Identifier: GPL-3.0-or-later
//
// Requests and responses as the program sees them, without libmicrohttpd.
#pragma once

#include <QByteArray>
#include <QHash>
#include <QString>

namespace vtoken::sign {

struct HttpRequest {
    QByteArray method;
    QString path;                              ///< percent-decoded, without the query
    QHash<QString, QString> query;
    QMultiHash<QByteArray, QByteArray> headers; ///< names in lower case
    QByteArray body;
};

struct HttpResponse {
    int status = 200;
    QByteArray contentType;
    QByteArray body;
    QByteArray contentDisposition;
};

/// Thrown to answer a request with {"error": code}.
struct HttpError {
    int status;
    const char *code;
};

namespace errors {
inline constexpr HttpError badRequest{400, "bad-request"};
inline constexpr HttpError damagedPage{400, "damaged-page"};
inline constexpr HttpError forbidden{403, "forbidden"};
inline constexpr HttpError badCode{403, "bad-code"};
inline constexpr HttpError wrongPassword{403, "wrong-password"};
inline constexpr HttpError notFound{404, "not-found"};
inline constexpr HttpError noDocument{404, "no-document"};
inline constexpr HttpError noResult{404, "no-result"};
inline constexpr HttpError unknownCertificate{404, "unknown-certificate"};
inline constexpr HttpError wrongMethod{405, "wrong-method"};
inline constexpr HttpError busy{409, "busy"};
inline constexpr HttpError changesForbidden{409, "changes-forbidden"};
inline constexpr HttpError ambiguous{409, "ambiguous"};
inline constexpr HttpError otherDocument{409, "other-document"};
inline constexpr HttpError noPath{409, "no-path"};
inline constexpr HttpError tooLarge{413, "too-large"};
inline constexpr HttpError notAPdf{415, "not-a-pdf"};
inline constexpr HttpError damaged{415, "damaged"};
inline constexpr HttpError internal{500, "internal"};
inline constexpr HttpError writeFailed{500, "write-failed"};
} // namespace errors

/// What answers the requests that passed the loopback protections. Its
/// functions are called from many threads at once and may throw HttpError.
class HttpHandler
{
public:
    virtual ~HttpHandler() = default;

    /// Asked when the headers have arrived: how many bytes may follow.
    virtual qsizetype bodyLimit(const HttpRequest &request) = 0;
    virtual HttpResponse respond(const HttpRequest &request) = 0;
};

} // namespace vtoken::sign
