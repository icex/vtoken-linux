// SPDX-License-Identifier: GPL-3.0-or-later
//
// What brings up which window, the tray menu, and exiting.
#include "fakeagent.h"
#include "fakeinstallation.h"
#include "openedpages.h"
#include "paths.h"
#include "sandbox.h"
#include "straykeyguard.h"
#include "userinterface.h"

#include <KMessageDialog>

#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QRegularExpression>
#include <QTest>
#include <QTimer>

#include <algorithm>
#include <memory>

using namespace vtoken;
using Action = Command::Action;
using Phase = LoginState::Phase;

class TestUserInterface : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void init();
    void cleanup();

    void updatesTheCopiesOfTheModule();
    void showsTheSignInWindow();
    void staysInTheBackground();
    void signsInWhenAsked_data();
    void signsInWhenAsked();
    void startsTheProgramForPdfs();
    void saysThatTheProgramForPdfsIsMissing();
    void showsTheBrowsers();

    void callsForASignIn();
    void ignoresKeysMeantForAnotherProgram();
    void doesNotInterruptASignIn();
    void hidesTheWindowAfterTheSignIn();
    void forgetsWhoCouldNotWait();
    void bringsAMinimizedPopupBack();

    void describesTheStateInTheTray();
    void opensPagesAndWindowsFromTheTray();
    void saysThatAPageDoesNotOpen();
    void startsAtLoginIfWanted();
    void saysThatStartingAtLoginFailed();

    void exitsAtOnceWithoutASession();
    void asksBeforeItExits_data();
    void asksBeforeItExits();

private:
    static QWidget *window(const char *name);
    static bool isShown(const char *name) { return window(name) && window(name)->isVisible(); }
    static QAction *menuItem(const char *name);
    /// The error message on the screen, if any.
    static QWidget *errorWindow();
    static QString error();
    void setPhase(Phase phase);

    std::unique_ptr<FakeInstallation> m_installation;
    std::unique_ptr<OpenedPages> m_pages;
    std::unique_ptr<FakeAgent> m_agent;
    std::unique_ptr<UserInterface> m_interface;
};

void TestUserInterface::init()
{
    m_installation = std::make_unique<FakeInstallation>();
    m_pages = std::make_unique<OpenedPages>();
    m_agent = std::make_unique<FakeAgent>();
    m_interface = std::make_unique<UserInterface>(*m_agent, QStringLiteral("/var/log/vtoken.log"));
}

void TestUserInterface::cleanup()
{
    m_interface.reset();
    m_agent.reset();
    m_pages.reset();
    m_installation.reset();
    const QWidgetList windows = QApplication::topLevelWidgets();
    for (QWidget *window : windows)
        delete qobject_cast<KMessageDialog *>(window); // error messages stand on their own
}

/// Nobody has asked for it, so a failure is only for the log.
void TestUserInterface::updatesTheCopiesOfTheModule()
{
    const QStringList expected{QStringLiteral("update"), QStringLiteral("status --json")};
    QStringList calls;
    QTRY_COMPARE(calls += m_installation->takeCalls(), expected);

    m_interface.reset();
    m_installation->setComplaint("the disk is full");
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("update failed .*the disk is full")));
    m_interface = std::make_unique<UserInterface>(*m_agent, QString());
    calls.clear();
    QTRY_COMPARE(calls += m_installation->takeCalls(), expected);
    QTest::qWait(100);
    QCOMPARE(error(), QString());
}

QWidget *TestUserInterface::window(const char *name)
{
    const QWidgetList windows = QApplication::topLevelWidgets();
    for (QWidget *window : windows) {
        if (window->objectName() == QLatin1StringView(name))
            return window;
    }
    return nullptr;
}

QAction *TestUserInterface::menuItem(const char *name)
{
    const QWidgetList windows = QApplication::topLevelWidgets();
    for (const QWidget *window : windows) {
        if (auto *action = window->findChild<QAction *>(QLatin1StringView(name), Qt::FindDirectChildrenOnly))
            return action;
    }
    return nullptr;
}

QWidget *TestUserInterface::errorWindow()
{
    const QWidgetList windows = QApplication::topLevelWidgets();
    for (QWidget *window : windows) {
        if (qobject_cast<KMessageDialog *>(window) && window->isVisible())
            return window;
    }
    return nullptr;
}

