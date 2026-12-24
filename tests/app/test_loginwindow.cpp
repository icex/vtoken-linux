// SPDX-License-Identifier: GPL-3.0-or-later
//
// The sign-in window.
#include "fakeagent.h"
#include "fakeinstallation.h"
#include "language.h"
#include "loginwindow.h"
#include "openedpages.h"
#include "sandbox.h"
#include "setuptool.h"

#include <QFileInfo>
#include <QLabel>
#include <QPushButton>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTest>

#include <algorithm>
#include <memory>
#include <utility>

using namespace vtoken;
using Phase = LoginState::Phase;
using Need = UpdateNotice::Need;

class TestLoginWindow : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void init();
    void cleanup();

    void startsASignIn();
    void canBeUsedWithTheKeyboard();
    void leadsThroughTheApproval();
    void cannotStartASecondSignIn_data();
    void cannotStartASecondSignIn();
    void saysWhatWentWrong_data();
    void saysWhatWentWrong();
    void showsWebSignsOwnExplanation();
    void saysWhoIsSignedIn();
    void saysThatNobodyHasToSignInNow();
    void saysWhoIsWaiting();
    void remindsToReloadThePage();
    void tellsAWaitingProgramThatTheUserDoesNotWant_data();
    void tellsAWaitingProgramThatTheUserDoesNotWant();
    void showsTheMostImportantMessage_data();
    void showsTheMostImportantMessage();
    void opensTheManual();

private:
    template<typename Widget>
    Widget *find(const char *name) const
    {
        return m_window->findChild<Widget *>(QLatin1StringView(name));
    }
    bool isShown(const char *name) const { return find<QWidget>(name)->isVisible(); }
    QString text(const char *name) const { return find<QLabel>(name)->text(); }
    bool shows(const QString &text) const;
    void click(const char *name) { QTest::mouseClick(find<QPushButton>(name), Qt::LeftButton); }
    /// Lets vtoken-setup answer.
    void loadBrowsers(const QByteArray &status);

    std::unique_ptr<FakeInstallation> m_installation;
    std::unique_ptr<OpenedPages> m_pages;
    std::unique_ptr<FakeAgent> m_agent;
    std::unique_ptr<SetupTool> m_setup;
    std::unique_ptr<LoginWindow> m_window;
};

void TestLoginWindow::init()
{
    m_installation = std::make_unique<FakeInstallation>();
    m_pages = std::make_unique<OpenedPages>();
    m_agent = std::make_unique<FakeAgent>();
    m_setup = std::make_unique<SetupTool>();
    m_window = std::make_unique<LoginWindow>(*m_agent, *m_setup);
    m_window->show();
}

void TestLoginWindow::cleanup()
{
    m_window.reset();
    m_setup.reset();
    m_agent.reset();
    m_pages.reset();
    m_installation.reset();
}

bool TestLoginWindow::shows(const QString &text) const
{
    const QList<QLabel *> labels = m_window->findChildren<QLabel *>();
    return std::ranges::any_of(labels, [&](const QLabel *label) {
        return label->isVisible() && label->text().contains(text);
    });
}

void TestLoginWindow::loadBrowsers(const QByteArray &status)
{
    m_installation->setStatus(status);
    m_setup->refresh();
    QTRY_VERIFY(!m_setup->isBusy());
}

void TestLoginWindow::startsASignIn()
{
    QVERIFY(QTest::qWaitForWindowActive(m_window.get()));
    click("signInButton");
    QCOMPARE(m_agent->takeCalls(), QStringList{QStringLiteral("signIn")});
}

void TestLoginWindow::canBeUsedWithTheKeyboard()
{
    QVERIFY(QTest::qWaitForWindowActive(m_window.get()));
    QTest::keyClick(m_window->windowHandle(), Qt::Key_Return);
    QCOMPARE(m_agent->takeCalls(), QStringList{QStringLiteral("signIn")});

    // Another try, after a failure.
    LoginState state;
    for (const Phase phase : {Phase::Connecting, Phase::WaitingForApproval, Phase::Failed}) {
        state.phase = phase;
        m_agent->setLogin(state);
    }
    QTest::keyClick(m_window->windowHandle(), Qt::Key_Return);
    QCOMPARE(m_agent->takeCalls(), QStringList{QStringLiteral("signIn")});

    // A habitual Return must not sign out.
    for (const Phase phase : {Phase::Connecting, Phase::SignedIn}) {
        state.phase = phase;
        m_agent->setLogin(state);
    }
    QTest::keyClick(m_window->windowHandle(), Qt::Key_Return);
    QCOMPARE(m_agent->takeCalls(), QStringList());
}

