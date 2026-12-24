// SPDX-License-Identifier: GPL-3.0-or-later
//
// vtoken-headless: the real core of the app in a terminal, so that the module,
// vtoken-sign and browsers can be tested without windows. Settings come from
// vtokenrc, as in the app.
//
// For everything that happens it prints one JSON object on a line of its own:
//
//   {"event":"ready","socket":PATH}
//   {"event":"certificates","certificates":[{"id":HEX,"label":TEXT},…]}
//   {"event":"login","phase":PHASE,"problem":PROBLEM,"requester":PROGRAM}
//   {"event":"sign-in-needed","requester":PROGRAM,"mustRetry":BOOL}
//   {"event":"open-url","url":URL}            not with --approve
//   {"event":"prompt","id":N,"phase":PHASE,"problem":PROBLEM,"method":METHOD,"attemptsLeft":N,
//    "waiting":N,"requester":PROGRAM,"document":TEXT,"certificate":LABEL}
//   {"event":"prompt-closed","id":N}
//   {"event":"delivered","requester":PROGRAM,"document":TEXT}
//
// PHASE, PROBLEM and METHOD are called as in src/core/state.h. Codes are never
// printed. The log goes to the usual file, and warnings to stderr as well. SIGTERM
// and SIGINT end it like Exit in the app's menu.
#include "coreagent.h"
#include "log.h"
#include "paths.h"
#include "problemname.h"
#include "sessionstore.h"
#include "startup.h"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSocketNotifier>
#include <QSslConfiguration>
#include <QTimer>

#include <chrono>
#include <csignal>
#include <cstdio>
#include <sys/signalfd.h>
#include <utility>

using namespace vtoken;

namespace {

QLatin1StringView name(Problem problem)
{
    return QLatin1StringView(problemName(problem));
}

QLatin1StringView name(LoginState::Phase phase)
{
    switch (phase) {
    case LoginState::Phase::Idle:
        return QLatin1StringView("Idle");
    case LoginState::Phase::Connecting:
        return QLatin1StringView("Connecting");
    case LoginState::Phase::WaitingForApproval:
        return QLatin1StringView("WaitingForApproval");
    case LoginState::Phase::LoadingCertificates:
        return QLatin1StringView("LoadingCertificates");
    case LoginState::Phase::SignedIn:
        return QLatin1StringView("SignedIn");
    case LoginState::Phase::Failed:
        return QLatin1StringView("Failed");
    }
    Q_UNREACHABLE_RETURN({});
}

QLatin1StringView name(CodePrompt::Phase phase)
{
    switch (phase) {
    case CodePrompt::Phase::Preparing:
        return QLatin1StringView("Preparing");
    case CodePrompt::Phase::EnterCode:
        return QLatin1StringView("EnterCode");
    case CodePrompt::Phase::Checking:
        return QLatin1StringView("Checking");
    case CodePrompt::Phase::Failed:
        return QLatin1StringView("Failed");
    }
    Q_UNREACHABLE_RETURN({});
}

QLatin1StringView name(CodePrompt::Method method)
{
    switch (method) {
    case CodePrompt::Method::Authenticator:
        return QLatin1StringView("Authenticator");
    case CodePrompt::Method::Email:
        return QLatin1StringView("Email");
    case CodePrompt::Method::Sms:
        return QLatin1StringView("Sms");
    case CodePrompt::Method::None:
        return QLatin1StringView("None");
    case CodePrompt::Method::Unknown:
        return QLatin1StringView("Unknown");
    }
    Q_UNREACHABLE_RETURN({});
}

void print(const char *event, QJsonObject content)
{
    content.insert(QStringLiteral("event"), QLatin1StringView(event));
    puts(QJsonDocument(content).toJson(QJsonDocument::Compact).constData());
    fflush(stdout);
}

/// What the user would do.
struct Answers {
    QUrl approval; ///< approves sign-ins with a POST to it
    QStringList codes;
    bool refuse = false;
    std::chrono::milliseconds delay = {};
};

/// Sits in front of the agent like the app's windows.
class Terminal : public QObject
{
public:
    Terminal(CoreAgent &agent, const Answers &answers) : m_agent(agent), m_answers(answers)
    {
        connect(&agent, &Agent::certificatesChanged, this, &Terminal::printCertificates);
        connect(&agent, &Agent::loginChanged, this, &Terminal::followLogin);
        connect(&agent, &Agent::promptChanged, this, &Terminal::followPrompt);
        connect(&agent, &Agent::signInNeeded, this, [this](const QString &requester, bool mustRetry) {
            print("sign-in-needed",
                  {{QStringLiteral("requester"), requester}, {QStringLiteral("mustRetry"), mustRetry}});
            m_agent.signIn();
        });
        connect(&agent, &Agent::openUrlRequested, this, [this](const QUrl &url) {
            if (m_answers.approval.isEmpty())
                print("open-url", {{QStringLiteral("url"), url.toString(QUrl::FullyEncoded)}});
            else
                approve();
        });
        connect(&agent, &Agent::signatureDelivered, this, [](const QString &requester, const QString &document) {
            print("delivered", {{QStringLiteral("requester"), requester}, {QStringLiteral("document"), document}});
        });
    }

private:
    void printCertificates()
    {
        QJsonArray list;
        const QList<Certificate> certificates = m_agent.certificates();
        for (const Certificate &certificate : certificates) {
            list.append(QJsonObject{{QStringLiteral("id"), QString::fromLatin1(certificate.id.toHex())},
                                    {QStringLiteral("label"), certificate.label}});
        }
        print("certificates", {{QStringLiteral("certificates"), list}});
    }

