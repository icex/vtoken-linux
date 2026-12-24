// SPDX-License-Identifier: GPL-3.0-or-later
//
// Several programs at once, programs that wait for a sign-in, programs that
// hang up, and users who say no.
#include "otherprogram.h"
#include "sandbox.h"
#include "testapp.h"

#include <QDir>
#include <QFile>
#include <QProcess>
#include <QSignalSpy>

#include <memory>
#include <utility>
#include <vector>

using namespace vtoken;
using namespace Qt::StringLiterals;
using Phase = CodePrompt::Phase;

class QueueTest : public QObject
{
    Q_OBJECT

private:
    MockServer m_server;
    std::unique_ptr<TestApp> m_app;
    QByteArray m_key;

    /// With certificates from an earlier sign-in, but without a session.
    void startApp(const CoreOptions &options = TestApp::quickOptions(), FakeKeychain *keychain = nullptr)
    {
        m_app.reset();
        const QByteArray certificate = Sandbox::read(m_server.pki("user.der")).toBase64();
        Sandbox::write(Sandbox::data() + u"/vtoken/certificates.json"_s,
                       R"({"certificates":[")" + certificate + R"("]})");
        m_app = std::make_unique<TestApp>(options, keychain);
        QString error;
        QVERIFY2(m_app->agent().start(&error), qPrintable(error));
        QCOMPARE(m_app->agent().certificates().size(), 1);
    }

    void startAndSignIn(const CoreOptions &options = TestApp::quickOptions(), FakeKeychain *keychain = nullptr)
    {
        startApp(options, keychain);
        QVERIFY(m_app->signIn(m_server));
    }

    ModuleClient::SignRequest request(const char *document = "") const { return pkcs1Request(m_key, document); }

    bool isWaitedForASignIn() const { return !m_app->agent().login().requester.isEmpty(); }

    static QString snapFolder() { return QDir::homePath() + u"/snap"_s; }
    /// As if there were browsers from Snap on this computer. For before the start of the app.
    static void useSnap()
    {
        QVERIFY(QDir().mkdir(snapFolder()));
        for (const auto &name : {u"brave"_s, u"firefox"_s})
            Sandbox::connectSnap(name);
    }
    /// A program that a browser from Snap has started. It finds the app through the socket of that browser.
    std::unique_ptr<Program> programInSnap(const char *snap, const QString &name) const
    {
        const QByteArray runtime = qgetenv("XDG_RUNTIME_DIR");
        qputenv("XDG_RUNTIME_DIR", runtime + "/snap." + snap);
        auto program = std::make_unique<Program>(name, ModuleClient::frame(request("contract.pdf")));
        qputenv("XDG_RUNTIME_DIR", runtime);
        return program;
    }

private Q_SLOTS:
    void init()
    {
        Sandbox::clear();
        Sandbox::writeSettings(m_server.root(), m_server.caFile());
        m_server.command("reset");
        m_server.configure({{u"reuse_code"_s, true}, {u"mechanism"_s, u"No OTP"_s}});
        m_key = m_server.keyId("user");
    }

    void cleanup()
    {
        m_app.reset();
        QDir().rmdir(snapFolder());
        QCOMPARE(m_server.violations(), QStringList());
    }

    // --- order -------------------------------------------------------------

    void oneAfterTheOther()
    {
        startAndSignIn();
        const QStringList names = {u"first"_s, u"second"_s, u"third"_s};
        std::vector<std::unique_ptr<Program>> programs;
        for (int i = 0; i < 3; ++i) {
            programs.push_back(std::make_unique<Program>(names.at(i), ModuleClient::frame(request())));
            QTRY_VERIFY(m_app->agent().prompt() && m_app->prompt().waiting == i);
        }
        for (int i = 0; i < 3; ++i) {
            QTRY_VERIFY(m_app->asksForCode() && m_app->prompt().requester == names.at(i));
            QCOMPARE(m_app->prompt().waiting, 2 - i);
            QCOMPARE(programs.at(size_t(i))->status(), -1);
            m_app->enter("123456");
            QTRY_COMPARE(programs.at(size_t(i))->status(), int(VTK_OK));
        }
        QVERIFY(!m_app->agent().prompt());
        QCOMPARE(m_server.count("signatures"), 3);
    }

