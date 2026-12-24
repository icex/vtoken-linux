// SPDX-License-Identifier: GPL-3.0-or-later
//
// The app without its user interface: signs in to webSIGN, keeps the list of
// certificates, serves the PKCS#11 module and runs one signature at a time.
//
// The interface is abstract so that windows can be developed and tested
// against a fake. createAgent() returns the real one.
#pragma once

#include "state.h"

#include <QObject>

#include <optional>

namespace vtoken {

class Agent : public QObject
{
    Q_OBJECT

public:
    using QObject::QObject;
    ~Agent() override = default;

    /// Opens the socket, loads the remembered certificates and tries to go on with
    /// the session of the last time. If there can be no socket, returns false
    /// and describes the reason, in English, for the log.
    virtual bool start(QString *error) = 0;

    virtual LoginState login() const = 0;
    virtual std::optional<CodePrompt> prompt() const = 0;

    /// Known since the last sign-in, even if that is over.
    virtual QList<Certificate> certificates() const = 0;

public Q_SLOTS:
    /// Starts the sign-in. Emits openUrlRequested() with the approval page.
    virtual void signIn() = 0;
    /// Gives up a running sign-in. A program waiting for it is told "cancelled".
    virtual void cancelSignIn() = 0;
    /// Forgets the session, the remembered account and the certificates, and
    /// emits openUrlRequested() with webSIGN's logout page.
    virtual void signOut() = 0;

    /// These ignore an id that is not the current prompt's.
    virtual void submitCode(quint64 promptId, const QString &code) = 0;
    virtual void resendCode(quint64 promptId) = 0;
    /// Refuses the request. In Phase::Failed it only dismisses the popup.
    virtual void cancelPrompt(quint64 promptId) = 0;

Q_SIGNALS:
    void loginChanged();
    /// The popup's content changed, or it appeared or went away.
    void promptChanged();
    void certificatesChanged();

    /// A program wants to sign but nobody is signed in: show the sign-in
    /// window. If mustRetry is set, the program has already been turned away
    /// and has to ask again after the sign-in (see "Firefox" in docs/design.md).
    /// isFileName is as in LoginState.
    void signInNeeded(const QString &requester, bool mustRetry, bool isFileName = false);

    void openUrlRequested(const QUrl &url);

    /// The user has signed out, but the password store still has the session. The next
    /// start of the app tries to remove it again.
    void sessionNotRemoved();

    /// A signature was delivered.
    void signatureDelivered(const QString &requester, const QString &document);
};

/// Reads its settings from vtokenrc (see docs/design.md).
Agent *createAgent(QObject *parent = nullptr);

} // namespace vtoken
