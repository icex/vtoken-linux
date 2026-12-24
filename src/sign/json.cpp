// SPDX-License-Identifier: GPL-3.0-or-later
#include "json.h"

#include "http.h"

#include <QJsonArray>
#include <QJsonDocument>

#include <algorithm>
#include <cmath>

namespace vtoken::sign {

using namespace Qt::StringLiterals;

namespace {

QJsonValue toJson(const QDateTime &time)
{
    return time.isValid() ? time.toUTC().toString(Qt::ISODate) : QJsonValue();
}

QJsonObject toJson(const QRectF &rect)
{
    return {{u"x"_s, rect.x()}, {u"y"_s, rect.y()}, {u"width"_s, rect.width()}, {u"height"_s, rect.height()}};
}

QJsonObject toJson(const Signature &signature)
{
    const auto status = signature.status == Signature::Status::Valid ? u"valid"_s
        : signature.status == Signature::Status::Invalid             ? u"invalid"_s
                                                                     : u"unknown"_s;
    return {{u"field"_s, signature.field},
            {u"signer"_s, signature.signer},
            {u"time"_s, toJson(signature.time)},
            {u"reason"_s, signature.reason},
            {u"location"_s, signature.location},
            {u"status"_s, status},
            {u"coversWholeDocument"_s, signature.coversWholeDocument}};
}

/// What a request to sign the document is answered with. Null if there is no
/// obstacle.
const HttpError *errorFor(Obstacle obstacle)
{
    switch (obstacle) {
    case Obstacle::None:
        break;
    case Obstacle::ChangesForbidden:
        return &errors::changesForbidden;
    case Obstacle::Ambiguous:
        return &errors::ambiguous;
    }
    return nullptr;
}

QString toCode(SigningProblem problem)
{
    switch (problem) {
    case SigningProblem::Cancelled:
        return u"cancelled"_s;
    case SigningProblem::SignInRequired:
        return u"sign-in-required"_s;
    case SigningProblem::NotRunning:
        return u"not-running"_s;
    case SigningProblem::CertificateGone:
        return u"certificate-gone"_s;
    case SigningProblem::Refused:
        return u"refused"_s;
    case SigningProblem::UnsupportedForm:
        return u"unsupported-form"_s;
    case SigningProblem::Incomplete:
        return u"incomplete"_s;
    case SigningProblem::Altered:
        return u"altered"_s;
    case SigningProblem::WriteFailed:
        return u"write-failed"_s;
    case SigningProblem::Internal:
        break;
    }
    return u"internal"_s;
}

template <typename Item>
QJsonArray toArray(const QList<Item> &items, QJsonObject (*convert)(const Item &))
{
    QJsonArray array;
    for (const Item &item : items)
        array.append(convert(item));
    return array;
}

QString readString(const QJsonValue &value)
{
    if (!value.isString())
        throw errors::badRequest;
    return value.toString();
}

double readNumber(const QJsonValue &value, double least, double most)
{
    const double number = value.toDouble(std::nan(""));
    if (!(number >= least && number <= most))
        throw errors::badRequest;
    return number;
}

QRectF readRect(const QJsonValue &value)
{
    // Positions are rounded on the way here.
    constexpr double Tolerance = 1e-6;
    const QRectF rect(readNumber(value[u"x"], 0, 1), readNumber(value[u"y"], 0, 1), readNumber(value[u"width"], 0, 1),
                      readNumber(value[u"height"], 0, 1));
    if (rect.isEmpty() || rect.right() > 1 + Tolerance || rect.bottom() > 1 + Tolerance)
        throw errors::badRequest;
    return rect;
}

Appearance readAppearance(const QJsonValue &value, const Document &document, bool inField)
{
    constexpr double LargestFont = 72;

    Appearance appearance;
    appearance.text = readString(value[u"text"]);
    appearance.fontSize = readNumber(value[u"fontSize"], 1, LargestFont);
    if (appearance.text.trimmed().isEmpty())
        throw errors::badRequest;
    if (!inField) {
        const double page = readNumber(value[u"page"], 0, double(document.content->pages.size() - 1));
        appearance.page = int(page);
        if (appearance.page != page)
            throw errors::badRequest;
        appearance.rect = readRect(value[u"rect"]);
    }
    return appearance;
}

} // namespace

QJsonObject toJson(const Certificate &certificate)
{
    return {{u"id"_s, QString::fromLatin1(certificate.id.toHex())},
            {u"label"_s, certificate.label},
            {u"name"_s, certificate.name},
            {u"issuer"_s, certificate.issuer},
            {u"notAfter"_s, toJson(certificate.notAfter)},
            {u"expired"_s, certificate.notAfter < QDateTime::currentDateTime()}};
}

QJsonObject toJson(const Document &document)
{
    QJsonObject object{{u"id"_s, document.id},
                       {u"name"_s, document.name},
                       {u"size"_s, document.pdf.size()},
                       {u"canSaveNextToOriginal"_s, !document.savingPath.isEmpty()},
                       {u"needsPassword"_s, !document.content}};
    if (!document.content)
        return object;
    const HttpError *obstacle = errorFor(document.content->obstacle);
    object[u"obstacle"_s] = obstacle ? QJsonValue(QLatin1StringView(obstacle->code)) : QJsonValue();
    object[u"xfa"_s] = document.content->isXfaForm;
    object[u"attachments"_s] = QJsonArray::fromStringList(document.content->attachments);
    object[u"pages"_s] = toArray<PageLayout>(document.content->pages, [](const PageLayout &page) {
        return QJsonObject{
            {u"width"_s, page.size.width()}, {u"height"_s, page.size.height()}, {u"damaged"_s, page.isDamaged}};
    });
    object[u"signatures"_s] = toArray<Signature>(document.content->signatures, &toJson);
    object[u"fields"_s] = toArray<EmptyField>(document.content->emptyFields, [](const EmptyField &field) {
        return QJsonObject{{u"name"_s, field.name},
                           {u"page"_s, field.page},
                           {u"rect"_s, toJson(field.rect)},
                           {u"rotation"_s, field.rotation}};
    });
    return object;
}

QJsonObject toJson(const SigningStatus &status)
{
    QJsonObject object{{u"state"_s, u"idle"_s},
                       {u"error"_s, QJsonValue()},
                       {u"page"_s, QJsonValue()},
                       {u"result"_s, QJsonValue()}};
    switch (status.state) {
    case SigningStatus::State::Idle:
        break;
    case SigningStatus::State::Working:
        object[u"state"_s] = u"working"_s;
        break;
    case SigningStatus::State::Failed:
        object[u"state"_s] = u"failed"_s;
        object[u"error"_s] = toCode(status.failure->problem);
        if (status.failure->page)
            object[u"page"_s] = *status.failure->page;
        break;
    case SigningStatus::State::Done:
        const Result &result = *status.result;
        object[u"state"_s] = u"done"_s;
        object[u"result"_s] = QJsonObject{
            {u"name"_s, result.name},
            {u"size"_s, result.pdf.size()},
            {u"savedTo"_s, result.savedTo.isEmpty() ? QJsonValue() : result.savedTo},
            {u"signature"_s, toJson(result.signature)}};
        break;
    }
    return object;
}

QJsonObject parseObject(const QByteArray &json)
{
    const QJsonDocument document = QJsonDocument::fromJson(json);
    if (!document.isObject())
        throw errors::badRequest;
    return document.object();
}

SigningJob readSignRequest(const QJsonObject &request, const DocumentPtr &document,
                           const QList<Certificate> &certificates)
{
    if (!request[u"document"].isDouble())
        throw errors::badRequest;
    if (request[u"document"] != document->id)
        throw errors::otherDocument;
    if (const HttpError *obstacle = errorFor(document->content->obstacle))
        throw *obstacle;

    SigningJob job;
    job.document = document;

    const QString format = readString(request[u"format"]);
    if (format != u"pkcs7" && format != u"pades")
        throw errors::badRequest;
    job.format = format == u"pades" ? SignatureFormat::Pades : SignatureFormat::Pkcs7;
    job.reason = readString(request[u"reason"]);
    job.location = readString(request[u"location"]);

    if (const QJsonValue field = request[u"field"]; !field.isNull()) {
        const QList<EmptyField> &fields = document->content->emptyFields;
        const auto wanted = std::ranges::find(fields, readString(field), &EmptyField::name);
        if (wanted == fields.end())
            throw errors::badRequest;
        job.field = *wanted;
    }
    if (const QJsonValue appearance = request[u"appearance"]; !appearance.isNull())
        job.appearance = readAppearance(appearance, *document, job.field.has_value());

    const QByteArray id = QByteArray::fromHex(readString(request[u"certificate"]).toLatin1());
    const auto certificate = std::ranges::find(certificates, id, &Certificate::id);
    if (certificate == certificates.end())
        throw errors::unknownCertificate;
    job.certificate = *certificate;
    return job;
}

} // namespace vtoken::sign
