// SPDX-License-Identifier: GPL-3.0-or-later
#include "testapp.h"

#include "sandbox.h"

#include <QCryptographicHash>

namespace vtoken {

CoreOptions TestApp::quickOptions()
{
    CoreOptions options;
    options.pollInterval = std::chrono::milliseconds(50);
    return options;
}

TestApp::TestApp(const CoreOptions &options)
    : m_agent(std::make_unique<CoreAgent>(options))
{
    connect(m_agent.get(), &Agent::loginChanged, this, [this] { logins.append(m_agent->login()); });
    connect(m_agent.get(), &Agent::promptChanged, this, [this] {
        if (const auto prompt = m_agent->prompt())
            prompts.append(*prompt);
    });
    connect(m_agent.get(), &Agent::openUrlRequested, this, [this](const QUrl &url) { openedUrls.append(url); });
    connect(m_agent.get(), &Agent::signInNeeded, this,
            [this](const QString &requester, bool mustRetry) { signInCalls.append({requester, mustRetry}); });
    connect(m_agent.get(), &Agent::signatureDelivered, this,
            [this](const QString &requester, const QString &document) { deliveries.append({requester, document}); });
}

bool TestApp::signIn(MockServer &server)
{
    server.configure({{QStringLiteral("auto_approve"), true},
                      {QStringLiteral("send_interval"), false},
                      {QStringLiteral("poll_interval"), 0}});
    m_agent->signIn();
    return waitFor([this] { return loginPhase() == LoginState::Phase::SignedIn; });
}

bool TestApp::asksForCode() const
{
    return m_agent->prompt() && m_agent->prompt()->phase == CodePrompt::Phase::EnterCode;
}

ModuleClient::SignRequest pkcs1Request(const QByteArray &keyId, const QByteArray &document)
{
    ModuleClient::SignRequest request;
    request.keyId = keyId;
    request.data = QByteArray::fromHex("3031300d060960864801650304020105000420")
        + QCryptographicHash::hash("something", QCryptographicHash::Sha256);
    request.document = document;
    return request;
}

ModuleClient::SignRequest pssRequest(const QByteArray &keyId)
{
    ModuleClient::SignRequest request;
    request.keyId = keyId;
    request.mechanism = VTK_MECH_RSA_PSS;
    request.hash = VTK_HASH_SHA256;
    request.mgfHash = VTK_HASH_SHA256;
    request.saltLength = 32;
    request.data = QCryptographicHash::hash("something", QCryptographicHash::Sha256);
    return request;
}

} // namespace vtoken
