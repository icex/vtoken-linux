// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "coreoptions.h"
#include "ratelimit.h"
#include "requester.h"
#include "secret.h"
#include "signaturejob.h"
#include "state.h"
#include "wire.h"

#include <QDeadlineTimer>
#include <QHash>
#include <QObject>
#include <QTimer>

#include <memory>
#include <optional>

namespace vtoken {

class Caller;
class Wallet;

/// The programs that want a signature. While somebody is signed in, the first
/// one is served and has the popup; otherwise all of them wait for a sign-in.
class SigningQueue : public QObject
{
    Q_OBJECT

public:
    SigningQueue(WebSign &webSign, const Wallet &wallet, const CoreOptions &options);
    /// Tells everybody who still waits that the app quits.
    ~SigningQueue() override;

    /// Whether a program asks again and again and gets no signature, so that nobody should
    /// listen to it for now. To be called once for each request, before anything else
    /// happens with it.
    bool asksTooOften(const Caller &caller);
    /// Answers the caller, now or later, unless it hangs up first.
    void add(Caller *caller, const wire::SignRequest &content);

    std::optional<CodePrompt> prompt() const;
    /// The program for which the user should sign in. Without a name if there is none.
    Requester waitingForSignIn() const;

    // These ignore an id that is not the current prompt's.
    void submitCode(quint64 promptId, const QString &code);
    void resendCode(quint64 promptId);
    void cancelPrompt(quint64 promptId);

    /// There may be a session in a moment, without the user having to sign in, so
    /// from now on nobody is told to. beginSession() or endSession() comes next.
    void awaitSession();
    /// There is an access token now.
    void beginSession();
    /// It is not valid any more, or there is none after all. The program being
    /// served has to wait for the next sign-in like the others, but that only once.
    void endSession();
    /// The user does not want to sign in, so nobody has to wait for it.
    void refuseSignIn();
    /// The user has signed out: there is nothing left to sign with.
    void clear();

Q_SIGNALS:
    void promptChanged();
    void waitingForSignInChanged();
    void signInNeeded(const QString &requester, bool mustRetry, bool isFileName); ///< see Agent
    void delivered(const QString &requester, const QString &document);
    void updateRequired();
    /// The access token is of no more use. The receiver has to call endSession().
    void unauthorized();

private:
    struct Request {
        quint64 number; ///< for the log
        Caller *caller;
        wire::SignRequest content;
        Requester requester;
        QString program; ///< see Caller
        QDateTime arrivedAt;
        bool wasInterrupted = false; ///< by the end of a session
    };

    void serveNext();
    void startJob(const Request &request, const Token::Entry &key);
    void deliver(const QByteArray &signature);
    void giveUp();
    void waitForSignIn(const Request &request);
    void drop(Caller *caller);
    void refuseProgram(const Request &request);

    void answer(const Request &request, vtk_status status, const char *reason, const QByteArray &payload = {});
    template<typename Condition>
    void answerIf(Condition condition, vtk_status status, const char *reason);
    void answerAll(vtk_status status, const char *reason);

    bool isServing() const { return m_job && !m_job->isOver(); }
    bool isCurrent(quint64 promptId) const { return m_job && m_job->prompt().id == promptId; }

    WebSign &m_webSign;
    const Wallet &m_wallet;
    const CoreOptions m_options;

    enum class Session { None, Awaited, Open };
    Session m_session = Session::None;
    QList<Request> m_requests;
    bool m_sessionWorked = false;     ///< webSIGN has accepted its access token for a signature
    bool m_lastSessionFailed = false; ///< and has refused that of the one before without ever accepting it
    QTimer m_signInPatience;
    QHash<QString, QDeadlineTimer> m_refused; ///< browsers that the user does not want to hear from
    RateLimit m_rateLimit;
    Secret m_usedCode; ///< accepted last
    /// For the first request. After a failure it stays, without a request,
    /// until the user has seen it or somebody else needs the popup.
    std::unique_ptr<SignatureJob> m_job;
    quint64 m_lastNumber = 0;
    quint64 m_lastPromptId = 0;
};

} // namespace vtoken
