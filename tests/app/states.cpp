// SPDX-License-Identifier: GPL-3.0-or-later
#include "states.h"

#include "aboutwindow.h"
#include "browsersdialog.h"
#include "codewindow.h"
#include "fakeinstallation.h"
#include "loginwindow.h"

#include <QLineEdit>

using namespace vtoken;

namespace {

using LoginPhase = LoginState::Phase;
using CodePhase = CodePrompt::Phase;
using Method = CodePrompt::Method;

UiState login(const char *name, const std::function<void(LoginState &)> &describe,
              const QByteArray &setupStatus = someConnected())
{
    return {QStringLiteral("login-") + QLatin1StringView(name), setupStatus, [describe](FakeAgent &agent, SetupTool &setup) {
                LoginState state;
                describe(state);
                if (state.phase == LoginPhase::SignedIn)
                    agent.setCertificates({exampleCertificate()});
                agent.setLogin(state);
                return std::make_shared<LoginWindow>(agent, setup);
            }};
}

UiState code(const char *name, CodePhase phase, const std::function<void(CodePrompt &)> &describe = {},
             const QString &typed = {})
{
    return {QStringLiteral("code-") + QLatin1StringView(name), someConnected(),
            [phase, describe, typed](FakeAgent &agent, SetupTool &) {
                CodePrompt prompt = examplePrompt(phase);
                if (describe)
                    describe(prompt);
                agent.setPrompt(prompt);
                auto window = std::make_shared<CodeWindow>(agent);
                window->findChild<QLineEdit *>(QStringLiteral("codeField"))->setText(typed);
                return window;
            }};
}

UiState failure(const char *name, Problem problem)
{
    return code(name, CodePhase::Failed, [problem](CodePrompt &prompt) {
        prompt.problem = problem;
        prompt.attemptsLeft = 0;
    });
}

UiState browsers(const char *name, const QByteArray &setupStatus)
{
    return {QStringLiteral("browsers-") + QLatin1StringView(name), setupStatus,
            [](FakeAgent &, SetupTool &setup) { return std::make_shared<BrowsersDialog>(setup); }};
}

void requireUpdate(LoginState &state)
{
    state.update.need = UpdateNotice::Need::Required;
}

void offerUpdate(LoginState &state)
{
    state.update.need = UpdateNotice::Need::Optional;
    state.update.deadline = QDateTime::currentDateTimeUtc().addMonths(2);
}

void fail(LoginState &state, Problem problem)
{
    state.phase = LoginPhase::Failed;
    state.problem = problem;
}

/// As long as the core lets it be.
QString longExplanation()
{
    return QStringLiteral("Serviciul de semnare nu este disponibil pentru contul dumneavoastră, deoarece abonamentul nu "
                          "mai conține semnături. Pentru prelungire contactați administratorul contului sau serviciul…");
}

void waitForApproval(LoginState &state)
{
    state.phase = LoginPhase::WaitingForApproval;
    state.userCode = QStringLiteral("4821-0937-5516");
    state.expiresAt = QDateTime::currentDateTimeUtc().addSecs(581);
}

void sendByEmail(CodePrompt &prompt)
{
    prompt.method = Method::Email;
    prompt.codeExpiresAt = QDateTime::currentDateTimeUtc().addSecs(272);
    prompt.canResend = true;
}

void sendBySms(CodePrompt &prompt)
{
    sendByEmail(prompt);
    prompt.method = Method::Sms;
    prompt.destination = QStringLiteral("07xx xxx x12");
}

void useFirefox(CodePrompt &prompt)
{
    prompt.requester = QStringLiteral("Firefox");
    prompt.requesterIcon = QStringLiteral("firefox");
    prompt.requesterStandsStill = true;
}

void signDocument(CodePrompt &prompt)
{
    prompt.requester = QStringLiteral("vTOKEN");
    prompt.requesterIcon = QStringLiteral("vtoken");
    prompt.requesterIsBrowser = false;
    prompt.document = QStringLiteral("Contract de prestări servicii nr. 217.pdf");
}

} // namespace