QString TestUserInterface::error()
{
    if (!errorWindow())
        return {};
    QStringList texts;
    const QList<QLabel *> labels = errorWindow()->findChildren<QLabel *>();
    for (const QLabel *label : labels)
        texts << label->text();
    return texts.join(QLatin1Char(' '));
}

void TestUserInterface::setPhase(Phase phase)
{
    LoginState state;
    state.phase = phase;
    m_agent->setLogin(state);
}

void TestUserInterface::showsTheSignInWindow()
{
    m_interface->run({});
    QVERIFY(isShown("loginWindow"));
    QVERIFY(!isShown("codeWindow"));
    QCOMPARE(m_agent->takeCalls(), QStringList());

    window("loginWindow")->close(); // the app goes on without it
    m_interface->run({});
    QVERIFY(isShown("loginWindow"));
}

void TestUserInterface::staysInTheBackground()
{
    m_interface->run({Action::StayInBackground, {}});
    const QWidgetList windows = QApplication::topLevelWidgets();
    for (const QWidget *window : windows)
        QVERIFY2(!window->isVisible(), qPrintable(window->objectName()));
}

void TestUserInterface::signsInWhenAsked_data()
{
    QTest::addColumn<Phase>("phase");
    QTest::addColumn<bool>("starts");
    QTest::newRow("signed out") << Phase::Idle << true;
    QTest::newRow("after a failure") << Phase::Failed << true;
    QTest::newRow("under way") << Phase::WaitingForApproval << false;
    QTest::newRow("signed in") << Phase::SignedIn << false;
}

void TestUserInterface::signsInWhenAsked()
{
    QFETCH(Phase, phase);
    QFETCH(bool, starts);
    setPhase(phase);
    m_interface->run({Action::SignIn, {}});
    QVERIFY(isShown("loginWindow"));
    QCOMPARE(m_agent->takeCalls(), starts ? QStringList{QStringLiteral("signIn")} : QStringList());
}

void TestUserInterface::startsTheProgramForPdfs()
{
    m_installation->addProgram(QStringLiteral("vtoken-sign"),
                               "printf '[%s]' \"$#\" \"$@\" > \"$0.arguments\"\n");
    QFile arguments(paths::program(QStringLiteral("vtoken-sign.arguments")));
    const auto isWritten = [&] { return QFileInfo(arguments).size() > 0; };

    m_interface->run({Action::SignPdf, QStringLiteral("/tmp/a b.pdf")});
    QTRY_VERIFY(isWritten());
    QVERIFY(arguments.open(QFile::ReadOnly));
    QCOMPARE(arguments.readAll(), "[1][/tmp/a b.pdf]");
    arguments.remove();

    menuItem("signPdf")->trigger();
    QTRY_VERIFY(isWritten());
    QVERIFY(arguments.open(QFile::ReadOnly));
    QCOMPARE(arguments.readAll(), "[0]");
    QCOMPARE(error(), QString());
}

void TestUserInterface::saysThatTheProgramForPdfsIsMissing()
{
    m_interface->run({Action::SignPdf, {}});
    QVERIFY2(error().contains(paths::program(QStringLiteral("vtoken-sign"))), qPrintable(error()));

    auto *ok = errorWindow()->findChild<QPushButton *>();
    QVERIFY(ok && ok->isVisible());
    ok->click();
    QVERIFY(!errorWindow());
}

void TestUserInterface::showsTheBrowsers()
{
    m_interface->run({Action::ConnectBrowsers, {}});
    QVERIFY(isShown("browsersDialog"));
    window("browsersDialog")->close();
    QTRY_VERIFY(!window("browsersDialog"));

    // And from the sign-in window, as long as nothing is connected.
    m_interface->run({});
    auto *offer = window("loginWindow")->findChild<QPushButton *>(QStringLiteral("panelButton"));
    QTRY_VERIFY(offer->isVisible());
    offer->click();
    QVERIFY(isShown("browsersDialog"));
}

void TestUserInterface::callsForASignIn()
{
    LoginState state;
    state.requester = QStringLiteral("Brave");
    m_agent->setLogin(state);
    Q_EMIT m_agent->signInNeeded(state.requester, false);
    QVERIFY(isShown("loginWindow"));
    QCOMPARE(m_agent->takeCalls(), QStringList()); // the user decides
}