    void tooMany()
    {
        startAndSignIn();
        std::vector<std::unique_ptr<ModuleClient>> clients;
        for (int i = 0; i < 9; ++i)
            clients.push_back(std::make_unique<ModuleClient>(request()));
        QTRY_COMPARE(m_app->prompt().waiting, 8);
        ModuleClient oneMore(request());
        QTRY_COMPARE(oneMore.status(), int(VTK_ERR_BUSY));
        QCOMPARE(m_app->prompt().waiting, 8);

        // When one leaves there is room again.
        clients.pop_back();
        QTRY_COMPARE(m_app->prompt().waiting, 7);
        ModuleClient another(request());
        QTRY_COMPARE(m_app->prompt().waiting, 8);
        QCOMPARE(another.status(), -1);
    }

    void failedPromptGivesWayToTheNext()
    {
        startAndSignIn();
        m_server.configure({{u"fail_once"_s, QJsonObject{{u"sign"_s, 500}}}});
        Program first(u"first"_s, ModuleClient::frame(request()));
        QTRY_COMPARE(first.status(), int(VTK_ERR_FAILED));
        QCOMPARE(m_app->prompt().phase, Phase::Failed);
        QCOMPARE(m_app->prompt().requester, u"first"_s);

        Program second(u"second"_s, ModuleClient::frame(request()));
        QTRY_VERIFY(m_app->asksForCode());
        QCOMPARE(m_app->prompt().requester, u"second"_s);
    }

    void failureDoesNotStopTheOthers()
    {
        startAndSignIn();
        m_server.configure({{u"fail_once"_s, QJsonObject{{u"CreateSession"_s, 500}}}});
        ModuleClient first(request());
        ModuleClient second(request());
        QTRY_COMPARE(first.status(), int(VTK_ERR_FAILED));
        QTRY_VERIFY(m_app->asksForCode());
        m_app->enter("123456");
        QTRY_COMPARE(second.status(), int(VTK_OK));
    }

    // --- hanging up ----------------------------------------------------------

    void hangingUp_data()
    {
        QTest::addColumn<QString>("slowCall");
        QTest::addColumn<QByteArray>("begun"); // what the server has counted by then
        QTest::addColumn<Phase>("phase");
        QTest::newRow("preparing") << u"uploadjson"_s << QByteArray("uploadjson") << Phase::Preparing;
        QTest::newRow("entering the code") << QString() << QByteArray("sign") << Phase::EnterCode;
        QTest::newRow("checking the code") << u"authorize"_s << QByteArray("authorize") << Phase::Checking;
        QTest::newRow("downloading") << u"download"_s << QByteArray("signatures") << Phase::Checking;
    }
    void hangingUp()
    {
        QFETCH(const QString, slowCall);
        QFETCH(const QByteArray, begun);
        QFETCH(const Phase, phase);
        startAndSignIn();
        m_server.configure({{u"delay_ms"_s, QJsonObject{{slowCall, 300}}}});
        ModuleClient client(request());
        ModuleClient next(request());
        if (phase == Phase::Checking) {
            QTRY_VERIFY(m_app->asksForCode());
            m_app->enter("123456");
        }
        QTRY_VERIFY(m_app->prompt().phase == phase && m_server.count(begun) > 0);
        const quint64 id = m_app->prompt().id;
        client.hangUp();
        QTRY_COMPARE(m_app->prompt().id, id + 1);
        QVERIFY(m_app->deliveries.isEmpty());
        QTRY_VERIFY(m_app->asksForCode());
        m_app->enter("123456");
        QTRY_COMPARE(next.status(), int(VTK_OK));
    }

