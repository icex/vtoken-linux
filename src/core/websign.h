// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "httpclient.h"
#include "secret.h"
#include "state.h"
#include "wire.h"

#include <QTimer>

#include <chrono>
#include <optional>

namespace vtoken {

class JsonFields;

/// What a call to webSIGN gave: a value, or the reason why there is none.
template<typename T>
struct Reply {
    T value = {};
    Problem problem = Problem::None;
    int status = 0; ///< HTTP status, 0 without an answer
    QString explanation; ///< of the problem, by webSIGN and for the user; usually empty

    explicit operator bool() const { return problem == Problem::None; }
    /// Whether the user has to sign in again. 409 means that this session ended
    /// because the same user has started another one, e.g. on the website.
    bool isUnauthorized() const { return status == 401 || status == 409; }
};

/// webSIGN's protocol, one function per call; see docs/design.md. Keeps the
/// device code and the access token to itself.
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

    /// Where the servers are.
    struct Configuration {
        QUrl api;
        QUrl authorization;
    };
    void loadConfiguration(const QUrl &root, QObject *context, const Callback<Configuration> &done);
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
        // If approved, and if the access token contains them:
        QUrl root;        ///< the server to use from now on
        QString clientId; ///< for the next sign-in
    };
    /// Asks what became of the invitation. Once approved there is an access token.
    void poll(QObject *context, const Callback<Decision> &done);

    bool hasAccessToken() const { return !m_authorization.isEmpty(); }
    void dropAccessToken();
    /// Drops the token and the cookies.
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
    /// Its time is up. It is still there until dropAccessToken().
    void accessTokenExpired();

private:
    template<typename T>
    using Read = std::function<T(JsonFields &)>;
    template<typename T>
    void call(const HttpRequest &request, QObject *context, const Read<T> &read, const Callback<T> &done);

    /// What follows a call: the next one, or first the user, who takes time.
    enum class Then { NextCall, User };
    HttpRequest apiGet(Then then, const QByteArray &path, const QString &id = {}) const;
    HttpRequest apiPost(Then then, const QByteArray &path, const QJsonObject &body) const;
    Decision takeAccessToken(JsonFields &answer);

    const CoreOptions::Duration m_apiTimeout;
    HttpClient m_http;
    std::optional<Configuration> m_configuration;
    QByteArray m_account; ///< "group_id=…" or "client_id=…", as in the invitation
    Secret m_deviceCode;
    Secret m_authorization; ///< "Bearer " and the access token
    QTimer m_expiry;
};

} // namespace vtoken