    void followLogin()
    {
        const LoginState state = m_agent.login();
        const QJsonObject shown = {{QStringLiteral("phase"), name(state.phase)},
                                   {QStringLiteral("problem"), name(state.problem)},
                                   {QStringLiteral("requester"), state.requester}};
        if (shown == m_shownLogin)
            return;
        m_shownLogin = shown;
        print("login", shown);
        // There is nobody who could try again.
        if (state.phase == LoginState::Phase::Failed && !state.requester.isEmpty())
            m_agent.cancelSignIn();
    }

    void followPrompt()
    {
        const std::optional<CodePrompt> prompt = m_agent.prompt();
        QJsonObject shown;
        if (prompt) {
            shown = {{QStringLiteral("id"), qint64(prompt->id)},
                     {QStringLiteral("phase"), name(prompt->phase)},
                     {QStringLiteral("problem"), name(prompt->problem)},
                     {QStringLiteral("method"), name(prompt->method)},
                     {QStringLiteral("attemptsLeft"), prompt->attemptsLeft},
                     {QStringLiteral("waiting"), prompt->waiting},
                     {QStringLiteral("requester"), prompt->requester},
                     {QStringLiteral("document"), prompt->document},
                     {QStringLiteral("certificate"), prompt->certificate}};
        }
        if (shown == m_shownPrompt)
            return;
        const QJsonObject before = std::exchange(m_shownPrompt, shown);
        const QJsonValue idBefore = before.value(QLatin1StringView("id"));
        if (!before.isEmpty() && idBefore != shown.value(QLatin1StringView("id")))
            print("prompt-closed", {{QStringLiteral("id"), idBefore}});
        if (!prompt)
            return;
        print("prompt", shown);
        const QLatin1StringView phase("phase");
        const bool canBeAnswered = prompt->phase == CodePrompt::Phase::EnterCode
            && (idBefore != shown.value(QLatin1StringView("id")) || before.value(phase) != shown.value(phase));
        if (canBeAnswered)
            QTimer::singleShot(m_answers.delay, this, [this, id = prompt->id] { answer(id); });
    }