void TestUserInterface::ignoresKeysMeantForAnotherProgram()
{
    Q_EMIT m_agent->signInNeeded(QStringLiteral("Firefox"), true);
    QWidget *loginWindow = window("loginWindow");
    QVERIFY(QTest::qWaitForWindowActive(loginWindow));
    loginWindow->findChild<QPushButton *>(QStringLiteral("signInButton"))->setFocus();
    QTest::keyClick(loginWindow->windowHandle(), Qt::Key_Space);
    QCOMPARE(m_agent->takeCalls(), QStringList());
    QTest::qWait(StrayKeyGuard::Delay.count() + 50);
    QTest::keyClick(loginWindow->windowHandle(), Qt::Key_Space);
    QCOMPARE(m_agent->takeCalls(), QStringList{QStringLiteral("signIn")});
}

/// The user may be typing the password in the browser.
void TestUserInterface::doesNotInterruptASignIn()
{
    setPhase(Phase::WaitingForApproval);
    Q_EMIT m_agent->signInNeeded(QStringLiteral("Brave"), false);
    QVERIFY(!isShown("loginWindow"));
}

void TestUserInterface::hidesTheWindowAfterTheSignIn()
{
    m_interface->run({Action::SignIn, {}});
    setPhase(Phase::WaitingForApproval);
    setPhase(Phase::LoadingCertificates);
    QVERIFY(isShown("loginWindow"));
    setPhase(Phase::SignedIn);
    QVERIFY(!isShown("loginWindow"));
}

/// Also if the window was closed, so that nobody closes it again.
void TestUserInterface::forgetsWhoCouldNotWait()
{
    m_interface->run({});
    window("loginWindow")->close();
    setPhase(Phase::WaitingForApproval);
    Q_EMIT m_agent->signInNeeded(QStringLiteral("Firefox"), true);
    setPhase(Phase::SignedIn);
    setPhase(Phase::Idle);
    Q_EMIT m_agent->signInNeeded(QStringLiteral("Brave"), false);
    const QList<QLabel *> labels = window("loginWindow")->findChildren<QLabel *>();
    for (const QLabel *label : labels)
        QVERIFY2(!label->text().contains(QStringLiteral("Firefox")), qPrintable(label->text()));
}

void TestUserInterface::bringsAMinimizedPopupBack()
{
    setPhase(Phase::SignedIn);
    CodePrompt prompt;
    prompt.id = 1;
    prompt.phase = CodePrompt::Phase::EnterCode;
    m_agent->setPrompt(prompt);
    window("codeWindow")->showMinimized();
    m_interface->run({});
    QVERIFY(!window("codeWindow")->isMinimized());
    QVERIFY(!isShown("loginWindow")); // would take the focus from it
}

void TestUserInterface::describesTheStateInTheTray()
{
    QCOMPARE(menuItem("state")->text(), QStringLiteral("Not signed in"));
    QVERIFY(!menuItem("state")->isEnabled());
    QVERIFY(menuItem("signIn")->isVisible());
    QVERIFY(!menuItem("signOut")->isVisible());

    Certificate certificate = exampleCertificate();
    certificate.subjectName = QStringLiteral("POPESCU & FIII");
    m_agent->setCertificates({certificate});
    setPhase(Phase::SignedIn);
    QCOMPARE(menuItem("state")->text(), QStringLiteral("Signed in as POPESCU && FIII"));
    QVERIFY(!menuItem("signIn")->isVisible());
    QVERIFY(menuItem("signOut")->isVisible());

    setPhase(Phase::Idle); // the session is over, but the certificate is remembered
    QCOMPARE(menuItem("state")->text(), QStringLiteral("Not signed in"));
    QVERIFY(menuItem("signIn")->isVisible());
    QVERIFY(menuItem("signOut")->isVisible());
    menuItem("signOut")->trigger();
    QCOMPARE(m_agent->takeCalls(), QStringList{QStringLiteral("signOut")});
}

