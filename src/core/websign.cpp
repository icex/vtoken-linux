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
#include <initializer_list>

namespace vtoken {

namespace {

constexpr const char *jsonType = "application/json; charset=utf-8";
constexpr const char *formType = "application/x-www-form-urlencoded";
constexpr QByteArrayView bearer = "Bearer ";

Problem problemOf(int status)
{
    if (status == 0)
        return Problem::NoConnection;
    if (status == 427)
        return Problem::UpdateRequired;
    return status / 100 == 2 ? Problem::None : Problem::ServerError;
}

/// What an answer says to the user. webSIGN's web app shows the same: whatever
/// is in "errorNotifications", and the "error" of a 403. It may also be just a
/// key for one of the web app's own texts, which would not help anybody.
QString explanationIn(const JsonFields &answer, int status)
{
    QStringList sentences;
    const auto add = [&sentences](const QString &text) {
        if (text.trimmed().contains(u' '))
            sentences.append(text);
    };
    const QJsonObject &notifications = answer.notifications();
    for (auto group = notifications.begin(); group != notifications.end(); ++group) {
        const QJsonArray texts = group->toArray();
        for (const QJsonValue &text : texts) {
            qCWarning(lcCore, "webSIGN says, %s: %s", qUtf8Printable(loggable(group.key().toUtf8())),
                      qUtf8Printable(loggable(text.toString().toUtf8())));
            if (group.key() == QLatin1StringView("errorNotifications"))
                add(text.toString());
        }
    }
    if (status == 403)
        add(answer.optional(QLatin1StringView("error")).toString());
    return displayText(sentences.join(u' '), 200);
}

/// The beginning of every reply: what the answer means before its fields are read.
template<typename T>
Reply<T> replyFor(const HttpAnswer &answer, const JsonFields &fields)
{
    return {{}, problemOf(answer.status), answer.status, explanationIn(fields, answer.status)};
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

/// Puts parts together that are secret. If the buffer had to grow, the smaller
/// ones would stay in memory.
Secret joined(std::initializer_list<QByteArrayView> parts)
{
    qsizetype size = 0;
    for (const QByteArrayView part : parts)
        size += part.size();
    QByteArray whole;
    whole.reserve(size);
    for (const QByteArrayView part : parts)
        whole.append(part);
    return Secret(std::move(whole));
}

/// The original only looks at whether the code was accepted. The error codes are
/// those that webSIGN's own web app knows.
WebSign::Verdict verdictOf(JsonFields &authorization)
{
    using Verdict = WebSign::Verdict;
    const QString errorCode = authorization.optional(QLatin1StringView("errorCode")).toString();
    if (authorization.flag(QLatin1StringView("authorizationSucceded"))) // sic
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
    : m_settings(settings)
    , m_apiTimeout(options.apiTransfer)
    , m_http(settings, options.transfer)
{
}

QUrl WebSign::root() const
{
    return m_tokenRoot.isEmpty() ? m_settings.rootUrl() : m_tokenRoot;
}

/// Sends a request. If webSIGN does not accept the access token any more but has
/// given us a refresh token, gets a new one and tries again, so that neither the
/// caller nor the user has to know.
void WebSign::send(const HttpRequest &request, QObject *context, const HttpClient::Callback &done)
{
    if (request.authorization.isEmpty() || m_refreshToken.isEmpty()) {
        m_http.send(request, context, done);
        return;
    }
    const auto body = std::make_shared<const Secret>(detached(request.body));
    m_http.send(request, context, [this, again = request, body, context, done](HttpAnswer answer) {
        if (!isUnauthorized(answer.status))
            return done(std::move(answer));
        renew(context, [this, again, body, context, done](int status) mutable {
            if (status != 200)
                return done({.status = status, .body = {}});
            again.authorization = m_authorization.bytes();
            again.body = detached(body->bytes());
            m_http.send(again, context, done);
        });
    });
}

void WebSign::refresh(QObject *context, const std::function<void(bool isAnswered)> &done)
{
    if (m_refreshToken.isEmpty())
        return done(true);
    renew(context, [done](int status) { done(status != 0); });
}

/// Exchanges the refresh token for a new access token. The status that comes back
/// is what to make of the call that needed it: 200 says to try again, 401 that
/// this is of no use, and 0 that there was no answer.
void WebSign::renew(QObject *context, const std::function<void(int status)> &done)
{
    connect(this, &WebSign::renewed, context, done, Qt::SingleShotConnection);
    if (m_renewal)
        return; // already, for another call
    m_renewal = std::make_unique<QObject>();
    useRefreshToken(true);
}

/// The hour of the new access token counts from when the refresh token was made. If
/// that is over, the answer is of no use, except for its refresh token, which is new.
void WebSign::useRefreshToken(bool mayRepeat)
{
    qCInfo(lcCore, "Using the refresh token");
    const HttpRequest request =
        tokenRequest("refresh_token&refresh_token=" + m_refreshToken.bytes().toPercentEncoding());
    m_http.send(request, m_renewal.get(), [this, mayRepeat](HttpAnswer answer) {
        JsonFields fields(answer.body);
        wipe(answer.body);
        const bool isRenewed = answer.status == 200 && takeTokens(fields).state == Decision::Approved;
        const bool hasAnother = answer.status == 200 && fields.optional(QLatin1StringView("refresh_token")).isString();
        if (!isRenewed && hasAnother && mayRepeat)
            return useRefreshToken(false);
        m_renewal.reset();
        if (isRenewed)
            Q_EMIT renewed(200);
        else
            Q_EMIT renewed(mayPass(answer.status) ? 0 : 401);
    });
}

/// Sends a request and lets `read` take the value out of the JSON answer.
/// Without `read` it only matters whether webSIGN reports an error.
template<typename T>
void WebSign::call(const HttpRequest &request, QObject *context, const Read<T> &read, const Callback<T> &done)
{
    send(request, context, [name = request.name, read, done](const HttpAnswer &answer) {
        JsonFields fields(answer.body);
        auto reply = replyFor<T>(answer, fields);
        if (reply && read) {
            reply.value = read(fields);
            if (!fields.error().isEmpty()) {
                qCWarning(lcCore, "%s: %s", qUtf8Printable(name), qUtf8Printable(fields.error()));
                reply.problem = Problem::ServerError;
            }
        } else if (reply && !fields.notifications()[u"errorNotifications"].toArray().isEmpty()) {
            reply.problem = Problem::ServerError;
        }
        done(reply);
    });
}

HttpRequest WebSign::apiGet(Then then, const QByteArray &path, const QString &id) const
{
    HttpRequest request;
    request.url = extended(m_configuration->api, path + QUrl::toPercentEncoding(id));
    request.name = QString::fromLatin1(path) + (id.isEmpty() ? QString() : QStringLiteral("…"));
    request.accept = jsonType;
    request.authorization = m_authorization.bytes();
    request.timeout = m_apiTimeout;
    request.closeConnection = then == Then::User;
    return request;
}

HttpRequest WebSign::apiPost(Then then, const QByteArray &path, const QJsonObject &body) const
{
    HttpRequest request = apiGet(then, path);
    request.method = HttpRequest::Post;
    request.contentType = jsonType;
    request.body = QJsonDocument(body).toJson(QJsonDocument::Compact);
    return request;
}

void WebSign::loadConfiguration(QObject *context, const Callback<Configuration> &done)
{
    HttpRequest request;
    request.url = extended(root(), "assets/data/appConfig.json");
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
        const QString upgrade = fields.text(QLatin1StringView("upgrade"));
        if (upgrade == QLatin1StringView("must"))
            notice.need = UpdateNotice::Need::Required;
        else if (upgrade == QLatin1StringView("can"))
            notice.need = UpdateNotice::Need::Optional;
        qCInfo(lcCore, "Need to upgrade: %s", qUtf8Printable(loggable(upgrade.toUtf8())));

        const QUrl url(fields.optional(QLatin1StringView("downloadURL")).toString(), QUrl::StrictMode);
        if (url.scheme() == QLatin1StringView("https"))
            notice.url = url;
        notice.deadline = QDateTime::fromString(
            fields.optional(QLatin1StringView("upgradeMandatoryDate")).toString(), Qt::ISODate);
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

HttpRequest WebSign::tokenRequest(const QByteArray &grant) const
{
    HttpRequest request;
    request.method = HttpRequest::Post;
    request.url = extended(m_configuration->authorization, "oauth2/token");
    request.name = QStringLiteral("oauth2/token");
    request.contentType = formType;
    request.body = "grant_type=" + grant + '&' + m_account;
    return request;
}

void WebSign::poll(QObject *context, const Callback<Decision> &done)
{
    const HttpRequest request = tokenRequest(
        "urn%3Aietf%3Aparams%3Aoauth%3Agrant-type%3Adevice_code&device_code=" + m_deviceCode.bytes());
    send(request, context, [this, done](HttpAnswer answer) {
        JsonFields fields(answer.body);
        wipe(answer.body);
        auto reply = replyFor<Decision>(answer, fields);
        if (reply) {
            reply.value = takeTokens(fields);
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

WebSign::Decision WebSign::takeTokens(JsonFields &answer)
{
    QString accessToken = answer.text(QLatin1StringView("access_token"));
    if (accessToken.isEmpty())
        return {};
    m_deviceCode = {};
    // Not every answer says it, and then it is up to webSIGN.
    const bool saysLifetime = !answer.optional(QLatin1StringView("expires_in")).isNull();
    const qint64 lifetime = saysLifetime ? answer.number(QLatin1StringView("expires_in")) : 0;
    const bool isUseless = saysLifetime && lifetime <= 0 && hasAccessToken(); // the one before may still be good
    const QString clientId = isUseless ? QString() : setAccessToken(Secret(accessToken.toUtf8()).bytes());
    wipe(accessToken);
    // If there is no new one, the old one stays valid.
    QString refreshToken = answer.optional(QLatin1StringView("refresh_token")).toString();
    if (!refreshToken.isEmpty())
        m_refreshToken = Secret(refreshToken.toUtf8());
    wipe(refreshToken);

    const QByteArray meant = saysLifetime ? QByteArray::number(lifetime) : QByteArray("an unknown number of");
    qCInfo(lcCore, "The access token is meant for %s seconds, and there is %s refresh token", meant.constData(),
           m_refreshToken.isEmpty() ? "no" : "a");
    Q_EMIT sessionChanged();
    if (isUseless)
        return {};
    return {Decision::Approved, clientId};
}

/// Returns the client id in it.
QString WebSign::setAccessToken(QByteArrayView token)
{
    m_authorization = joined({bearer, token});

    // The middle part of a JSON web token. It is only read here; judging it is
    // up to the server that made it.
    const qsizetype start = token.indexOf('.') + 1;
    const qsizetype size = std::max<qsizetype>(token.indexOf('.', start) - start, 0);
    QByteArray claims = QByteArray::fromBase64(QByteArray::fromRawData(token.data() + start, size),
                                               QByteArray::Base64UrlEncoding);
    JsonFields fields(QJsonDocument::fromJson(claims).object());
    wipe(claims);
    m_tokenRoot = fields.httpsUrl(QLatin1StringView("base_uri"));
    const QString clientId = fields.text(QLatin1StringView("issued_for"));
    if (!fields.error().isEmpty())
        qCWarning(lcCore, "The access token: %s", qUtf8Printable(fields.error()));
    if (!clientId.isEmpty())
        m_account = accountParameter(clientId);
    return clientId;
}

Secret WebSign::session() const
{
    if (!hasAccessToken())
        return {};
    return joined({QByteArrayView(m_authorization.bytes()).sliced(bearer.size()), "\n", m_refreshToken.bytes()});
}

void WebSign::setSession(const Secret &session)
{
    const QByteArrayView bytes = session.bytes();
    const qsizetype end = bytes.indexOf('\n');
    m_authorization = {};
    m_refreshToken = {};
    if (end <= 0)
        return;
    m_account = accountParameter(m_settings.clientId());
    setAccessToken(bytes.first(end));
    m_refreshToken = Secret(bytes.sliced(end + 1).toByteArray());
}

void WebSign::dropTokens()
{
    m_renewal.reset();
    m_refreshToken = {};
    m_tokenRoot.clear();
    if (!hasAccessToken())
        return;
    m_authorization = {};
    Q_EMIT sessionChanged();
}

void WebSign::forgetSession()
{
    dropTokens();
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
        const QJsonArray entries = fields.list(QLatin1StringView("certificates"));
        for (const QJsonValue &entry : entries) {
            JsonFields certificate(entry.toObject());
            certificates.append(QByteArray::fromBase64(certificate.text(QLatin1StringView("value")).toLatin1()));
            if (!certificate.error().isEmpty())
                qCWarning(lcCore, "One of the certificates: %s", qUtf8Printable(certificate.error()));
        }
        return certificates;
    };
    call(apiGet(Then::User, "api/certificates/get"), context, read, done);
}

void WebSign::createSession(QObject *context, const Callback<QString> &done)
{
    const Read<QString> read = [](JsonFields &fields) {
        return fields.text(QLatin1StringView("signingSessionId"));
    };
    call(apiPost(Then::NextCall, "api/signingsession/CreateSession", {}), context, read, done);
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
    const Read<QString> read = [](JsonFields &fields) { return fields.text(QLatin1StringView("fileId")); };
    call(apiPost(Then::NextCall, "api/file/uploadjson", body), context, read, done);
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
    call<Nothing>(apiPost(Then::NextCall, "api/paperlessfilessign/sign", body), context, {}, done);
}

void WebSign::signingParams(const QString &session, QObject *context, const Callback<SigningParams> &done)
{
    const HttpRequest request = apiGet(Then::User, "api/paperlessfilessign/signingParams/", session);
    send(request, context, [done](const HttpAnswer &answer) {
        JsonFields fields(answer.body);
        auto reply = replyFor<SigningParams>(answer, fields);
        if (reply) {
            // Whatever it says, it is no reason to give up: the user can type a
            // code all the same.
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
    call<Nothing>(apiPost(Then::User, "api/paperlessfilessign/resendAuthorizationCode", body), context, {}, done);
}

void WebSign::authorize(const QString &session, const Secret &code, QObject *context, const Callback<Verdict> &done)
{
    const QJsonObject body = {{QStringLiteral("signingSessionId"), session},
                              {QStringLiteral("authorizationCode"), QString::fromLatin1(code.bytes())}};
    // If the code is wrong, it is the user's turn again.
    call<Verdict>(apiPost(Then::User, "api/paperlessfilessign/authorize", body), context, verdictOf, done);
}

void WebSign::download(const QString &file, QObject *context, const Callback<QByteArray> &done)
{
    HttpRequest request = apiGet(Then::User, "api/file/download/", file);
    request.accept = "application/octet-stream";
    send(request, context, [done](const HttpAnswer &answer) {
        auto reply = replyFor<QByteArray>(answer, JsonFields(answer.body)); // which it is only if something is wrong
        reply.value = answer.body;
        done(reply);
    });
}

} // namespace vtoken