    void hangingUpInTheQueue()
    {
        startAndSignIn();
        ModuleClient first(request());
        ModuleClient second(request());
        ModuleClient third(request());
        QTRY_VERIFY(m_app->asksForCode() && m_app->prompt().waiting == 2);
        second.hangUp();
        QTRY_COMPARE(m_app->prompt().waiting, 1);
        for (ModuleClient *client : {&first, &third}) {
            QTRY_VERIFY(m_app->asksForCode());
            QCOMPARE(client->status(), -1);
            m_app->enter("123456");
            QTRY_COMPARE(client->status(), int(VTK_OK));
        }
    }

    void hangingUpWhileWaitingForASignIn()
    {
        startApp();
        ModuleClient client(request());
        QTRY_COMPARE(m_app->agent().login().requester, QCoreApplication::applicationName());
        m_app->logins.clear();
        client.hangUp();
        QTRY_VERIFY(m_app->agent().login().requester.isEmpty());
        QTRY_VERIFY(!m_app->logins.isEmpty()); // the window hears about it
        QVERIFY(m_app->signIn(m_server));
        QTest::qWait(100);
        QVERIFY(!m_app->agent().prompt());
    }

    void hangingUpAfterTheFailure()
    {
        startAndSignIn();
        m_server.configure({{u"fail"_s, QJsonObject{{u"sign"_s, 500}}}});
        ModuleClient client(request());
        QTRY_COMPARE(client.status(), int(VTK_ERR_FAILED));
        client.hangUp();
        QTest::qWait(50);
        QCOMPARE(m_app->prompt().phase, Phase::Failed); // the user has not seen it yet
    }

    // --- refusing --------------------------------------------------------------

    void refusal()
    {
        startAndSignIn();
        ModuleClient client(request());
        ModuleClient queued(request());
        QTRY_COMPARE(m_app->prompt().waiting, 1);
        Program other(u"brave"_s, ModuleClient::frame(request()));
        QTRY_COMPARE(m_app->prompt().waiting, 2);
        m_app->agent().cancelPrompt(m_app->prompt().id);
        QTRY_COMPARE(client.status(), int(VTK_ERR_CANCELLED));
        QTRY_COMPARE(queued.status(), int(VTK_ERR_CANCELLED));

        // Another program is another matter.
        QCOMPARE(m_app->prompt().requester, u"Brave"_s);
        QTRY_VERIFY(m_app->asksForCode());
        m_app->enter("123456");
        QTRY_COMPARE(other.status(), int(VTK_OK));
    }

    void browserThatTriesAgainByItself()
    {
        CoreOptions options = TestApp::quickOptions();
        options.refusalEcho = std::chrono::milliseconds(1500);
        startAndSignIn(options);
        Program brave(u"brave"_s, ModuleClient::frame(request()));
        QTRY_VERIFY(m_app->asksForCode());
        m_app->agent().cancelPrompt(m_app->prompt().id);
        QTRY_COMPARE(brave.status(), int(VTK_ERR_CANCELLED));

        // The user does not notice.
        m_app->prompts.clear();
        brave.ask(ModuleClient::frame(request()));
        QTRY_COMPARE(brave.status(), int(VTK_ERR_CANCELLED));
        QVERIFY(m_app->prompts.isEmpty());

        QTest::qWait(1500);
        brave.ask(ModuleClient::frame(request()));
        QTRY_VERIFY(m_app->asksForCode());
        QCOMPARE(brave.status(), -1);
    }

    /// "Refuse" is meant for the program, so it does not get around that with a new process.
    void refusalOfAllProcesses()
    {
        CoreOptions options = TestApp::quickOptions();
        options.refusalEcho = std::chrono::milliseconds(1500);
        startAndSignIn(options);
        const QByteArray sign = ModuleClient::frame(request());
        Program brave(u"brave"_s, sign);
        QTRY_VERIFY(m_app->agent().prompt());
        Program queued(brave, sign);
        QTRY_COMPARE(m_app->prompt().waiting, 1);
        m_app->agent().cancelPrompt(m_app->prompt().id);
        QTRY_COMPARE(brave.status(), int(VTK_ERR_CANCELLED));
        QTRY_COMPARE(queued.status(), int(VTK_ERR_CANCELLED));

        Program again(brave, sign);
        QTRY_COMPARE(again.status(), int(VTK_ERR_CANCELLED));
        QVERIFY(!m_app->agent().prompt());
    }

