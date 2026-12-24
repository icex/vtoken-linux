// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "httpclient.h"
#include "secret.h"
#include "state.h"
#include "wire.h"

#include <chrono>
#include <memory>
#include <optional>

namespace vtoken {

class JsonFields;

/// Whether an answer with this HTTP status means that the access token is not
/// accepted any more. 409 says that this session ended because the same user has
/// started another one, e.g. on the website.
constexpr bool isUnauthorized(int status)
{
    return status == 401 || status == 409;
}

/// Whether the same call may work later: there was no answer (0), or webSIGN
/// itself is in trouble.
constexpr bool mayPass(int status)
{
    return status == 0 || status / 100 == 5;
}

/// What a call to webSIGN gave: a value, or the reason why there is none.
template<typename T>
struct Reply {
    T value = {};
    Problem problem = Problem::None;
    int status = 0; ///< HTTP status, 0 without an answer
    QString explanation; ///< of the problem, by webSIGN and for the user; usually empty

    explicit operator bool() const { return problem == Problem::None; }
    /// Whether the user has to sign in again.
    bool isUnauthorized() const { return vtoken::isUnauthorized(status); }
};

/// webSIGN's protocol, one function per call; see docs/design.md. Keeps the
/// device code and the tokens to itself.
///
/// Callbacks come later, never from inside a call, and not at all once the
/// context is destroyed.
class WebSign : public QObject
{
    Q_OBJECT

public:
    template<typename T>
    using Callback = std::function<void(const Reply<T> &)>;
    struct Nothing {};

    WebSign(const Settings &settings, const CoreOptions &options);

    /// The server that the access token is for. Without one, that of the settings.
    QUrl root() const;

    /// Where the servers are.
    struct Configuration {
        QUrl api;
        QUrl authorization;
    };
    void loadConfiguration(QObject *context, const Callback<Configuration> &done);
    void setConfiguration(const Configuration &configuration) { m_configuration = configuration; }
    const std::optional<Configuration> &configuration() const { return m_configuration; }

    // Everything from here on needs a configuration.

    void checkVersion(QObject *context, const Callback<UpdateNotice> &done);

    /// An invitation to approve the sign-in on a web page.
    struct Invitation {
        QUrl page;
        QString userCode;
        std::chrono::seconds lifetime = {};
        std::optional<CoreOptions::Duration> pollInterval;
    };
    /// With a client id from an earlier sign-in webSIGN knows the account.
    void invite(const QString &clientId, QObject *context, const Callback<Invitation> &done);

    struct Decision {
        enum State { Pending, SlowDown, Approved };
        State state = Pending;
        QString clientId; ///< for the next sign-in, if approved and if the access token contains it
    };
    /// Asks what became of the invitation. Once approved there is an access token.
    void poll(QObject *context, const Callback<Decision> &done);

    bool hasAccessToken() const { return !m_authorization.isEmpty(); }
    /// What it takes to go on later without a new sign-in. Empty without an
    /// access token.
    Secret session() const;
    /// Goes back to an earlier session(). Whether webSIGN still accepts it is
    /// another question. If this is none, there is no access token afterwards.
    void setSession(const Secret &session);
    /// Gets new tokens, if webSIGN has given us a refresh token. Has to be done while
    /// the access token is good: later webSIGN gives only one that is over at once.
    /// Whatever comes of it, the best tokens that there are stay in use. `done` learns
    /// whether there was an answer.
    void refresh(QObject *context, const std::function<void(bool isAnswered)> &done);
    void dropTokens();
    /// Drops the tokens and the cookies.
    void forgetSession();

    /// The page that ends the session in the browser.
    static QUrl logoutPage(const Configuration &configuration, const QString &clientId);

    // Everything from here on needs an access token.

    void loadCertificates(QObject *context, const Callback<QList<QByteArray>> &done);
    void createSession(QObject *context, const Callback<QString> &done);
    /// Gives the id under which the signature can be downloaded later.
    void upload(const QString &session, const wire::SignRequest &request, QObject *context,
                const Callback<QString> &done);
    void sign(const QString &session, const wire::SignRequest &request, QObject *context,
              const Callback<Nothing> &done);

    struct SigningParams {
        CodePrompt::Method method = CodePrompt::Method::Unknown; ///< where the code comes from
        QString phoneNumber; ///< censored by webSIGN, for Method::Sms
    };
    void signingParams(const QString &session, QObject *context, const Callback<SigningParams> &done);
    void resendCode(const QString &session, QObject *context, const Callback<Nothing> &done);
    enum class Verdict {
        Accepted,
        WrongCode,
        NoMoreTries, ///< a wrong code too many for this session
        NotChecked,  ///< webSIGN could not tell, the code may be right
        Hopeless,    ///< refused for a reason that no code can change
    };
    void authorize(const QString &session, const Secret &code, QObject *context, const Callback<Verdict> &done);
    void download(const QString &file, QObject *context, const Callback<QByteArray> &done);

Q_SIGNALS:
    /// There are other tokens than before, or none any more.
    void sessionChanged();
    /// What renew() has led to.
    void renewed(int status);

private:
    template<typename T>
    using Read = std::function<T(JsonFields &)>;
    template<typename T>
    void call(const HttpRequest &request, QObject *context, const Read<T> &read, const Callback<T> &done);

    /// What follows a call: the next one, or first the user, who takes time.
    enum class Then { NextCall, User };
    HttpRequest apiGet(Then then, const QByteArray &path, const QString &id = {}) const;
    HttpRequest apiPost(Then then, const QByteArray &path, const QJsonObject &body) const;
    HttpRequest tokenRequest(const QByteArray &grant) const;

    void send(const HttpRequest &request, QObject *context, const HttpClient::Callback &done);
    void renew(QObject *context, const std::function<void(int status)> &done);
    Decision takeTokens(JsonFields &answer);
    QString setAccessToken(QByteArrayView token);

    const Settings &m_settings;
    const CoreOptions::Duration m_apiTimeout;
    HttpClient m_http;
    std::optional<Configuration> m_configuration;
    QByteArray m_account; ///< "group_id=…" or "client_id=…", as in the invitation
    Secret m_deviceCode;
    Secret m_authorization; ///< "Bearer " and the access token
    Secret m_refreshToken;  ///< for a new access token; webSIGN may not have given one
    QUrl m_tokenRoot;       ///< from the access token
    std::unique_ptr<QObject> m_renewal; ///< while it is under way
};

} // namespace vtoken
