// SPDX-License-Identifier: GPL-3.0-or-later
#include "fakeagent.h"

#include <utility>

using namespace vtoken;

bool FakeAgent::start(QString *error)
{
    *error = m_startError;
    return m_startError.isEmpty();
}

void FakeAgent::setLogin(const LoginState &login)
{
    m_login = login;
    Q_EMIT loginChanged();
}

void FakeAgent::setPrompt(const std::optional<CodePrompt> &prompt)
{
    m_prompt = prompt;
    Q_EMIT promptChanged();
}

void FakeAgent::setCertificates(const QList<Certificate> &certificates)
{
    m_certificates = certificates;
    Q_EMIT certificatesChanged();
}

QStringList FakeAgent::takeCalls()
{
    return std::exchange(m_calls, {});
}

void FakeAgent::signIn()
{
    m_calls << QStringLiteral("signIn");
}

void FakeAgent::cancelSignIn()
{
    m_calls << QStringLiteral("cancelSignIn");
}

void FakeAgent::signOut()
{
    m_calls << QStringLiteral("signOut");
}

void FakeAgent::submitCode(quint64 promptId, const QString &code)
{
    m_calls << QStringLiteral("submitCode %1 %2").arg(promptId).arg(code);
}

void FakeAgent::resendCode(quint64 promptId)
{
    m_calls << QStringLiteral("resendCode %1").arg(promptId);
}

void FakeAgent::cancelPrompt(quint64 promptId)
{
    m_calls << QStringLiteral("cancelPrompt %1").arg(promptId);
    if (m_prompt && m_prompt->id == promptId)
        setPrompt(std::nullopt);
}

Certificate exampleCertificate()
{
    Certificate certificate;
    certificate.id = QByteArray(32, '\x17');
    certificate.label = QStringLiteral("POPESCU ION");
    certificate.subjectName = QStringLiteral("POPESCU ION");
    certificate.issuerName = QStringLiteral("certSIGN Qualified CA");
    certificate.notBefore = QDateTime::currentDateTimeUtc().addYears(-1);
    certificate.notAfter = QDateTime::currentDateTimeUtc().addYears(2);
    return certificate;
}

CodePrompt examplePrompt(CodePrompt::Phase phase)
{
    CodePrompt prompt;
    prompt.id = 1;
    prompt.phase = phase;
    prompt.method = phase == CodePrompt::Phase::Preparing ? CodePrompt::Method::Unknown
                                                          : CodePrompt::Method::Authenticator;
    prompt.attemptsLeft = 3;
    prompt.requester = QStringLiteral("Brave");
    prompt.requesterIcon = QStringLiteral("brave-desktop");
    prompt.requesterIsBrowser = true;
    prompt.certificate = QStringLiteral("POPESCU ION");
    prompt.startedAt = QDateTime::currentDateTimeUtc();
    return prompt;
}