    /// Nor with another file, which a browser from Snap can have as many of as it likes.
    void refusalOfASnap()
    {
        CoreOptions options = TestApp::quickOptions();
        options.refusalEcho = std::chrono::milliseconds(1500);
        useSnap();
        startAndSignIn(options);
        const auto first = programInSnap("firefox", u"firefox"_s);
        QTRY_VERIFY(m_app->agent().prompt());
        const auto second = programInSnap("firefox", u"okular"_s);
        QTRY_COMPARE(m_app->prompt().waiting, 1);
        const auto other = programInSnap("brave", u"brave"_s);
        QTRY_COMPARE(m_app->prompt().waiting, 2);
        m_app->agent().cancelPrompt(m_app->prompt().id);
        QTRY_COMPARE(first->status(), int(VTK_ERR_CANCELLED));
        QTRY_COMPARE(second->status(), int(VTK_ERR_CANCELLED));
        QCOMPARE(m_app->prompt().requester, u"Brave"_s); // which is another browser

        const auto third = programInSnap("firefox", u"some-signer"_s);
        QTRY_COMPARE(third->status(), int(VTK_ERR_CANCELLED));
        QCOMPARE(m_app->prompt().waiting, 0);
        QCOMPARE(other->status(), -1);
    }

    /// Only the user makes the signing page ask again, by pressing its button.
    void signingPageMayAskAgainAtOnce()
    {
        startApp();
        const QByteArray sign = ModuleClient::frame(request("contract.pdf"));
        Program signingPage(u"vtoken-sign"_s, sign);
        QTRY_COMPARE(m_app->signInCalls.size(), 1);
        m_app->agent().cancelSignIn();
        QTRY_COMPARE(signingPage.status(), int(VTK_ERR_CANCELLED));
        signingPage.ask(sign);
        QTRY_COMPARE(m_app->signInCalls.size(), 2);

        QVERIFY(m_app->signIn(m_server));
        QTRY_VERIFY(m_app->asksForCode());
        QCOMPARE(m_app->prompt().requesterStandsStill, false);
        m_app->agent().cancelPrompt(m_app->prompt().id);
        QTRY_COMPARE(signingPage.status(), int(VTK_ERR_CANCELLED));
        signingPage.ask(sign);
        QTRY_VERIFY(m_app->asksForCode());
        QCOMPARE(signingPage.status(), -1);
    }

    void refusalInEveryPhase_data()
    {
        QTest::addColumn<QString>("slowCall");
        QTest::addColumn<Phase>("phase");
        QTest::newRow("preparing") << u"CreateSession"_s << Phase::Preparing;
        QTest::newRow("entering the code") << QString() << Phase::EnterCode;
        QTest::newRow("checking the code") << u"authorize"_s << Phase::Checking;
    }
    void refusalInEveryPhase()
    {
        QFETCH(const QString, slowCall);
        QFETCH(const Phase, phase);
        startAndSignIn();
        m_server.configure({{u"delay_ms"_s, QJsonObject{{slowCall, 300}}}});
        // From inside the signal, as an impatient user interface might.
        connect(&m_app->agent(), &Agent::promptChanged, this, [this, phase] {
            if (m_app->asksForCode() && phase == Phase::Checking)
                m_app->enter("123456");
            if (m_app->agent().prompt() && m_app->prompt().phase == phase)
                m_app->agent().cancelPrompt(m_app->prompt().id);
        });
        ModuleClient client(request());
        QTRY_COMPARE(client.status(), int(VTK_ERR_CANCELLED));
        QVERIFY(!m_app->agent().prompt());
        QTest::qWait(400); // nothing comes back
        QVERIFY(!m_app->agent().prompt());
        QVERIFY(m_app->deliveries.isEmpty());
    }

