// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "agent.h"

#include <QStringList>

/// An agent without webSIGN: tests set what it says and read what it was told.
class FakeAgent : public vtoken::Agent
{
    Q_OBJECT

public:
    using Agent::Agent;

    bool start(QString *error) override;
    vtoken::LoginState login() const override { return m_login; }
    std::optional<vtoken::CodePrompt> prompt() const override { return m_prompt; }
    QList<vtoken::Certificate> certificates() const override { return m_certificates; }

    void setLogin(const vtoken::LoginState &login);
    void setPrompt(const std::optional<vtoken::CodePrompt> &prompt);
    void setCertificates(const QList<vtoken::Certificate> &certificates);

    /// Makes start() fail with this message, unless it is empty.
    void failToStart(const QString &reason) { m_startError = reason; }

    /// What the interface has asked for since the last call, such as
    /// "submitCode 1 123456".
    QStringList takeCalls();

public Q_SLOTS:
    void signIn() override;
    void cancelSignIn() override;
    void signOut() override;
    void submitCode(quint64 promptId, const QString &code) override;
    void resendCode(quint64 promptId) override;
    /// Like the real agent, takes the prompt away.
    void cancelPrompt(quint64 promptId) override;

private:
    QString m_startError;
    vtoken::LoginState m_login;
    std::optional<vtoken::CodePrompt> m_prompt;
    QList<vtoken::Certificate> m_certificates;
    QStringList m_calls;
};

/// "POPESCU ION", valid for another two years.
vtoken::Certificate exampleCertificate();
/// A login with Brave that waits for a code from the authenticator app.
vtoken::CodePrompt examplePrompt(vtoken::CodePrompt::Phase phase = vtoken::CodePrompt::Phase::EnterCode);