void TestUserInterface::opensPagesAndWindowsFromTheTray()
{
    menuItem("manual")->trigger();
    QCOMPARE(m_pages->next(), QStringLiteral("https://www.certsign.ro/vToken/Paperless_vToken_User_Manual_W.pdf"));
    Q_EMIT m_agent->openUrlRequested(QUrl(QStringLiteral("https://example.invalid/logout")));
    QCOMPARE(m_pages->next(), QStringLiteral("https://example.invalid/logout"));

    menuItem("signIn")->trigger();
    QVERIFY(isShown("loginWindow"));
    menuItem("connectBrowsers")->trigger();
    QVERIFY(isShown("browsersDialog"));
    menuItem("about")->trigger();
    QVERIFY(isShown("aboutWindow"));
    QVERIFY(window("aboutWindow")->findChild<QLabel *>(QStringLiteral("unofficialText"))
                ->text().contains(QStringLiteral("not made or endorsed by certSIGN")));
    const auto *license = window("aboutWindow")->findChild<QLabel *>(QStringLiteral("licenseText"));
    QVERIFY(license && license->text().contains(QStringLiteral("without any warranty")));
    window("aboutWindow")->findChild<QPushButton *>(QStringLiteral("logLink"))->click();
    QCOMPARE(m_pages->next(), QStringLiteral("file:///var/log/vtoken.log"));
}

void TestUserInterface::saysThatAPageDoesNotOpen()
{
    qputenv("PATH", "/nonexistent"); // ~OpenedPages restores it
    menuItem("manual")->trigger();
    QVERIFY(error().contains(QStringLiteral("could not be opened")));
    QVERIFY(error().contains(QStringLiteral("Paperless_vToken_User_Manual_W.pdf")));
}

void TestUserInterface::startsAtLoginIfWanted()
{
    QAction *autostart = menuItem("autostart");
    QStringList calls;
    QVERIFY(!autostart->isChecked());
    autostart->trigger();
    QTRY_VERIFY((calls += m_installation->takeCalls()).contains(QStringLiteral("autostart on")));
    QTRY_VERIFY(autostart->isChecked());
    autostart->trigger();
    QTRY_VERIFY((calls += m_installation->takeCalls()).contains(QStringLiteral("autostart off")));
    QTRY_VERIFY(!autostart->isChecked());
}

void TestUserInterface::saysThatStartingAtLoginFailed()
{
    m_installation->setComplaint("the disk is full");
    QAction *autostart = menuItem("autostart");
    autostart->trigger();
    QTRY_VERIFY2(error().contains(QStringLiteral("the disk is full")), qPrintable(error()));
    QTRY_VERIFY(!autostart->isChecked());
}

void TestUserInterface::exitsAtOnceWithoutASession()
{
    QTimer::singleShot(0, menuItem("exit"), &QAction::trigger);
    QCOMPARE(QCoreApplication::exec(), 0);
    QCOMPARE(m_agent->takeCalls(), QStringList());
    QVERIFY(!window("exitQuestion"));
}

void TestUserInterface::asksBeforeItExits_data()
{
    QTest::addColumn<QString>("answer");
    QTest::addColumn<bool>("exits");
    QTest::addColumn<QStringList>("calls");
    QTest::newRow("sign out") << "Sign out and exit" << true << QStringList{QStringLiteral("signOut")};
    QTest::newRow("stay signed in") << "Just exit" << true << QStringList();
    QTest::newRow("cancel") << "Cancel" << false << QStringList();
}

void TestUserInterface::asksBeforeItExits()
{
    QFETCH(QString, answer);
    QFETCH(bool, exits);
    QFETCH(QStringList, calls);
    setPhase(Phase::SignedIn);
    menuItem("exit")->trigger();
    QVERIFY(isShown("exitQuestion"));

    const QList<QPushButton *> buttons = window("exitQuestion")->findChildren<QPushButton *>();
    const auto usual = std::ranges::find_if(buttons, &QPushButton::isDefault);
    QVERIFY(usual != buttons.end());
    QCOMPARE((*usual)->text(), QStringLiteral("Just exit")); // Enter does not cost the user their session
    const auto button = std::ranges::find(buttons, answer, &QPushButton::text);
    QVERIFY(button != buttons.end());
    QTimer::singleShot(0, *button, &QPushButton::click);
    QTimer::singleShot(1500, this, [] { QCoreApplication::exit(7); });
    QCOMPARE(QCoreApplication::exec(), exits ? 0 : 7);
    QCOMPARE(m_agent->takeCalls(), calls);
    QVERIFY(!isShown("exitQuestion"));
}

SANDBOXED_TEST_MAIN(TestUserInterface)
#include "test_userinterface.moc"