    void nameOfAFile_data()
    {
        QTest::addColumn<bool>("isFileName");
        QTest::newRow("okular") << false;
        QTest::newRow("some-signer") << true;
    }
    /// Wherever the user sees the name of a program, it has to be clear whether we know it.
    void nameOfAFile()
    {
        QFETCH(const bool, isFileName);
        startApp();
        const QSignalSpy calls(&m_app->agent(), &Agent::signInNeeded);
        const Program program(QString::fromUtf8(QTest::currentDataTag()), ModuleClient::frame(request()));
        QTRY_COMPARE(calls.size(), 1);
        QCOMPARE(calls.first().at(2).toBool(), isFileName);
        QCOMPARE(m_app->agent().login().requesterIsFileName, isFileName);
        QVERIFY(m_app->signIn(m_server));
        QTRY_VERIFY(m_app->asksForCode());
        QCOMPARE(m_app->prompt().requesterIsFileName, isFileName);
    }

    // --- asking too often ----------------------------------------------------------

    /// For each request webSIGN may send a code, and the popup comes to the front.
    void tooOften_data()
    {
        QTest::addColumn<bool>("isRefused");
        QTest::newRow("the user refuses") << true;
        QTest::newRow("the program hangs up") << false;
    }
    void tooOften()
    {
        QFETCH(const bool, isRefused);
        CoreOptions options = TestApp::quickOptions();
        options.rateLimit = 3;
        options.ratePeriod = std::chrono::milliseconds(2000);
        startAndSignIn(options);
        for (int i = 0; i < 3; ++i) {
            ModuleClient client(request());
            QTRY_VERIFY(m_app->asksForCode());
            if (isRefused)
                m_app->agent().cancelPrompt(m_app->prompt().id);
            else
                client.hangUp();
            QTRY_VERIFY(!m_app->agent().prompt());
        }
        m_app->prompts.clear();
        ModuleClient oneMore(request());
        QTRY_COMPARE(oneMore.status(), int(VTK_ERR_BUSY));
        QVERIFY(m_app->prompts.isEmpty());
        QCOMPARE(m_server.count("CreateSession"), 3);

        // Another program is another matter.
        Program other(u"okular"_s, ModuleClient::frame(request()));
        QTRY_VERIFY(m_app->asksForCode());
        QCOMPARE(m_app->prompt().requester, u"Okular"_s);

        // After a while it may try again.
        QTest::qWait(2000);
        ModuleClient later(request());
        QTRY_COMPARE(m_app->prompt().waiting, 1);
    }

    /// Each call for a sign-in brings the window to the front, for which KWin runs a script,
    /// and shows a notification.
    void tooOftenWithoutASession()
    {
        useSnap();
        startApp();
        const QStringList files = {u"brave"_s, u"vtoken-sign"_s, u"some-signer"_s};
        for (int i = 0; i < 30; ++i) {
            const auto program = programInSnap("brave", files.at(i % 3));
            QTRY_VERIFY(program->status() == VTK_ERR_BUSY || isWaitedForASignIn());
            program->hangUp();
            QTRY_VERIFY(!isWaitedForASignIn());
        }
        QCOMPARE(m_app->signInCalls.size(), 12);
    }

    /// The password store has a session, but webSIGN cannot be reached. Each request is a reason to try again.
    void tooOftenWithoutAConnection()
    {
        FakeKeychain keychain;
        startAndSignIn(TestApp::quickOptions(), &keychain);
        m_server.configure({{u"fail"_s, QJsonObject{{u"appConfig"_s, 503}}}});
        startApp(TestApp::quickOptions(), &keychain);
        QTRY_VERIFY(m_app->logins.size() >= 2 && m_app->loginPhase() == LoginState::Phase::Idle);
        const int before = m_server.count("appConfig.json");
        for (int i = 0; i < 20; ++i) {
            ModuleClient client(request());
            QTRY_VERIFY(client.isOver() || isWaitedForASignIn());
            client.hangUp();
            QTRY_VERIFY(!isWaitedForASignIn());
        }
        QCOMPARE(m_server.count("appConfig.json"), before + 12);
    }