void TestLoginWindow::leadsThroughTheApproval()
{
    LoginState state;
    state.phase = Phase::WaitingForApproval;
    state.userCode = QStringLiteral("4821-0937-5516");
    state.approvalUrl = QUrl(QStringLiteral("https://example.invalid/approve?c=1"));
    state.expiresAt = QDateTime::currentDateTimeUtc().addSecs(594);
    m_agent->setLogin(state);
    QVERIFY(isShown("userCode"));
    QCOMPARE(text("userCode"), state.userCode);
    QVERIFY(shows(QStringLiteral("09:54")));
    QTRY_VERIFY(shows(QStringLiteral("09:53")));

    click("openPageAgainButton");
    QCOMPARE(m_pages->next(), state.approvalUrl.toString());
    click("cancelSignInButton");
    QCOMPARE(m_agent->takeCalls(), QStringList{QStringLiteral("cancelSignIn")});

    m_agent->setLogin({});
    QVERIFY(!isShown("userCode"));
}

void TestLoginWindow::cannotStartASecondSignIn_data()
{
    QTest::addColumn<Phase>("phase");
    QTest::newRow("connecting") << Phase::Connecting;
    QTest::newRow("waiting") << Phase::WaitingForApproval;
    QTest::newRow("loading") << Phase::LoadingCertificates;
}

void TestLoginWindow::cannotStartASecondSignIn()
{
    QFETCH(Phase, phase);
    LoginState state;
    state.phase = phase;
    m_agent->setLogin(state);
    QVERIFY(!find<QPushButton>("signInButton")->isEnabled());
    // The overlay is in the way of the mouse.
    const QPoint button = find<QPushButton>("signInButton")->mapTo(m_window.get(), QPoint(100, 25));
    QVERIFY(!qobject_cast<QPushButton *>(m_window->childAt(button))
            || m_window->childAt(button)->objectName() != QStringLiteral("signInButton"));
}

void TestLoginWindow::saysWhatWentWrong_data()
{
    QTest::addColumn<Problem>("problem");
    QTest::addColumn<QString>("part");
    QTest::newRow("sign-in") << Problem::SignInFailed << "Sign-in failed";
    QTest::newRow("connection") << Problem::NoConnection << "internet connection";
    QTest::newRow("certificate") << Problem::NoCertificate << "no usable certificate";
    QTest::newRow("update") << Problem::UpdateRequired << "install a newer one";
    QTest::newRow("server") << Problem::ServerError << "unexpected answer";
}

void TestLoginWindow::saysWhatWentWrong()
{
    QFETCH(Problem, problem);
    QFETCH(QString, part);
    LoginState state;
    state.phase = Phase::Failed;
    state.problem = problem;
    m_agent->setLogin(state);
    QVERIFY2(text("signInProblem").contains(part), qPrintable(text("signInProblem")));

    click("signInButton"); // another try is possible
    QCOMPARE(m_agent->takeCalls(), QStringList{QStringLiteral("signIn")});
    state = {};
    state.phase = Phase::Connecting;
    m_agent->setLogin(state);
    QCOMPARE(text("signInProblem"), QString());
}

void TestLoginWindow::showsWebSignsOwnExplanation()
{
    LoginState state;
    state.phase = Phase::Failed;
    state.problem = Problem::ServerError;
    state.explanation = QStringLiteral("This account is <b>closed</b>.");
    m_agent->setLogin(state);
    QCOMPARE(text("signInProblem"), QStringLiteral("Message from webSIGN: This account is <b>closed</b>."));
    QCOMPARE(find<QLabel>("signInProblem")->textFormat(), Qt::PlainText);
}

void TestLoginWindow::saysWhoIsSignedIn()
{
    m_agent->setCertificates({exampleCertificate()});
    LoginState state;
    state.phase = Phase::SignedIn;
    m_agent->setLogin(state);
    QVERIFY(shows(QStringLiteral("Signed in as POPESCU ION")));
    QVERIFY(!isShown("signInButton"));
    click("signOutButton");
    QCOMPARE(m_agent->takeCalls(), QStringList{QStringLiteral("signOut")});
}

void TestLoginWindow::saysThatNobodyHasToSignInNow()
{
    m_agent->setCertificates({exampleCertificate()});
    QVERIFY(shows(QStringLiteral("The certificate of POPESCU ION is ready.")));
    QVERIFY(isShown("signInButton"));
}

void TestLoginWindow::saysWhoIsWaiting()
{
    LoginState state;
    state.requester = QStringLiteral("Brave");
    m_agent->setLogin(state);
    QVERIFY(shows(QStringLiteral("Brave is waiting for your certificate.")));

    state.requester = QStringLiteral("some-signer");
    state.requesterIsFileName = true;
    m_agent->setLogin(state);
    QVERIFY(shows(QStringLiteral("“some-signer” is waiting for your certificate.")));
}

