// SPDX-License-Identifier: GPL-3.0-or-later
//
// How long the user stays signed in: over a restart of the app, and as long as
// webSIGN accepts the session, whatever the clock says.
#include "otherprogram.h"
#include "sandbox.h"
#include "testapp.h"

#include <QSignalSpy>

#include <algorithm>
#include <memory>
#include <utility>

using namespace vtoken;
using namespace Qt::StringLiterals;
using Phase = LoginState::Phase;

namespace {

constexpr int noAnswer = -1; ///< instead of an HTTP status, for the mock

} // namespace

class SessionTest : public QObject
{
    Q_OBJECT

private:
    MockServer m_server;
    FakeKeychain m_keychain;
    std::unique_ptr<TestApp> m_app;

    void startApp(const CoreOptions &options = TestApp::quickOptions())
    {
        m_app.reset();
        m_app = std::make_unique<TestApp>(options, &m_keychain);
        QString error;
        QVERIFY2(m_app->agent().start(&error), qPrintable(error));
    }

    /// The session of the last time, for the next start of the app.
    void signInAndExit()
    {
        startApp();
        QVERIFY(m_app->signIn(m_server));
        QVERIFY(!m_keychain.session.isEmpty());
        m_app.reset();
    }

    void fail(const QString &call, int status) { m_server.configure({{u"fail"_s, QJsonObject{{call, status}}}}); }
    void workAgain() { m_server.configure({{u"fail"_s, QJsonObject()}}); }

    ModuleClient::SignRequest request() const { return pkcs1Request(m_server.keyId("user")); }

    /// Whether a signature works, and without a sign-in.
    bool canSign()
    {
        const ModuleClient client(request());
        if (!waitFor([this] { return m_app->asksForCode() || !m_app->signInCalls.isEmpty(); }))
            return false;
        m_app->enter("123456");
        return waitFor([&] { return client.isOver(); }) && client.status() == VTK_OK && m_app->signInCalls.isEmpty();
    }

    /// Whether the app has shown at any time that a sign-in has failed.
    bool hasFailed() const
    {
        return std::ranges::any_of(m_app->logins, [](const auto &login) { return login.phase == Phase::Failed; });
    }

private Q_SLOTS:
    void init()
    {
        m_app.reset();
        m_keychain = {};
        Sandbox::clear();
        Sandbox::writeSettings(m_server.root(), m_server.caFile());
        m_server.command("reset");
        m_server.configure({{u"reuse_code"_s, true}, {u"mechanism"_s, u"No OTP"_s}});
    }

    void cleanup()
    {
        m_app.reset();
        QCOMPARE(m_server.violations(), QStringList());
    }

    // --- the next start of the app --------------------------------------------------

    void restart()
    {
        signInAndExit();
        startApp();
        QTRY_COMPARE(m_app->loginPhase(), Phase::SignedIn);
        QVERIFY(canSign());
        QVERIFY(m_app->openedUrls.isEmpty());
        QCOMPARE(m_server.count("device"), 1);
        QVERIFY(!m_keychain.session.isEmpty());

        // Certificates may be new since the last time.
        m_server.configure({{u"certificates"_s, QJsonArray{u"user"_s, u"other"_s}}});
        startApp();
        QTRY_COMPARE(m_app->loginPhase(), Phase::SignedIn);
        QCOMPARE(m_app->agent().certificates().size(), 2);
    }

    void restartAfterTheEndOfTheSession()
    {
        signInAndExit();
        m_server.command("expire");
        startApp();
        QTRY_VERIFY(m_keychain.session.isEmpty());
        QCOMPARE(m_app->loginPhase(), Phase::Idle);
        QCOMPARE(m_app->agent().certificates().size(), 1);
        QTest::qWait(50);
        QVERIFY(!hasFailed()); // nobody has asked for it
        QVERIFY(m_app->openedUrls.isEmpty());

        QVERIFY(m_app->signIn(m_server));
        QVERIFY(!m_keychain.session.isEmpty());
    }