    /// Firefox tries ten times more by itself. That must not count once the user has signed in.
    void whatWasBeforeTheSignInDoesNotCount()
    {
        CoreOptions options = TestApp::quickOptions();
        options.refusalEcho = {};
        startApp(options);
        const QByteArray sign = ModuleClient::frame(request());
        Program firefox(u"firefox"_s, sign);
        for (int i = 0; i < 10; ++i) {
            QTRY_COMPARE(firefox.status(), int(VTK_ERR_LOGIN_REQUIRED));
            firefox.ask(sign);
        }
        QTRY_COMPARE(firefox.status(), int(VTK_ERR_LOGIN_REQUIRED));
        QVERIFY(m_app->signIn(m_server));
        for (int i = 0; i < 5; ++i) {
            firefox.ask(sign);
            QTRY_VERIFY(m_app->asksForCode());
            m_app->agent().cancelPrompt(m_app->prompt().id);
            QTRY_COMPARE(firefox.status(), int(VTK_ERR_CANCELLED));
        }
    }

    /// A browser opens several connections for one login, and Okular asks twice for one document.
    void whatIsSignedDoesNotCount()
    {
        startAndSignIn();
        for (int login = 0; login < 5; ++login) {
            std::vector<std::unique_ptr<ModuleClient>> connections;
            for (int i = 0; i < 6; ++i)
                connections.push_back(std::make_unique<ModuleClient>(request()));
            for (const auto &connection : connections) {
                QTRY_VERIFY(m_app->asksForCode());
                m_app->enter("123456");
                QTRY_COMPARE(connection->status(), int(VTK_OK));
            }
        }
    }

    // --- without a session -------------------------------------------------------

    void waitingForASignIn()
    {
        startApp();
        Program brave(u"brave"_s, ModuleClient::frame(request()));
        const QList<std::pair<QString, bool>> expected = {{u"Brave"_s, false}};
        QTRY_COMPARE(m_app->signInCalls, expected);
        QCOMPARE(m_app->agent().login().requester, u"Brave"_s);
        QVERIFY(!m_app->agent().prompt());
        QCOMPARE(brave.status(), -1);

        QVERIFY(m_app->signIn(m_server));
        QTRY_VERIFY(m_app->asksForCode());
        QCOMPARE(m_app->prompt().requester, u"Brave"_s);
        QCOMPARE(m_app->prompt().requesterIsBrowser, true);
        QCOMPARE(m_app->prompt().requesterStandsStill, false);
        m_app->enter("123456");
        QTRY_COMPARE(brave.status(), int(VTK_OK));
    }

    void failedSignInKeepsThemWaiting()
    {
        startApp();
        ModuleClient client(request());
        m_server.configure({{u"fail_once"_s, QJsonObject{{u"device"_s, 500}}}});
        m_app->agent().signIn();
        QTRY_COMPARE(m_app->loginPhase(), LoginState::Phase::Failed);
        QCOMPARE(client.status(), -1);
        QVERIFY(m_app->signIn(m_server)); // the user tries again
        QTRY_VERIFY(m_app->asksForCode());
    }

    void givingUpTheSignIn_data()
    {
        QTest::addColumn<bool>("isUnderWay");
        QTest::newRow("under way") << true;
        QTest::newRow("not even started") << false;
    }
    void givingUpTheSignIn()
    {
        QFETCH(const bool, isUnderWay);
        startApp();
        Program brave(u"brave"_s, ModuleClient::frame(request()));
        QTRY_VERIFY(!m_app->agent().login().requester.isEmpty());
        if (isUnderWay) {
            m_app->agent().signIn();
            QTRY_COMPARE(m_app->loginPhase(), LoginState::Phase::WaitingForApproval);
        }
        m_app->agent().cancelSignIn();
        QTRY_COMPARE(brave.status(), int(VTK_ERR_CANCELLED));
        QVERIFY(m_app->agent().login().requester.isEmpty());

        // The window must not come straight back either.
        m_app->signInCalls.clear();
        brave.ask(ModuleClient::frame(request()));
        QTRY_COMPARE(brave.status(), int(VTK_ERR_CANCELLED));
        QVERIFY(m_app->signInCalls.isEmpty());
    }