    void answer(quint64 promptId)
    {
        if (m_answers.refuse) {
            m_agent.cancelPrompt(promptId);
        } else if (!m_answers.codes.isEmpty()) {
            m_agent.submitCode(promptId, m_answers.codes.first());
            if (m_answers.codes.size() > 1)
                m_answers.codes.removeFirst();
        }
    }

    void approve()
    {
        QNetworkRequest request(m_answers.approval);
        QSslConfiguration tls = QSslConfiguration::defaultConfiguration();
        tls.addCaCertificates(Settings().caFile());
        request.setSslConfiguration(tls);
        request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        QNetworkReply *reply = m_network.post(request, QByteArray());
        connect(reply, &QNetworkReply::finished, this, [reply] {
            if (reply->error() != QNetworkReply::NoError)
                qCWarning(lcCore) << "The approval failed:" << reply->errorString();
            reply->deleteLater();
        });
    }

    CoreAgent &m_agent;
    Answers m_answers;
    QNetworkAccessManager m_network;
    QJsonObject m_shownLogin;
    QJsonObject m_shownPrompt;
};

/// The user's own password store is none of a test's business, so the session ends
/// with this program.
class NoStore : public SessionStore
{
public:
    bool isEmpty() const override { return true; }
    void load(QObject *, const std::function<void(const Secret &)> &) override {}
    void save(const Secret &) override {}
    void remove(const std::function<void()> &) override {}
};

/// Ends the application, instead of the process, at SIGTERM and SIGINT.
void quitOnSignals(QObject *parent)
{
    sigset_t signals;
    sigemptyset(&signals);
    sigaddset(&signals, SIGTERM);
    sigaddset(&signals, SIGINT);
    sigprocmask(SIG_BLOCK, &signals, nullptr);
    auto *notifier = new QSocketNotifier(signalfd(-1, &signals, SFD_CLOEXEC), QSocketNotifier::Read, parent);
    QObject::connect(notifier, &QSocketNotifier::activated, parent, [] { QCoreApplication::quit(); });
}

} // namespace

int main(int argc, char *argv[])
{
    prepareProcess();
    QCoreApplication app(argc, argv);
    quitOnSignals(&app);

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("The core of vTOKEN without windows, for tests."));
    parser.addHelpOption();
    const QCommandLineOption signIn(QStringLiteral("sign-in"), QStringLiteral("Sign in at once."));
    const QCommandLineOption approve(QStringLiteral("approve"),
                                     QStringLiteral("Approve sign-ins with a POST to this address."),
                                     QStringLiteral("url"));
    const QCommandLineOption code(QStringLiteral("code"),
                                  QStringLiteral("Answer the next prompt with it. The last one stays."),
                                  QStringLiteral("code"));
    const QCommandLineOption refuse(QStringLiteral("refuse"), QStringLiteral("Refuse every prompt."));
    const QCommandLineOption delay(QStringLiteral("delay"), QStringLiteral("Wait before answering a prompt."),
                                   QStringLiteral("ms"), QStringLiteral("0"));
    parser.addOptions({signIn, approve, code, refuse, delay});
    parser.process(app);

    Answers answers;
    answers.approval = QUrl(parser.value(approve));
    answers.codes = parser.values(code);
    answers.refuse = parser.isSet(refuse);
    answers.delay = std::chrono::milliseconds(parser.value(delay).toInt());

    CoreOptions options;
    options.refuseUsedCode = false; // the same code answers every prompt
    CoreAgent agent(std::make_unique<NoStore>(), options);
    const Terminal terminal(agent, answers);
    QString error;
    if (!agent.start(&error)) {
        fprintf(stderr, "vtoken-headless: %s\n", qUtf8Printable(error));
        return 1;
    }
    print("ready", {{QStringLiteral("socket"), paths::socketPath()}});
    if (parser.isSet(signIn))
        agent.signIn();
    return QCoreApplication::exec();
}