void TestLoginWindow::remindsToReloadThePage()
{
    m_window->setTurnedAway(QStringLiteral("Firefox"));
    QVERIFY(shows(QStringLiteral("go back to Firefox and reload the page")));

    m_window->close(); // the user has seen it
    m_window->show();
    QVERIFY(!shows(QStringLiteral("Firefox")));
}

void TestLoginWindow::tellsAWaitingProgramThatTheUserDoesNotWant_data()
{
    QTest::addColumn<Phase>("phase");
    QTest::addColumn<QString>("requester");
    QTest::addColumn<bool>("isTold");
    QTest::newRow("program waits") << Phase::Idle << "Brave" << true;
    QTest::newRow("program waits, sign-in failed") << Phase::Failed << "Brave" << true;
    QTest::newRow("sign-in failed") << Phase::Failed << "" << true; // forgets the failure
    QTest::newRow("sign-in goes on in the browser") << Phase::WaitingForApproval << "Brave" << false;
    QTest::newRow("nobody waits") << Phase::Idle << "" << false;
}

void TestLoginWindow::tellsAWaitingProgramThatTheUserDoesNotWant()
{
    QFETCH(Phase, phase);
    QFETCH(QString, requester);
    QFETCH(bool, isTold);
    LoginState state;
    state.phase = phase;
    state.requester = requester;
    m_agent->setLogin(state);
    m_window->close();
    QVERIFY(!m_window->isVisible());
    QCOMPARE(m_agent->takeCalls(), isTold ? QStringList{QStringLiteral("cancelSignIn")} : QStringList());
}

void TestLoginWindow::showsTheMostImportantMessage_data()
{
    QTest::addColumn<Need>("update");
    QTest::addColumn<QByteArray>("browsers");
    QTest::addColumn<QString>("part"); // empty: no message
    QTest::addColumn<bool>("hasButton");
    QTest::newRow("nothing") << Need::None << someConnected() << "" << false;
    QTest::newRow("browsers") << Need::None << nothingConnected() << "No browser is connected" << true;
    QTest::newRow("optional update") << Need::Optional << someConnected() << "its original app updated before 1 March 2031"
                                     << false;
    QTest::newRow("browsers, optional update") << Need::Optional << nothingConnected() << "No browser is connected"
                                               << true;
    QTest::newRow("browsers, required update") << Need::Required << nothingConnected() << "requires a newer version of its original app"
                                               << false;
}

void TestLoginWindow::showsTheMostImportantMessage()
{
    QFETCH(Need, update);
    QFETCH(QByteArray, browsers);
    QFETCH(QString, part);
    QFETCH(bool, hasButton);
    const QSize sizeWithoutPanel = m_window->size();
    QCOMPARE(sizeWithoutPanel, QSize(500, 540));

    loadBrowsers(browsers);
    LoginState state;
    state.update.need = update;
    state.update.deadline = QDateTime(QDate(2031, 3, 1), QTime(12, 0));
    m_agent->setLogin(state);

    QCOMPARE(isShown("panelText"), !part.isEmpty());
    QCOMPARE(isShown("panelButton"), hasButton);
    if (part.isEmpty()) {
        QCOMPARE(m_window->size(), sizeWithoutPanel);
        return;
    }
    QVERIFY2(text("panelText").contains(part), qPrintable(text("panelText")));
    QTRY_VERIFY(m_window->height() > sizeWithoutPanel.height()); // the panel comes on top of the original size

    if (hasButton) {
        const QSignalSpy requested(m_window.get(), &LoginWindow::connectBrowsersRequested);
        click("panelButton");
        QCOMPARE(requested.count(), 1);
    }
}

void TestLoginWindow::opensTheManual()
{
    const auto restore = qScopeGuard([] { language::choose(QStringLiteral("en")); });
    const std::pair<const char *, const char *> manuals[] = {{"en", "guide.md"}, {"ro", "ghid.md"}, {"fr", "guide.md"}};
    for (const auto &[code, file] : manuals) {
        language::choose(QLatin1StringView(code));
        click("manualLink");
        QCOMPARE(m_pages->next(), QStringLiteral("https://github.com/icex/vtoken-linux/blob/main/docs/") + QLatin1StringView(file));
        QVERIFY(QFileInfo::exists(QStringLiteral(DOCS_DIR "/") + QLatin1StringView(file)));
    }
}

SANDBOXED_TEST_MAIN(TestLoginWindow)
#include "test_loginwindow.moc"