    void nobodySignsIn()
    {
        CoreOptions options = TestApp::quickOptions();
        options.signInWait = std::chrono::milliseconds(200);
        startApp(options);
        ModuleClient client(request());
        QTRY_COMPARE(client.status(), int(VTK_ERR_LOGIN_REQUIRED));
        QVERIFY(m_app->agent().login().requester.isEmpty());
    }

    void firefoxCannotWait_data()
    {
        QTest::addColumn<QString>("file");
        QTest::addColumn<QString>("name");
        QTest::addColumn<bool>("isBrowser");
        QTest::newRow("firefox") << u"firefox"_s << u"Firefox"_s << true;
        QTest::newRow("firefox-bin") << u"firefox-bin"_s << u"Firefox"_s << true;
        QTest::newRow("librewolf") << u"librewolf"_s << u"LibreWolf"_s << true;
        QTest::newRow("zen") << u"zen-bin"_s << u"Zen Browser"_s << true;
        QTest::newRow("thunderbird") << u"thunderbird"_s << u"Thunderbird"_s << false;
    }
    void firefoxCannotWait()
    {
        QFETCH(const QString, file);
        QFETCH(const QString, name);
        QFETCH(const bool, isBrowser);
        startApp();
        Program program(file, ModuleClient::frame(request()));
        QTRY_COMPARE(program.status(), int(VTK_ERR_LOGIN_REQUIRED));
        const QList<std::pair<QString, bool>> expected = {{name, true}};
        QTRY_COMPARE(m_app->signInCalls, expected);
        QVERIFY(m_app->agent().login().requester.isEmpty()); // it has gone

        QVERIFY(m_app->signIn(m_server));
        Program again(file, ModuleClient::frame(request()));
        QTRY_VERIFY(m_app->asksForCode());
        QCOMPARE(m_app->prompt().requester, name);
        QCOMPARE(m_app->prompt().requesterIsBrowser, isBrowser);
        QCOMPARE(m_app->prompt().requesterStandsStill, true);
        m_app->enter("123456");
        QTRY_COMPARE(again.status(), int(VTK_OK));
    }

    /// webSIGN lets the user sign in, but then never accepts the token. Firefox
    /// asks anew each time, and each time the user would be sent to sign in.
    void signingInDoesNotHelpFirefox()
    {
        startAndSignIn();
        m_server.configure({{u"fail"_s, QJsonObject{{u"CreateSession"_s, 401}}}});
        Program first(u"firefox"_s, ModuleClient::frame(request()));
        QTRY_COMPARE(first.status(), int(VTK_ERR_LOGIN_REQUIRED));
        QVERIFY(m_app->signIn(m_server));
        Program second(u"firefox"_s, ModuleClient::frame(request()));
        QTRY_COMPARE(second.status(), int(VTK_ERR_FAILED));
        QCOMPARE(m_app->prompt().problem, Problem::ServerError);
    }

    void sessionEndsWithFirefoxInTheQueue()
    {
        startAndSignIn();
        ModuleClient client(request());
        QTRY_VERIFY(m_app->asksForCode());
        Program firefox(u"firefox"_s, ModuleClient::frame(request()));
        QTRY_COMPARE(m_app->prompt().waiting, 1);
        m_server.command("expire");
        m_app->enter("123456");
        QTRY_COMPARE(firefox.status(), int(VTK_ERR_LOGIN_REQUIRED));
        QCOMPARE(client.status(), -1);
        QCOMPARE(m_app->agent().login().requester, QCoreApplication::applicationName());
        const QList<std::pair<QString, bool>> expected = {{QCoreApplication::applicationName(), false},
                                                          {u"Firefox"_s, true}};
        QTRY_COMPARE(m_app->signInCalls, expected);
    }

    void icon_data()
    {
        QTest::addColumn<QString>("desktopFile");
        QTest::newRow("from the distribution") << u"brave-browser"_s;
        QTest::newRow("from Snap") << u"brave_brave"_s;
    }

