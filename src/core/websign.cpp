// SPDX-License-Identifier: GPL-3.0-or-later
#include "websign.h"

#include "displaytext.h"
#include "jsonfields.h"
#include "log.h"
#include "settings.h"
#include "signdata.h"

#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>

namespace vtoken {

namespace {

constexpr const char *jsonType = "application/json; charset=utf-8";
constexpr const char *formType = "application/x-www-form-urlencoded";

Problem problemOf(int status)
{
    if (status == 0)
        return Problem::NoConnection;
    if (status == 427)
        return Problem::UpdateRequired;
    return status / 100 == 2 ? Problem::None : Problem::ServerError;
}

/// Adds to a base address, which may or may not end in a slash.
QUrl extended(const QUrl &base, const QByteArray &pathAndQuery)
{
    QByteArray address = base.toEncoded();
    if (address.endsWith('/'))
        address.chop(1);
    return QUrl::fromEncoded(address + '/' + pathAndQuery);
}

/// Tells webSIGN who signs in: the account we remember, or somebody who uses
/// this kind of app.
QByteArray accountParameter(const QString &clientId)
{
    if (clientId.isEmpty())
        return "group_id=FC8CBC92-38FC-439D-A3B2-E063E1F82181";
    return "client_id=" + QUrl::toPercentEncoding(clientId);
}

/// Within what a QTimer can do.
std::chrono::seconds duration(qint64 seconds)
{
    return std::chrono::seconds(std::clamp<qint64>(seconds, 0, 20 * 24 * 3600));
}

CodePrompt::Method methodOf(JsonFields &signingParams)
{
    using Method = CodePrompt::Method;
    const QString mechanism = signingParams.text(QLatin1StringView("authorizationMechanism"));
    static const std::pair<QLatin1StringView, Method> methods[] = {
        {QLatin1StringView("TOTP"), Method::Authenticator},
        {QLatin1StringView("OTP over email"), Method::Email},
        {QLatin1StringView("OTP over SMS"), Method::Sms},
        {QLatin1StringView("No OTP"), Method::None},
    };
    for (const auto &[name, method] : methods) {
        if (mechanism.compare(name, Qt::CaseInsensitive) == 0)
            return method;
    }
    qCWarning(lcCore, "Unknown authorizationMechanism: %s",
              qUtf8Printable(mechanism.isEmpty() ? signingParams.error() : loggable(mechanism.toUtf8())));
    return Method::Unknown;
}

/// The original only looks at whether the code was accepted. The error codes are
/// those that webSIGN's own web app knows.
WebSign::Verdict verdictOf(JsonFields &authorization)
{
    using Verdict = WebSign::Verdict;
    const QString errorCode = authorization.optional(QLatin1StringView("response.errorCode")).toString();
    if (authorization.flag(QLatin1StringView("response.authorizationSucceded"))) // sic
        return Verdict::Accepted;
    static const std::pair<QLatin1StringView, Verdict> verdicts[] = {
        {QLatin1StringView("authorization_failed"), Verdict::WrongCode},
        {QLatin1StringView("max_invalid_codes"), Verdict::NoMoreTries},
        {QLatin1StringView("service_unavailable"), Verdict::NotChecked},
        {QLatin1StringView("generic_error"), Verdict::NotChecked},
        {QLatin1StringView("invalid_files"), Verdict::Hopeless},
    };
    for (const auto &[name, verdict] : verdicts) {
        if (errorCode == name) {
            qCInfo(lcCore, "The code was not accepted: %s", name.data());
            return verdict;
        }
    }
    qCWarning(lcCore, "The code was not accepted, unknown reason: %s", qUtf8Printable(loggable(errorCode.toUtf8())));
    return Verdict::WrongCode;
}

} // namespace

WebSign::WebSign(const Settings &settings, const CoreOptions &options)
    : m_http(settings, options.transfer)
{
    m_expiry.setSingleShot(true);
    connect(&m_expiry, &QTimer::timeout, this, &WebSign::accessTokenExpired);
}

/// Sends a request and lets `read` take the value out of the JSON answer.
/// Without `read` the answer does not matter, only that it is not an error.
template<typename T>
void WebSign::call(const HttpRequest &request, QObject *context, const Read<T> &read, const Callback<T> &done)
{
    m_http.send(request, context, [name = request.name, read, done](const HttpAnswer &answer) {
        Reply<T> reply = {{}, problemOf(answer.status), answer.status};
        if (reply && read) {
            JsonFields fields(answer.body);
            reply.value = read(fields);
            if (!fields.error().isEmpty()) {
                qCWarning(lcCore, "%s: %s", qUtf8Printable(name), qUtf8Printable(fields.error()));
                reply.problem = Problem::ServerError;
            }
        }
        done(reply);
    });
}

HttpRequest WebSign::apiGet(const QByteArray &path, const QString &id) const
{
    HttpRequest request;
    request.url = extended(m_configuration->api, path + QUrl::toPercentEncoding(id));
    request.name = QString::fromLatin1(path) + (id.isEmpty() ? QString() : QStringLiteral("…"));
    request.accept = jsonType;
    request.authorization = m_authorization.bytes();
    return request;
}

HttpRequest WebSign::apiPost(const QByteArray &path, const QJsonObject &body) const
{
    HttpRequest request = apiGet(path);
    request.method = HttpRequest::Post;
    request.contentType = jsonType;
    request.body = QJsonDocument(body).toJson(QJsonDocument::Compact);
    return request;
}

void WebSign::loadConfiguration(const QUrl &root, QObject *context, const Callback<Configuration> &done)
{
    HttpRequest request;
    request.url = extended(root, "assets/data/appConfig.json");
    request.name = QStringLiteral("assets/data/appConfig.json");
    const Read<Configuration> read = [](JsonFields &fields) {
        const Configuration configuration = {fields.httpsUrl(QLatin1StringView("apiUrl")),
                                             fields.httpsUrl(QLatin1StringView("authorizationServerUrl"))};
        qCInfo(lcCore, "API at %s, sign-in at %s", qUtf8Printable(loggableAddress(configuration.api)),
               qUtf8Printable(loggableAddress(configuration.authorization)));
        return configuration;
    };
    call(request, context, read, done);
}

void WebSign::checkVersion(QObject *context, const Callback<UpdateNotice> &done)
{
    HttpRequest request;
    request.url = extended(m_configuration->api, "api/vToken/CheckVersion");
    request.name = QStringLiteral("api/vToken/CheckVersion");
    const Read<UpdateNotice> read = [](JsonFields &fields) {
        UpdateNotice notice;
        const QString upgrade = fields.text(QLatin1StringView("response.upgrade"));
        if (upgrade == QLatin1StringView("must"))
            notice.need = UpdateNotice::Need::Required;
        else if (upgrade == QLatin1StringView("can"))
            notice.need = UpdateNotice::Need::Optional;
        qCInfo(lcCore, "Need to upgrade: %s", qUtf8Printable(loggable(upgrade.toUtf8())));

        const QUrl url(fields.optional(QLatin1StringView("response.downloadURL")).toString(), QUrl::StrictMode);
        if (url.scheme() == QLatin1StringView("https"))
            notice.url = url;
        notice.deadline = QDateTime::fromString(
            fields.optional(QLatin1StringView("response.upgradeMandatoryDate")).toString(), Qt::ISODate);
        return notice;
    };
    call(request, context, read, done);
}

void WebSign::invite(const QString &clientId, QObject *context, const Callback<Invitation> &done)
{
    m_account = accountParameter(clientId);
    HttpRequest request;
    request.method = HttpRequest::Post;
    request.url = extended(m_configuration->authorization,
                           "oauth2/device?" + m_account + "&applicationName=paperLESS%20vTOKEN");
    request.name = QStringLiteral("oauth2/device");
    request.contentType = formType; // Qt insists on a type even if the body is empty
    const Read<Invitation> read = [this](JsonFields &fields) {
        m_deviceCode = Secret(fields.text(QLatin1StringView("device_code")).toUtf8().toPercentEncoding());
        const QLatin1StringView complete("verification_uri_complete");
        const bool isComplete = fields.optional(complete).isString();
        Invitation invitation;
        invitation.page = fields.httpsUrl(isComplete ? complete : QLatin1StringView("verification_uri"));
        invitation.userCode = displayText(fields.text(QLatin1StringView("user_code")));
        invitation.lifetime = duration(fields.number(QLatin1StringView("expires_in")));
        if (const int interval = fields.optional(QLatin1StringView("interval")).toInt(); interval > 0)
            invitation.pollInterval = duration(interval);
        return invitation;
    };
    call(request, context, read, done);
}

void WebSign::poll(QObject *context, const Callback<Decision> &done)
{
    HttpRequest request;
    request.method = HttpRequest::Post;
    request.url = extended(m_configuration->authorization, "oauth2/token");
    request.name = QStringLiteral("oauth2/token");
    request.contentType = formType;
    request.body = "grant_type=urn%3Aietf%3Aparams%3Aoauth%3Agrant-type%3Adevice_code&device_code="
        + m_deviceCode.bytes() + '&' + m_account;
    m_http.send(request, context, [this, done](HttpAnswer answer) {
        Reply<Decision> reply = {{}, problemOf(answer.status), answer.status};
        JsonFields fields(answer.body);
        wipe(answer.body);
        if (reply) {
            reply.value = takeAccessToken(fields);
            if (!hasAccessToken()) {
                qCWarning(lcCore, "oauth2/token: %s", qUtf8Printable(fields.error()));
                reply.problem = Problem::ServerError;
            }
        } else if (answer.status == 400) {
            // This is how OAuth says "not yet" as well as "no".
            const QString error = fields.optional(QLatin1StringView("error")).toString();
            const bool slowDown = error == QLatin1StringView("slow_down");
            const bool pending = slowDown || error == QLatin1StringView("authorization_pending");
            reply.value.state = slowDown ? Decision::SlowDown : Decision::Pending;
            reply.problem = pending ? Problem::None : Problem::SignInFailed;
        }
        done(reply);
    });
}

WebSign::Decision WebSign::takeAccessToken(JsonFields &answer)
{
    QString token = answer.text(QLatin1StringView("access_token"));
    if (token.isEmpty())
        return {};
    m_deviceCode = {};
    m_authorization = Secret("Bearer " + token.toUtf8());

    // The middle part of a JSON web token. It is only read here; judging it is
    // up to the server that made it.
    QByteArray claims = QByteArray::fromBase64(token.section(u'.', 1, 1).toLatin1(), QByteArray::Base64UrlEncoding);
    JsonFields fields(QJsonDocument::fromJson(claims).object());
    wipe(claims);
    wipe(token);
    const Decision decision = {Decision::Approved, fields.httpsUrl(QLatin1StringView("base_uri")),
                               fields.text(QLatin1StringView("issued_for"))};
    if (!fields.error().isEmpty())
        qCWarning(lcCore, "The access token: %s", qUtf8Printable(fields.error()));

    if (const qint64 lifetime = answer.number(QLatin1StringView("expires_in")); lifetime > 0) {
        qCInfo(lcCore, "The access token is valid for %lld seconds", lifetime);
        m_expiry.start(duration(lifetime));
    } else {
        // It must have been valid when it was made, so this cannot be meant.
        qCWarning(lcCore, "The access token gets used until webSIGN refuses it. Its lifetime is %lld seconds. %s",
                  lifetime, qUtf8Printable(answer.error()));
    }
    return decision;
}

void WebSign::dropAccessToken()
{
    m_expiry.stop();
    m_authorization = {};
}

void WebSign::forgetSession()
{
    dropAccessToken();
    m_deviceCode = {};
    m_http.forgetCookies();
}

QUrl WebSign::logoutPage(const Configuration &configuration, const QString &clientId)
{
    return extended(configuration.authorization,
                    "account/forcelogout?" + accountParameter(clientId) + "&disableLoginRedirect=True");
}

void WebSign::loadCertificates(QObject *context, const Callback<QList<QByteArray>> &done)
{
    const Read<QList<QByteArray>> read = [](JsonFields &fields) {
        QList<QByteArray> certificates;
        const QJsonArray entries = fields.list(QLatin1StringView("response.certificates"));
        for (const QJsonValue &entry : entries) {
            JsonFields certificate(entry.toObject());
            certificates.append(QByteArray::fromBase64(certificate.text(QLatin1StringView("value")).toLatin1()));
            if (!certificate.error().isEmpty())
                qCWarning(lcCore, "One of the certificates: %s", qUtf8Printable(certificate.error()));
        }
        return certificates;
    };
    call(apiGet("api/certificates/get"), context, read, done);
}

void WebSign::createSession(QObject *context, const Callback<QString> &done)
{
    const Read<QString> read = [](JsonFields &fields) {
        return fields.text(QLatin1StringView("response.signingSessionId"));
    };
    call(apiPost("api/signingsession/CreateSession", {}), context, read, done);
}

void WebSign::upload(const QString &session, const wire::SignRequest &request, QObject *context,
                     const Callback<QString> &done)
{
    const QString name = request.mechanism == VTK_MECH_RSA_PSS ? QStringLiteral("data.hash.pkcs1")
                                                               : QStringLiteral("data.digestinfo.pkcs1");
    const QJsonObject file = {{QStringLiteral("name"), name},
                              {QStringLiteral("content"), QString::fromLatin1(request.data.toBase64())}};
    const QJsonObject body = {{QStringLiteral("signingSessionId"), session},
                              {QStringLiteral("files"), QJsonArray{file}}};
    const Read<QString> read = [](JsonFields &fields) { return fields.text(QLatin1StringView("response.fileId")); };
    call(apiPost("api/file/uploadjson", body), context, read, done);
}

void WebSign::sign(const QString &session, const wire::SignRequest &request, QObject *context,
                   const Callback<Nothing> &done)
{
    QJsonObject body = {{QStringLiteral("signingSessionId"), session}};
    if (request.mechanism == VTK_MECH_RSA_PSS) {
        const QString hash = hashName(request);
        body.insert(QStringLiteral("pssparams"),
                    QJsonObject{{QStringLiteral("hashalgorithm"), hash},
                                {QStringLiteral("maskalgorithm"), QStringLiteral("mgf1") + hash},
                                {QStringLiteral("saltlength"), QString::number(request.saltLength)}});
    }
    call<Nothing>(apiPost("api/paperlessfilessign/sign", body), context, {}, done);
}

void WebSign::signingParams(const QString &session, QObject *context, const Callback<SigningParams> &done)
{
    m_http.send(apiGet("api/paperlessfilessign/signingParams/", session), context, [done](const HttpAnswer &answer) {
        Reply<SigningParams> reply = {{}, problemOf(answer.status), answer.status};
        if (reply) {
            // Whatever it says, it is no reason to give up: the user can type a
            // code all the same. Not inside "response", unlike everything else.
            JsonFields fields(answer.body);
            reply.value.method = methodOf(fields);
            if (reply.value.method == CodePrompt::Method::Sms) {
                const QJsonValue number = fields.optional(QLatin1StringView("censoredPhoneNumber"));
                reply.value.phoneNumber = displayText(number.toString());
            }
        }
        done(reply);
    });
}

void WebSign::resendCode(const QString &session, QObject *context, const Callback<Nothing> &done)
{
    const QJsonObject body = {{QStringLiteral("signingSessionId"), session}};
    call<Nothing>(apiPost("api/paperlessfilessign/resendAuthorizationCode", body), context, {}, done);
}

void WebSign::authorize(const QString &session, const Secret &code, QObject *context, const Callback<Verdict> &done)
{
    const QJsonObject body = {{QStringLiteral("signingSessionId"), session},
                              {QStringLiteral("authorizationCode"), QString::fromLatin1(code.bytes())}};
    call<Verdict>(apiPost("api/paperlessfilessign/authorize", body), context, verdictOf, done);
}

void WebSign::download(const QString &file, QObject *context, const Callback<QByteArray> &done)
{
    HttpRequest request = apiGet("api/file/download/", file);
    request.accept = "application/octet-stream";
    m_http.send(request, context, [done](const HttpAnswer &answer) {
        done({answer.body, problemOf(answer.status), answer.status});
    });
}

} // namespace vtoken