const QList<UiState> &uiStates()
{
    static const QString code6 = QStringLiteral("482913");
    static const QList<UiState> states{
        login("idle", [](LoginState &) {}),
        login("no-browser", [](LoginState &) {}, nothingConnected()),
        {QStringLiteral("login-remembered"), someConnected(),
         [](FakeAgent &agent, SetupTool &setup) {
             agent.setCertificates({exampleCertificate()});
             return std::make_shared<LoginWindow>(agent, setup);
         }},
        login("connecting", [](LoginState &state) { state.phase = LoginPhase::Connecting; }),
        login("approve", waitForApproval),
        login("loading", [](LoginState &state) { state.phase = LoginPhase::LoadingCertificates; }),
        login("signed-in", [](LoginState &state) { state.phase = LoginPhase::SignedIn; }),
        login("failed", [](LoginState &state) { fail(state, Problem::SignInFailed); }),
        login("failed-certificate", [](LoginState &state) { fail(state, Problem::NoCertificate); }),
        login("failed-explained",
              [](LoginState &state) {
                  fail(state, Problem::ServerError);
                  state.explanation = longExplanation();
              }),
        login("requested", [](LoginState &state) { state.requester = QStringLiteral("Brave"); }),
        login("requested-failed",
              [](LoginState &state) {
                  fail(state, Problem::NoConnection);
                  state.requester = QStringLiteral("Brave");
              }),
        {QStringLiteral("login-must-retry"), someConnected(),
         [](FakeAgent &agent, SetupTool &setup) {
             auto window = std::make_shared<LoginWindow>(agent, setup);
             window->setTurnedAway(QStringLiteral("Firefox"));
             return window;
         }},
        login("update-required", requireUpdate),
        login("update-optional", offerUpdate),

        code("preparing", CodePhase::Preparing),
        code("authenticator", CodePhase::EnterCode),
        code("typed", CodePhase::EnterCode, {}, code6),
        code("too-short", CodePhase::EnterCode, {}, QStringLiteral("482")),
        code("email", CodePhase::EnterCode, sendByEmail),
        code("sms", CodePhase::EnterCode, sendBySms),
        code("no-otp", CodePhase::EnterCode, [](CodePrompt &prompt) { prompt.method = Method::None; }),
        code("unknown", CodePhase::EnterCode, [](CodePrompt &prompt) { prompt.method = Method::Unknown; }),
        code("wrong", CodePhase::EnterCode,
             [](CodePrompt &prompt) {
                 prompt.problem = Problem::WrongCode;
                 prompt.attemptsLeft = 2;
             }),
        code("used", CodePhase::EnterCode, [](CodePrompt &prompt) { prompt.problem = Problem::CodeAlreadyUsed; }),
        code("not-checked", CodePhase::EnterCode,
             [](CodePrompt &prompt) {
                 prompt.problem = Problem::ServerError;
                 prompt.attemptsLeft = 2;
             }),
        code("not-checked-explained", CodePhase::EnterCode,
             [](CodePrompt &prompt) {
                 sendBySms(prompt);
                 prompt.problem = Problem::ServerError;
                 prompt.explanation = longExplanation();
             }),
        code("resend-failed", CodePhase::EnterCode,
             [](CodePrompt &prompt) {
                 sendBySms(prompt);
                 prompt.problem = Problem::ResendFailed;
             }),
        code("checking", CodePhase::Checking, {}, code6),
        code("document", CodePhase::EnterCode, signDocument),
        code("queue", CodePhase::EnterCode, [](CodePrompt &prompt) { prompt.waiting = 2; }),
        code("firefox-preparing", CodePhase::Preparing, useFirefox),
        code("firefox", CodePhase::EnterCode, useFirefox),
        code("firefox-email", CodePhase::EnterCode,
             [](CodePrompt &prompt) {
                 useFirefox(prompt);
                 sendByEmail(prompt);
             }),
        code("waiting", CodePhase::EnterCode,
             [](CodePrompt &prompt) { prompt.startedAt = QDateTime::currentDateTimeUtc().addSecs(-40); }),
        code("late", CodePhase::EnterCode,
             [](CodePrompt &prompt) { prompt.startedAt = QDateTime::currentDateTimeUtc().addSecs(-200); }),
        failure("failed-connection", Problem::NoConnection),
        failure("failed-sign-in", Problem::SignInFailed),
        failure("failed-certificate", Problem::NoCertificate),
        failure("failed-update", Problem::UpdateRequired),
        failure("failed-server", Problem::ServerError),
        code("failed-explained", CodePhase::Failed,
             [](CodePrompt &prompt) {
                 prompt.problem = Problem::ServerError;
                 prompt.explanation = longExplanation();
             }),
        failure("failed-wrong-code", Problem::WrongCode),
        failure("failed-mismatch", Problem::CertificateMismatch),
        failure("failed-timeout", Problem::TimedOut),

        browsers("none", nothingConnected()),
        browsers("some", someConnected()),
        browsers("partly", partlyConnected()),
        browsers("no-module", nothingConnected().replace("\"moduleExists\": true", "\"moduleExists\": false")),
        browsers("problem", "this is not JSON"),
        {QStringLiteral("about"), someConnected(),
         [](FakeAgent &, SetupTool &) {
             return std::make_shared<AboutWindow>(QStringLiteral("/home/ion/.local/state/vtoken/vtoken.log"));
         }},
    };
    return states;
}