    void icon()
    {
        // Distributions name them differently.
        QFETCH(const QString, desktopFile);
        Sandbox::write(Sandbox::data() + u"/applications/"_s + desktopFile + u".desktop"_s,
                       "[Desktop Entry]\nType=Application\nName=Brave\nIcon=brave-desktop\n");
        startAndSignIn();
        Program brave(u"brave"_s, ModuleClient::frame(request()));
        QTRY_VERIFY(m_app->agent().prompt());
        QCOMPARE(m_app->prompt().requesterIcon, u"brave-desktop"_s);
    }

    /// Only programs from this snap get to the app this way. So whatever one of them calls
    /// itself, it cannot pass itself off as somebody else.
    void nameInsideOfASnap_data()
    {
        QTest::addColumn<QString>("file");
        QTest::newRow("our signing page") << u"vtoken-sign"_s;
        QTest::newRow("another browser") << u"brave"_s;
        QTest::newRow("unknown") << u"ANAF"_s;
    }
    void nameInsideOfASnap()
    {
        QFETCH(const QString, file);
        useSnap();
        startAndSignIn();
        const auto program = programInSnap("firefox", file);
        QTRY_VERIFY(m_app->agent().prompt());
        QCOMPARE(m_app->prompt().requester, u"Firefox"_s);
        QVERIFY(m_app->prompt().requesterIsBrowser);
        QCOMPARE(m_app->prompt().document, QString());
    }

    void updatedProgram()
    {
        startAndSignIn();
        const QTemporaryDir dir;
        const QString file = dir.filePath(u"some-signer"_s);
        QVERIFY(QFile::copy(QStringLiteral(TEST_FAKE_PROGRAM), file));
        QProcess program;
        program.start(file, {paths::socketPath()});
        QVERIFY(program.waitForStarted());
        QVERIFY(QFile::remove(file));
        program.write(ModuleClient::frame(request()));
        program.closeWriteChannel();
        QTRY_VERIFY(m_app->agent().prompt());
        QCOMPARE(m_app->prompt().requester, u"some-signer"_s);
        program.kill();
        program.waitForFinished();
    }

    // --- the end ----------------------------------------------------------------

    void signingOut()
    {
        startAndSignIn();
        ModuleClient served(request());
        ModuleClient queued(request());
        QTRY_VERIFY(m_app->asksForCode() && m_app->prompt().waiting == 1);
        m_app->agent().signOut();
        QVERIFY(!m_app->agent().prompt());
        QTRY_COMPARE(served.status(), int(VTK_ERR_NO_TOKEN));
        QTRY_COMPARE(queued.status(), int(VTK_ERR_NO_TOKEN));
    }

    void signingOutFromInsideASignal()
    {
        startAndSignIn();
        connect(&m_app->agent(), &Agent::promptChanged, &m_app->agent(), &Agent::signOut, Qt::SingleShotConnection);
        ModuleClient client(request());
        QTRY_COMPARE(client.status(), int(VTK_ERR_NO_TOKEN));
        QVERIFY(m_app->agent().certificates().isEmpty());
    }

    void quitting()
    {
        startAndSignIn();
        ModuleClient served(request());
        ModuleClient queued(request());
        QTRY_VERIFY(m_app->asksForCode() && m_app->prompt().waiting == 1);
        m_app->quit();
        QTRY_COMPARE(served.status(), int(VTK_ERR_CANCELLED));
        QTRY_COMPARE(queued.status(), int(VTK_ERR_CANCELLED));
    }

    void quittingWhileTheyWaitForASignIn()
    {
        startApp();
        ModuleClient client(request());
        QTRY_VERIFY(!m_app->agent().login().requester.isEmpty());
        m_app->quit();
        QTRY_COMPARE(client.status(), int(VTK_ERR_CANCELLED));
    }
};

int main(int argc, char *argv[])
{
    return runTest<QueueTest>(argc, argv);
}

#include "test_queue.moc"