    void restartWithoutCertificates()
    {
        signInAndExit();
        m_server.configure({{u"certificates"_s, QJsonArray()}});
        startApp();
        QTRY_VERIFY(m_keychain.session.isEmpty());
        QCOMPARE(m_app->loginPhase(), Phase::Idle);
        QVERIFY(m_app->agent().certificates().isEmpty());
    }

    void unknownContent_data()
    {
        QTest::addColumn<QByteArray>("session");
        QTest::newRow("one line") << QByteArray("something");
        QTest::newRow("empty lines") << QByteArray("\n\n");
        QTest::newRow("only a refresh token") << QByteArray("\nrefresh");
        QTest::newRow("no JSON web token") << QByteArray("something\n");
        QTest::newRow("nothing in it") << QByteArray("..\n");
    }
    void unknownContent()
    {
        QFETCH(const QByteArray, session);
        m_keychain.session = session;
        startApp();
        QTest::qWait(100);
        QCOMPARE(m_app->loginPhase(), Phase::Idle);
        QVERIFY(m_app->signIn(m_server));
        QVERIFY(m_keychain.session != session);
    }

    // --- no connection, or trouble with webSIGN ---------------------------------------

    void trouble_data()
    {
        QTest::addColumn<QString>("call");
        QTest::addColumn<int>("status");
        QTest::newRow("no network") << u"appConfig"_s << noAnswer;
        QTest::newRow("no answer") << u"certificates"_s << noAnswer;
        QTest::newRow("maintenance") << u"appConfig"_s << 503;
        QTest::newRow("internal error") << u"certificates"_s << 500;
        QTest::newRow("something in between") << u"appConfig"_s << 404;
        QTest::newRow("no reason to give up") << u"certificates"_s << 403;
    }
    void trouble()
    {
        QFETCH(const QString, call);
        QFETCH(const int, status);
        signInAndExit();
        fail(call, status);
        CoreOptions options = TestApp::quickOptions();
        options.sessionRetry = options.sessionCheck = std::chrono::milliseconds(50);
        startApp(options);
        const int before = m_server.count("appConfig.json");
        QTRY_VERIFY(m_server.count("appConfig.json") >= before + 3);
        QVERIFY(!hasFailed());
        QVERIFY(!m_keychain.session.isEmpty());

        workAgain();
        QTRY_COMPARE(m_app->loginPhase(), Phase::SignedIn);
        QVERIFY(m_app->openedUrls.isEmpty());
    }

    /// Whoever cannot wait can press the button. As long as webSIGN has not even
    /// seen the session, there is no reason to forget it.
    void signInAfterTrouble_data()
    {
        QTest::addColumn<int>("status");
        QTest::addColumn<Problem>("problem");
        QTest::newRow("no network") << noAnswer << Problem::NoConnection;
        QTest::newRow("maintenance") << 503 << Problem::ServerError;
    }
    void signInAfterTrouble()
    {
        QFETCH(const int, status);
        QFETCH(const Problem, problem);
        signInAndExit();
        fail(u"appConfig"_s, status);
        startApp();
        QTRY_VERIFY(m_app->logins.size() >= 2);
        QTRY_COMPARE(m_app->loginPhase(), Phase::Idle);

        m_app->agent().signIn();
        QTRY_COMPARE(m_app->loginPhase(), Phase::Failed);
        QCOMPARE(m_app->agent().login().problem, problem);
        QVERIFY(!m_keychain.session.isEmpty());

        workAgain();
        m_app->agent().signIn();
        QTRY_COMPARE(m_app->loginPhase(), Phase::SignedIn);
        QVERIFY(m_app->openedUrls.isEmpty());
    }

    /// Nobody may be locked out by an old session.
    void signInWithoutTheOldSession_data()
    {
        QTest::addColumn<int>("status");
        for (const int status : {401, 403, 404, 409, 427, 500})
            QTest::addRow("%d", status) << status;
    }
    void signInWithoutTheOldSession()
    {
        QFETCH(const int, status);
        signInAndExit();
        fail(u"appConfig"_s, noAnswer);
        startApp();
        QTRY_VERIFY(m_app->logins.size() >= 2);
        QTRY_COMPARE(m_app->loginPhase(), Phase::Idle);

        m_server.configure({{u"fail"_s, QJsonObject()}, {u"fail_once"_s, QJsonObject{{u"certificates"_s, status}}}});
        QVERIFY(m_app->signIn(m_server));
        QTRY_COMPARE(m_app->openedUrls.size(), 1);
        QVERIFY(!hasFailed());
        QVERIFY(!m_keychain.session.isEmpty());
    }

