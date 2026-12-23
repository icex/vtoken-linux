// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "coreoptions.h"
#include "state.h"
#include "token.h"
#include "websign.h"
#include "wire.h"

#include <QDeadlineTimer>
#include <QObject>
#include <QTimer>

#include <memory>

namespace vtoken {

/// Gets one signature from webSIGN and keeps the popup up to date that goes
/// with it: from "Preparing", over the code, which can take several tries, to
/// the checked signature. Can be deleted at any time.
class SignatureJob : public QObject
{
    Q_OBJECT

public:
    /// `prompt` says who asks for what; the rest of it is filled in here.
    /// `usedCode` is the code accepted last, in whichever job that was.
    SignatureJob(const CodePrompt &prompt, const wire::SignRequest &request, const Token &token, WebSign &webSign,
                 Secret &usedCode, const CoreOptions &options);

    const CodePrompt &prompt() const { return m_prompt; }
    bool isOver() const { return m_prompt.phase == CodePrompt::Phase::Failed; }

    void start();
    void submitCode(const QString &typed);
    void resendCode();
    /// Emits failed().
    void fail(Problem problem, const QString &explanation = {});

Q_SIGNALS:
    void promptChanged();

    // A job does nothing more after one of these, so it can be deleted from
    // the slot.

    void succeeded(const QByteArray &signature);
    /// The prompt says why, which makes it worth keeping for a while.
    void failed();
    /// webSIGN no longer accepts the access token.
    void unauthorized();

private:
    void openSession();
    void upload();
    void sign();
    void askForCode();
    void enterCode(Problem problem, const QString &explanation = {});
    void judge(const Reply<WebSign::Verdict> &reply);
    void judgeError(const Reply<WebSign::Verdict> &reply, bool sessionWasFresh);
    void refuseCode(Problem problem, const QString &explanation = {});
    void download();
    void check(const Reply<QByteArray> &signature);

    void restartClock();
    void setPhase(CodePrompt::Phase phase, Problem problem = Problem::None, const QString &explanation = {});
    template<typename T>
    bool isFinal(const Reply<T> &reply);
    template<typename T>
    bool isGood(const Reply<T> &reply);

    /// webSIGN's session, and the context of everything that is under way in it.
    struct Session : QObject {
        QString id;
        QString file; ///< where the signature will be
        bool isFresh = true; ///< no code was tried in it yet
    };

    CodePrompt m_prompt;
    const wire::SignRequest m_request;
    const Token m_token;
    WebSign &m_webSign;
    Secret &m_usedCode;
    const CoreOptions m_options;

    std::unique_ptr<Session> m_session;
    Secret m_code; ///< while webSIGN checks it
    QDeadlineTimer m_codeDeadline;
    QTimer m_patience; ///< runs until the deadline, but not while webSIGN checks a code
};

} // namespace vtoken