    /// The approval in the browser is still good after that.
    void connectionLostAfterTheApproval()
    {
        fail(u"certificates"_s, noAnswer);
        startApp();
        QVERIFY(!m_app->signIn(m_server));
        QCOMPARE(m_app->loginPhase(), Phase::Failed);
        QCOMPARE(m_app->agent().login().problem, Problem::NoConnection);
        workAgain();
        m_app->agent().signIn();
        QTRY_COMPARE(m_app->loginPhase(), Phase::SignedIn);
        QCOMPARE(m_app->openedUrls.size(), 1);
    }

    // --- programs that ask in the meantime ----------------------------------------------

    void requestWhileResuming_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QString>("requester");
        QTest::newRow("some program") << u"some-signer"_s << u"some-signer"_s;
        QTest::newRow("Firefox") << u"firefox"_s << u"Firefox"_s;
    }
    void requestWhileResuming()
    {
        QFETCH(const QString, name);
        signInAndExit();
        m_server.configure({{u"delay_ms"_s, QJsonObject{{u"certificates"_s, 500}}}});
        startApp();
        QTRY_COMPARE(m_app->loginPhase(), Phase::LoadingCertificates);
        Program program(name, ModuleClient::frame(request()));
        QTRY_VERIFY(m_app->asksForCode());
        m_app->enter("123456");
        QTRY_COMPARE(program.status(), int(VTK_OK));
        QVERIFY(m_app->signInCalls.isEmpty());
    }

    void requestWhileResumingInVain_data() { requestWhileResuming_data(); }
    void requestWhileResumingInVain()
    {
        QFETCH(const QString, name);
        QFETCH(const QString, requester);
        const bool isFirefox = requester == u"Firefox";
        signInAndExit();
        m_server.command("expire");
        m_server.configure({{u"delay_ms"_s, QJsonObject{{u"CheckVersion"_s, 500}}}});
        startApp();
        QTRY_COMPARE(m_app->loginPhase(), Phase::Connecting);
        // In any other phase the user interface would stay in the background.
        QList<Phase> phases;
        connect(&m_app->agent(), &Agent::signInNeeded, this, [&] { phases.append(m_app->loginPhase()); });
        Program program(name, ModuleClient::frame(request()));
        const QList<std::pair<QString, bool>> expected = {{requester, isFirefox}};
        QTRY_COMPARE(m_app->signInCalls, expected);
        QCOMPARE(phases, QList<Phase>{Phase::Idle});
        if (isFirefox)
            QTRY_COMPARE(program.status(), int(VTK_ERR_LOGIN_REQUIRED));
        else
            QCOMPARE(m_app->agent().login().requester, requester);
    }

    void requestAfterTrouble()
    {
        signInAndExit();
        fail(u"appConfig"_s, noAnswer);
        startApp();
        QTRY_VERIFY(m_app->logins.size() >= 2);
        QTRY_COMPARE(m_app->loginPhase(), Phase::Idle);
        workAgain();
        QVERIFY(canSign());
        QVERIFY(m_app->openedUrls.isEmpty());
    }

    /// The user is told once to sign in, not again whenever we have tried.
    void requestThatWaitsDuringTrouble()
    {
        signInAndExit();
        fail(u"appConfig"_s, noAnswer);
        CoreOptions options = TestApp::quickOptions();
        options.sessionRetry = std::chrono::milliseconds(50);
        startApp(options);
        QTRY_VERIFY(m_app->logins.size() >= 2);
        const ModuleClient client(request());
        QTRY_COMPARE(m_app->signInCalls.size(), 1);
        const int before = m_server.count("appConfig.json");
        QTRY_VERIFY(m_server.count("appConfig.json") >= before + 3);
        QCOMPARE(m_app->signInCalls.size(), 1);

        workAgain();
        QTRY_VERIFY(m_app->asksForCode());
        m_app->enter("123456");
        QTRY_COMPARE(client.status(), int(VTK_OK));
    }

    // --- the password store -----------------------------------------------------------

    void lockedStore()
    {
        signInAndExit();
        m_keychain.isLocked = true;
        startApp();
        const ModuleClient client(request());
        QTRY_COMPARE(m_app->signInCalls.size(), 1);
        QCOMPARE(m_app->loginPhase(), Phase::Idle);

        m_keychain.isLocked = false;
        QTRY_VERIFY(m_app->asksForCode());
        QCOMPARE(m_app->loginPhase(), Phase::SignedIn);
        QVERIFY(m_app->openedUrls.isEmpty());
    }

    void signInWhileTheStoreIsLocked()
    {
        signInAndExit();
        m_keychain.isLocked = true;
        startApp();
        m_app->agent().signIn(); // such as "vtoken --sign-in"
        QCOMPARE(m_app->loginPhase(), Phase::Connecting);
        QTest::qWait(100);
        QCOMPARE(m_app->loginPhase(), Phase::Connecting);
        m_keychain.isLocked = false;
        QTRY_COMPARE(m_app->loginPhase(), Phase::SignedIn);
        QVERIFY(m_app->openedUrls.isEmpty());
    }

    void signInWithoutTheStore()
    {
        signInAndExit();
        m_keychain.isLocked = true;
        CoreOptions options = TestApp::quickOptions();
        options.storeUnlock = std::chrono::milliseconds(100);
        startApp(options);
        QVERIFY(m_app->signIn(m_server));
        QCOMPARE(m_app->openedUrls.size(), 1);

        // Now it answers, but that is an old story.
        const QByteArray session = m_keychain.session;
        m_keychain.isLocked = false;
        QTest::qWait(100);
        QCOMPARE(m_app->loginPhase(), Phase::SignedIn);
        QCOMPARE(m_keychain.session, session);
        QVERIFY(canSign());
    }

    // --- signing out, cancelling, exiting -----------------------------------------------

    void signOut_data()
    {
        QTest::addColumn<bool>("isLocked");
        QTest::newRow("signed in") << false;
        QTest::newRow("before the store has answered") << true;
    }
    void signOut()
    {
        QFETCH(const bool, isLocked);
        signInAndExit();
        m_keychain.isLocked = isLocked;
        startApp();
        if (!isLocked)
            QTRY_COMPARE(m_app->loginPhase(), Phase::SignedIn);
        m_app->agent().signOut();
        QVERIFY(m_keychain.session.isEmpty()); // at once, because the app may be about to exit
        m_keychain.isLocked = false;
        QTest::qWait(100);
        QCOMPARE(m_app->loginPhase(), Phase::Idle);

        startApp();
        QTest::qWait(100);
        QCOMPARE(m_app->loginPhase(), Phase::Idle);
        QVERIFY(m_app->agent().certificates().isEmpty());
    }

    /// Only the user can do something about that, and only a sign-out promises it.
    void theStoreKeepsTheSession()
    {
        startApp();
        const QSignalSpy news(&m_app->agent(), &Agent::sessionNotRemoved);
        QVERIFY(m_app->signIn(m_server));
        m_keychain.isStubborn = true;
        m_server.command("expire");
        const ModuleClient client(request());
        QTRY_COMPARE(m_app->loginPhase(), Phase::Idle);
        QTest::qWait(50);
        QCOMPARE(news.size(), 0);

        QVERIFY(m_app->signIn(m_server));
        m_app->agent().signOut();
        QTRY_COMPARE(news.size(), 1);
    }

    void signOutWhileResuming()
    {
        signInAndExit();
        m_server.configure({{u"delay_ms"_s, QJsonObject{{u"certificates"_s, 200}}}});
        startApp();
        QTRY_COMPARE(m_app->loginPhase(), Phase::LoadingCertificates);
        const ModuleClient client(request());
        QTest::qWait(50);
        m_app->agent().signOut();
        QTRY_COMPARE(client.status(), int(VTK_ERR_NO_TOKEN));
        QTest::qWait(300);
        QCOMPARE(m_app->loginPhase(), Phase::Idle);
        QVERIFY(m_app->signInCalls.isEmpty());
        QVERIFY(m_keychain.session.isEmpty());
    }

    void cancelling()
    {
        // What the user has just approved but does not want any more is forgotten.
        m_server.configure({{u"delay_ms"_s, QJsonObject{{u"certificates"_s, 200}}}, {u"auto_approve"_s, true}});
        startApp();
        m_app->agent().signIn();
        QTRY_COMPARE(m_app->loginPhase(), Phase::LoadingCertificates);
        m_app->agent().cancelSignIn();
        QVERIFY(m_keychain.session.isEmpty());

        // The earlier session is not.
        QVERIFY(m_app->signIn(m_server));
        startApp();
        QTRY_COMPARE(m_app->loginPhase(), Phase::LoadingCertificates);
        m_app->agent().cancelSignIn();
        QCOMPARE(m_app->loginPhase(), Phase::Idle);
        QVERIFY(!m_keychain.session.isEmpty());
        m_app->agent().signIn();
        QTRY_COMPARE(m_app->loginPhase(), Phase::SignedIn);
        QVERIFY(m_app->openedUrls.isEmpty());
    }

    void exitingWhileResuming()
    {
        signInAndExit();
        m_server.configure({{u"delay_ms"_s, QJsonObject{{u"certificates"_s, 200}}}});
        startApp();
        QTRY_COMPARE(m_app->loginPhase(), Phase::LoadingCertificates);
        m_app.reset();
        QTest::qWait(50);
        QVERIFY(!m_keychain.session.isEmpty());
    }

    // --- how long webSIGN accepts it --------------------------------------------------------

    /// The original does not look at the clock either.
    void longerThanTheTokenSays()
    {
        m_server.configure({{u"token_lifetime"_s, -1}, {u"token_grace"_s, 3600}});
        signInAndExit();
        startApp();
        QTRY_COMPARE(m_app->loginPhase(), Phase::SignedIn);
        QVERIFY(canSign());
    }

    void askingAgain_data()
    {
        QTest::addColumn<int>("status");
        QTest::addColumn<bool>("staysSignedIn");
        QTest::newRow("accepted") << 0 << true;
        QTest::newRow("refused") << 401 << false;
        QTest::newRow("signed in elsewhere") << 409 << false;
        QTest::newRow("no network") << noAnswer << true;
        QTest::newRow("maintenance") << 503 << true;
        QTest::newRow("some other error") << 404 << true;
    }
    void askingAgain()
    {
        QFETCH(const int, status);
        QFETCH(const bool, staysSignedIn);
        CoreOptions options = TestApp::quickOptions();
        options.sessionCheck = options.sessionRetry = std::chrono::milliseconds(50);
        startApp(options);
        QVERIFY(m_app->signIn(m_server));
        if (status != 0)
            fail(u"certificates"_s, status);
        if (staysSignedIn) {
            const int before = m_server.count("get");
            QTRY_VERIFY(m_server.count("get") >= before + 3);
            QCOMPARE(m_app->loginPhase(), Phase::SignedIn);
            QVERIFY(!m_keychain.session.isEmpty());
            return;
        }
        QTRY_COMPARE(m_app->loginPhase(), Phase::Idle);
        QVERIFY(m_keychain.session.isEmpty());
        QCOMPARE(m_app->agent().certificates().size(), 1);
        QVERIFY(m_app->signInCalls.isEmpty()); // that can wait until somebody needs it
        const int after = m_server.count("get");
        QTest::qWait(200);
        QCOMPARE(m_server.count("get"), after);
    }

    /// The program that is being served has to wait for the next sign-in.
    void refusedDuringASignature()
    {
        CoreOptions options = TestApp::quickOptions();
        options.sessionCheck = std::chrono::milliseconds(200);
        startApp(options);
        QVERIFY(m_app->signIn(m_server));
        const ModuleClient client(request());
        QTRY_VERIFY(m_app->asksForCode());
        m_server.command("expire");
        QTRY_COMPARE(m_app->signInCalls.size(), 1);
        QVERIFY(!m_app->agent().prompt());
        QVERIFY(m_app->signIn(m_server));
        QTRY_VERIFY(m_app->asksForCode());
        m_app->enter("123456");
        QTRY_COMPARE(client.status(), int(VTK_OK));
    }

    // --- with a refresh token ------------------------------------------------------------

    void refreshing_data()
    {
        QTest::addColumn<QString>("step");
        for (const char *step : {"CreateSession", "uploadjson", "sign", "signingParams", "authorize", "download"})
            QTest::newRow(step) << QString::fromLatin1(step);
    }
    /// Neither the user nor the program notices.
    void refreshing()
    {
        QFETCH(const QString, step);
        m_server.configure({{u"refresh_tokens"_s, true}});
        startApp();
        QVERIFY(m_app->signIn(m_server));
        const QByteArray before = m_keychain.session;
        m_server.configure({{u"fail_once"_s, QJsonObject{{step, 401}}}});
        QVERIFY(canSign());
        QCOMPARE(m_server.count("renewals"), 1);
        QCOMPARE(m_server.count("CreateSession"), step == u"CreateSession" ? 2 : 1);
        QVERIFY(m_keychain.session != before);
        QCOMPARE(m_keychain.saves, 2);

        // The next one, too, works only once.
        m_server.command("expire");
        QVERIFY(canSign());
        QCOMPARE(m_server.count("renewals"), 2);
    }

    void refreshingAfterARestart()
    {
        m_server.configure({{u"refresh_tokens"_s, true}});
        signInAndExit();
        for (int i = 1; i <= 2; ++i) {
            m_server.command("expire");
            startApp();
            QTRY_COMPARE(m_app->loginPhase(), Phase::SignedIn);
            QCOMPARE(m_server.count("renewals"), i);
            QVERIFY(m_app->openedUrls.isEmpty());
        }
        QVERIFY(canSign());
    }

    void refreshingInTime()
    {
        m_server.configure({{u"refresh_tokens"_s, true}, {u"renewal"_s, u"real"_s}, {u"token_lifetime"_s, 3}});
        CoreOptions options = TestApp::quickOptions();
        options.sessionCheck = std::chrono::milliseconds(500);
        startApp(options);
        QVERIFY(m_app->signIn(m_server));
        const qsizetype pages = m_app->openedUrls.size();
        QTest::qWait(5000);
        QCOMPARE(m_app->loginPhase(), Phase::SignedIn);
        QVERIFY(canSign());
        QCOMPARE(m_app->openedUrls.size(), pages);
    }

    /// The new session begins with the app, however old the earlier one is.
    void refreshingAtTheStart()
    {
        m_server.configure({{u"refresh_tokens"_s, true}});
        signInAndExit();
        const QByteArray before = m_keychain.session;
        startApp();
        QTRY_COMPARE(m_app->loginPhase(), Phase::SignedIn);
        QCOMPARE(m_server.count("renewals"), 1);
        QVERIFY(m_keychain.session != before);
        QVERIFY(canSign());
    }

    /// Such as after a night. The first answer is a token that is over at once, but its
    /// refresh token is new.
    void refreshingTooLate()
    {
        m_server.configure({{u"refresh_tokens"_s, true}, {u"renewal"_s, u"real"_s}, {u"token_lifetime"_s, 2}});
        signInAndExit();
        QTest::qWait(2500);
        startApp();
        QTRY_COMPARE(m_app->loginPhase(), Phase::SignedIn);
        QCOMPARE(m_server.count("renewals"), 2);
        QVERIFY(m_app->openedUrls.isEmpty());
        m_server.configure({{u"token_lifetime"_s, 3600}});
        QVERIFY(canSign());
    }

    /// Such as right after the computer has slept, when the app has not renewed anything.
    void refreshingTooLateForASignature()
    {
        m_server.configure({{u"refresh_tokens"_s, true}, {u"renewal"_s, u"real"_s}, {u"token_lifetime"_s, 2}});
        startApp();
        QVERIFY(m_app->signIn(m_server));
        const qsizetype pages = m_app->openedUrls.size();
        QTest::qWait(2500);
        QVERIFY(canSign());
        QCOMPARE(m_server.count("renewals"), 2);
        QCOMPARE(m_app->openedUrls.size(), pages);
    }

    /// The token that is still good is not given away for one that is not.
    void refreshingThatGivesNothing()
    {
        m_server.configure({{u"refresh_tokens"_s, true}, {u"renewal"_s, u"useless"_s}});
        CoreOptions options = TestApp::quickOptions();
        options.sessionCheck = std::chrono::milliseconds(50);
        startApp(options);
        QVERIFY(m_app->signIn(m_server));
        QTRY_VERIFY(m_server.count("renewals") >= 3);
        QCOMPARE(m_app->loginPhase(), Phase::SignedIn);
        QVERIFY(canSign());
        m_server.command("expire");
        QTRY_COMPARE(m_app->loginPhase(), Phase::Idle);
        QVERIFY(m_keychain.session.isEmpty());
    }

    void refreshingRefused()
    {
        m_server.configure({{u"refresh_tokens"_s, true}});
        startApp();
        QVERIFY(m_app->signIn(m_server));
        m_server.command("expire");
        m_server.command("revoke");
        const ModuleClient client(request());
        QTRY_COMPARE(m_app->signInCalls.size(), 1);
        QCOMPARE(m_app->loginPhase(), Phase::Idle);
        QVERIFY(m_keychain.session.isEmpty());
        QVERIFY(m_app->signIn(m_server));
        QTRY_VERIFY(m_app->asksForCode());
    }

    void refreshingWithoutAnAnswer_data()
    {
        QTest::addColumn<int>("status");
        QTest::newRow("no network") << noAnswer;
        QTest::newRow("maintenance") << 503;
    }
    void refreshingWithoutAnAnswer()
    {
        QFETCH(const int, status);
        m_server.configure({{u"refresh_tokens"_s, true}});
        startApp();
        QVERIFY(m_app->signIn(m_server));
        m_server.command("expire");
        fail(u"token"_s, status);
        const ModuleClient client(request());
        QTRY_COMPARE(client.status(), int(VTK_ERR_FAILED));
        QCOMPARE(m_app->prompt().problem, Problem::NoConnection);
        QCOMPARE(m_app->loginPhase(), Phase::SignedIn);
        workAgain();
        QVERIFY(canSign());
    }

    void signOutWhileRefreshing()
    {
        m_server.configure({{u"refresh_tokens"_s, true}});
        startApp();
        QVERIFY(m_app->signIn(m_server));
        m_server.configure({{u"delay_ms"_s, QJsonObject{{u"token"_s, 200}}}});
        m_server.command("expire");
        const int before = m_server.count("token");
        const ModuleClient client(request());
        QTRY_VERIFY(m_server.count("token") > before);
        m_app->agent().signOut();
        QTest::qWait(300);
        QVERIFY(m_keychain.session.isEmpty());
        QCOMPARE(m_app->loginPhase(), Phase::Idle);
    }

    /// A refresh token works once, so two calls must not use the same.
    void twoCallsNeedANewToken()
    {
        m_server.configure({{u"refresh_tokens"_s, true}, {u"delay_ms"_s, QJsonObject{{u"token"_s, 500}}}});
        CoreOptions options = TestApp::quickOptions();
        options.sessionCheck = std::chrono::milliseconds(300);
        startApp(options);
        QVERIFY(m_app->signIn(m_server));
        m_server.command("expire");
        QVERIFY(canSign());
        QCOMPARE(m_app->loginPhase(), Phase::SignedIn);
        QCOMPARE(m_server.count("renewals"), 1);
    }
};

int main(int argc, char *argv[])
{
    return runTest<SessionTest>(argc, argv);
}

#include "test_session.moc"
