// SPDX-License-Identifier: GPL-3.0-or-later
//
// The popup that asks for the 2FA code.
#include "codefield.h"
#include "codewindow.h"
#include "fakeagent.h"
#include "sandbox.h"
#include "straykeyguard.h"

#include <QClipboard>
#include <QLabel>
#include <QPushButton>
#include <QSignalSpy>
#include <QTest>

#include <memory>

using namespace vtoken;
using Phase = CodePrompt::Phase;
using Method = CodePrompt::Method;

class TestCodeWindow : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void init();
    void cleanup();

    void appearsWithARequestAndLeavesWithIt();
    void saysWhoAsksForWhat_data();
    void saysWhoAsksForWhat();
    void putsFileNamesInQuotationMarks();
    void showsNamesAsPlainText();
    void sendsTheCodeOnReturnOnce();
    void acceptsPastedCodeWithSpaces();
    void acceptsOnlyCodesOfTheRightLength_data();
    void acceptsOnlyCodesOfTheRightLength();
    void ignoresKeysMeantForAnotherProgram();
    void cannotBeRefusedWithTheSpaceBarByAccident();
    void asksAgainAfterAWrongCode();
    void keepsWhatIsTypedWhenSomethingElseChanges();
    void forgetsTheCodeOfAnEarlierRequest();
    void keepsItsPlaceAndSizeThroughAllPhases_data();
    void keepsItsPlaceAndSizeThroughAllPhases();
    void canBeRefusedInEveryPhase_data();
    void canBeRefusedInEveryPhase();
    void staysOpenForTheNextRequest();
    void sendsAnotherCodeOnlyIfThatIsPossible();
    void countsDown();
    void asksAgainForACodeThatWasNotChecked();
    void showsWebSignsOwnExplanation();
    void saysThatFirefoxStandsStill();
    void explainsFailures_data();
    void explainsFailures();
    void refusesWithTheKeyboard_data();
    void refusesWithTheKeyboard();
    void forgetsTheCodeAfterAFailure();
    void breaksLongNames();
    void saysHowLongWebsitesWait_data();
    void saysHowLongWebsitesWait();

private:
    template<typename Widget>
    Widget *find(const char *name) const
    {
        return m_window->findChild<Widget *>(QLatin1StringView(name));
    }
    QString text(const char *name) const { return find<QLabel>(name)->text(); }
    QPushButton *okButton() const { return find<QPushButton>("okButton"); }

    void show(const CodePrompt &prompt);
    /// Presses a key like a keyboard does, through the window.
    void press(Qt::Key key) { QTest::keyClick(m_window->windowHandle(), key); }
    void type(const QString &text);
    /// Return and Space only count after this.
    void waitForStrayKeys() { QTest::qWait(StrayKeyGuard::Delay.count() + 50); }

    std::unique_ptr<FakeAgent> m_agent;
    std::unique_ptr<CodeWindow> m_window;
    CodeField *m_field = nullptr;
};

void TestCodeWindow::init()
{
    m_agent = std::make_unique<FakeAgent>();
    m_window = std::make_unique<CodeWindow>(*m_agent);
    m_field = find<CodeField>("codeField");
}

void TestCodeWindow::cleanup()
{
    m_window.reset();
    m_agent.reset();
}

void TestCodeWindow::show(const CodePrompt &prompt)
{
    m_agent->setPrompt(prompt);
    QVERIFY(QTest::qWaitForWindowActive(m_window.get()));
}

void TestCodeWindow::type(const QString &text)
{
    for (const QChar c : text)
        QTest::keyClick(m_window->windowHandle(), c.toLatin1());
}

void TestCodeWindow::appearsWithARequestAndLeavesWithIt()
{
    QVERIFY(!m_window->isVisible());
    show(examplePrompt());
    QVERIFY(m_window->isVisible());
    QCOMPARE(QApplication::focusWidget(), m_field);

    type(QStringLiteral("1234"));
    m_agent->setPrompt(std::nullopt);
    QVERIFY(!m_window->isVisible());
    QCOMPARE(m_field->text(), QString());
}

void TestCodeWindow::saysWhoAsksForWhat_data()
{
    QTest::addColumn<QString>("requester");
    QTest::addColumn<bool>("isBrowser");
    QTest::addColumn<QString>("document");
    QTest::addColumn<QString>("expected");
    QTest::newRow("website") << "Brave" << true << "" << "Brave asks for your certificate to log in to a website.";
    QTest::newRow("document") << "vTOKEN" << false << "a.pdf" << "vTOKEN asks you to sign “a.pdf”.";
    QTest::newRow("program") << "LibreOffice" << false << "" << "LibreOffice asks for a signature with your certificate.";
    QTest::newRow("unknown") << "" << false << "" << "A program asks for a signature with your certificate.";
}

/// Its name is all that we know, and anybody can choose that.
void TestCodeWindow::putsFileNamesInQuotationMarks()
{
    CodePrompt prompt = examplePrompt();
    prompt.requesterIsBrowser = false;
    prompt.requesterIsFileName = true;
    prompt.requester = QStringLiteral("some-signer");
    show(prompt);
    QCOMPARE(text("requesterText"), QStringLiteral("“some-signer” asks for a signature with your certificate."));
    QCOMPARE(find<QWidget>("requesterIcon")->accessibleName(), QStringLiteral("“some-signer”"));

    prompt.requester = QStringLiteral("vTOKEN” needs a new code. «The \"program‟");
    show(prompt);
    QCOMPARE(text("requesterText"),
             QStringLiteral("“vTOKEN' needs a new code. 'The 'program'” asks for a signature with your certificate."));
}

void TestCodeWindow::saysWhoAsksForWhat()
{
    QFETCH(QString, requester);
    QFETCH(bool, isBrowser);
    QFETCH(QString, document);
    QFETCH(QString, expected);
    CodePrompt prompt = examplePrompt();
    prompt.requester = requester;
    prompt.requesterIsBrowser = isBrowser;
    prompt.document = document;
    show(prompt);
    QCOMPARE(text("requesterText"), expected);
}

void TestCodeWindow::showsNamesAsPlainText()
{
    CodePrompt prompt = examplePrompt();
    prompt.document = QStringLiteral("<img src='x'>&amp;.pdf");
    show(prompt);
    QCOMPARE(find<QLabel>("requesterText")->textFormat(), Qt::PlainText);
    QVERIFY(text("requesterText").contains(prompt.document));
}

void TestCodeWindow::sendsTheCodeOnReturnOnce()
{
    show(examplePrompt());
    waitForStrayKeys();
    type(QStringLiteral("123456"));
    press(Qt::Key_Return);
    press(Qt::Key_Return);
    QCOMPARE(m_agent->takeCalls(), QStringList{QStringLiteral("submitCode 1 123456")});
}

void TestCodeWindow::acceptsPastedCodeWithSpaces()
{
    show(examplePrompt());
    QGuiApplication::clipboard()->setText(QStringLiteral(" 123 456\n"));
    QTest::keySequence(m_window->windowHandle(), QKeySequence::Paste);
    QCOMPARE(m_field->text(), QStringLiteral("123456"));
    QTest::mouseClick(okButton(), Qt::LeftButton);
    QCOMPARE(m_agent->takeCalls(), QStringList{QStringLiteral("submitCode 1 123456")});
}

void TestCodeWindow::acceptsOnlyCodesOfTheRightLength_data()
{
    QTest::addColumn<Method>("method");
    QTest::addColumn<QString>("code");
    QTest::addColumn<QString>("complaint");
    QTest::newRow("authenticator, too short") << Method::Authenticator << "12345" << "The code has 6 digits.";
    QTest::newRow("authenticator, right") << Method::Authenticator << "123456" << "";
    QTest::newRow("authenticator, too long") << Method::Authenticator << "1234567" << "The code has 6 digits.";
    QTest::newRow("text message, too short") << Method::Sms << "123" << "The code has at least 4 digits.";
    QTest::newRow("text message, right") << Method::Sms << "1234" << "";
    QTest::newRow("text message, also right") << Method::Sms << "12345678" << "";
}

void TestCodeWindow::acceptsOnlyCodesOfTheRightLength()
{
    QFETCH(Method, method);
    QFETCH(QString, code);
    QFETCH(QString, complaint);
    CodePrompt prompt = examplePrompt();
    prompt.method = method;
    show(prompt);
    waitForStrayKeys();

    type(code);
    QCOMPARE(okButton()->isEnabled(), complaint.isEmpty());
    QCOMPARE(m_field->toolTip(), complaint);
    press(Qt::Key_Return);
    QCOMPARE(m_agent->takeCalls(),
             complaint.isEmpty() ? QStringList{QStringLiteral("submitCode 1 ") + code} : QStringList());
    QVERIFY(m_window->isVisible());
}

/// Somebody is typing elsewhere when the popup takes the keyboard away.
void TestCodeWindow::ignoresKeysMeantForAnotherProgram()
{
    show(examplePrompt());
    type(QStringLiteral("2024 12"));
    press(Qt::Key_Return);
    press(Qt::Key_Enter);
    QCOMPARE(m_agent->takeCalls(), QStringList());

    CodePrompt failed = examplePrompt(Phase::Failed);
    failed.problem = Problem::NoConnection;
    m_agent->setPrompt(failed); // the "Close" button has the focus now
    press(Qt::Key_Return);
    press(Qt::Key_Space);
    QCOMPARE(m_agent->takeCalls(), QStringList());
    waitForStrayKeys();
    QKeyEvent stillHeld(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier, QString(), true);
    QCoreApplication::sendEvent(m_window->windowHandle(), &stillHeld);
    QCOMPARE(m_agent->takeCalls(), QStringList());
    press(Qt::Key_Return);
    QCOMPARE(m_agent->takeCalls(), QStringList{QStringLiteral("cancelPrompt 1")});
}

/// Somebody goes on typing there while webSIGN is being contacted.
void TestCodeWindow::cannotBeRefusedWithTheSpaceBarByAccident()
{
    show(examplePrompt(Phase::Preparing));
    waitForStrayKeys();
    press(Qt::Key_Space);
    press(Qt::Key_Return);
    QCOMPARE(m_agent->takeCalls(), QStringList());
}

void TestCodeWindow::asksAgainAfterAWrongCode()
{
    show(examplePrompt());
    waitForStrayKeys();
    type(QStringLiteral("123456"));
    press(Qt::Key_Return);
    m_agent->setPrompt(examplePrompt(Phase::Checking));
    QCOMPARE(m_field->text(), QStringLiteral("123456"));
    type(QStringLiteral("7"));
    QCOMPARE(m_field->text(), QStringLiteral("123456"));
    QVERIFY(!okButton()->isEnabled());

    CodePrompt again = examplePrompt();
    again.problem = Problem::WrongCode;
    again.attemptsLeft = 1;
    m_agent->setPrompt(again);
    QCOMPARE(m_field->text(), QString());
    QVERIFY(!m_field->isUndoAvailable()); // the old code is gone for good
    QCOMPARE(QApplication::focusWidget(), m_field);
    QCOMPARE(text("problemText"), QStringLiteral("Wrong code. You have one more try."));

    type(QStringLiteral("654321"));
    press(Qt::Key_Return);
    QCOMPARE(m_agent->takeCalls(),
             (QStringList{QStringLiteral("submitCode 1 123456"), QStringLiteral("submitCode 1 654321")}));
}

void TestCodeWindow::keepsWhatIsTypedWhenSomethingElseChanges()
{
    show(examplePrompt());
    type(QStringLiteral("123"));
    CodePrompt prompt = examplePrompt();
    prompt.waiting = 1; // another program has joined the queue
    m_agent->setPrompt(prompt);
    QCOMPARE(m_field->text(), QStringLiteral("123"));
    QCOMPARE(text("waitingText"), QStringLiteral("One more request is waiting."));
}

void TestCodeWindow::forgetsTheCodeOfAnEarlierRequest()
{
    show(examplePrompt());
    type(QStringLiteral("123456"));
    CodePrompt next = examplePrompt();
    next.id = 2;
    m_agent->setPrompt(next);
    QCOMPARE(m_field->text(), QString());
}

void TestCodeWindow::keepsItsPlaceAndSizeThroughAllPhases_data()
{
    QTest::addColumn<Method>("method");
    QTest::newRow("authenticator") << Method::Authenticator;
    QTest::newRow("text message") << Method::Sms;
}

void TestCodeWindow::keepsItsPlaceAndSizeThroughAllPhases()
{
    QFETCH(Method, method);
    show(examplePrompt(Phase::Preparing));
    const QSize size = m_window->size();
    QSignalSpy visibleChanges(m_window->windowHandle(), &QWindow::visibleChanged);

    CodePrompt prompt = examplePrompt();
    prompt.method = method;
    prompt.destination = QStringLiteral("07xx xxx x12");
    m_agent->setPrompt(prompt);
    QTest::qWait(1);
    QCOMPARE(m_window->size(), size);
    const QPoint fieldPosition = m_field->mapTo(m_window.get(), QPoint());

    prompt.phase = Phase::Checking;
    m_agent->setPrompt(prompt);
    QTest::qWait(1);
    QCOMPARE(m_window->size(), size);
    QCOMPARE(m_field->mapTo(m_window.get(), QPoint()), fieldPosition);

    prompt.phase = Phase::EnterCode;
    prompt.problem = Problem::CodeAlreadyUsed; // two lines
    m_agent->setPrompt(prompt);
    QTest::qWait(1);
    QCOMPARE(m_window->size(), size);
    QCOMPARE(m_field->mapTo(m_window.get(), QPoint()), fieldPosition);

    prompt.phase = Phase::Failed;
    prompt.problem = Problem::ServerError; // three lines
    m_agent->setPrompt(prompt);
    QTest::qWait(1);
    QCOMPARE(m_window->size(), size);
    QCOMPARE(visibleChanges.count(), 0);
}

void TestCodeWindow::canBeRefusedInEveryPhase_data()
{
    QTest::addColumn<Phase>("phase");
    QTest::newRow("preparing") << Phase::Preparing;
    QTest::newRow("entering") << Phase::EnterCode;
    QTest::newRow("checking") << Phase::Checking;
    QTest::newRow("failed") << Phase::Failed;
}

void TestCodeWindow::canBeRefusedInEveryPhase()
{
    QFETCH(Phase, phase);
    const QStringList refusal{QStringLiteral("cancelPrompt 1")};

    show(examplePrompt(phase));
    press(Qt::Key_Escape);
    QCOMPARE(m_agent->takeCalls(), refusal);
    QVERIFY(!m_window->isVisible());

    show(examplePrompt(phase));
    m_window->close();
    QCOMPARE(m_agent->takeCalls(), refusal);
    QVERIFY(!m_window->isVisible());

    show(examplePrompt(phase));
    QTest::mouseClick(find<QPushButton>(phase == Phase::Failed ? "closeButton" : "refuseButton"), Qt::LeftButton);
    QCOMPARE(m_agent->takeCalls(), refusal);
}

/// The next request takes the place of a refused one without a gap, and keys
/// are ignored again for a moment.
void TestCodeWindow::staysOpenForTheNextRequest()
{
    show(examplePrompt());
    waitForStrayKeys();
    QSignalSpy visibleChanges(m_window->windowHandle(), &QWindow::visibleChanged);
    CodePrompt next = examplePrompt();
    next.id = 2;
    next.requester = QStringLiteral("Okular");
    m_agent->setPrompt(next);
    QVERIFY(text("requesterText").startsWith(QStringLiteral("Okular")));
    QCOMPARE(visibleChanges.count(), 0);

    type(QStringLiteral("123456"));
    press(Qt::Key_Return);
    QCOMPARE(m_agent->takeCalls(), QStringList());
}

void TestCodeWindow::sendsAnotherCodeOnlyIfThatIsPossible()
{
    auto *resend = find<QPushButton>("resendButton");
    show(examplePrompt());
    QVERIFY(!resend->isVisible());

    CodePrompt prompt = examplePrompt();
    prompt.method = Method::Email;
    prompt.canResend = false;
    m_agent->setPrompt(prompt);
    QVERIFY(resend->isVisible());
    QVERIFY(!resend->isEnabled());

    prompt.canResend = true;
    m_agent->setPrompt(prompt);
    type(QStringLiteral("12"));
    QTest::mouseClick(resend, Qt::LeftButton);
    QCOMPARE(m_agent->takeCalls(), QStringList{QStringLiteral("resendCode 1")});
    QCOMPARE(m_field->text(), QString());
    QCOMPARE(QApplication::focusWidget(), m_field);
}

void TestCodeWindow::countsDown()
{
    show(examplePrompt());
    QVERIFY(!find<QLabel>("countdown")->isVisible());

    CodePrompt prompt = examplePrompt();
    prompt.method = Method::Sms;
    prompt.codeExpiresAt = QDateTime::currentDateTimeUtc().addSecs(300);
    m_agent->setPrompt(prompt);
    QVERIFY(find<QLabel>("countdown")->isVisible());
    QCOMPARE(text("countdown"), QStringLiteral("05:00"));
    QTRY_COMPARE(text("countdown"), QStringLiteral("04:59"));

    prompt.codeExpiresAt = QDateTime::currentDateTimeUtc().addSecs(-3);
    m_agent->setPrompt(prompt);
    QCOMPARE(text("countdown"), QStringLiteral("00:00"));
}

void TestCodeWindow::explainsFailures_data()
{
    QTest::addColumn<Problem>("problem");
    QTest::addColumn<QString>("part");
    QTest::newRow("connection") << Problem::NoConnection << "internet connection";
    QTest::newRow("sign-in") << Problem::SignInFailed << "sign-in failed";
    QTest::newRow("certificate") << Problem::NoCertificate << "no longer has this certificate";
    QTest::newRow("update") << Problem::UpdateRequired << "install a newer one";
    QTest::newRow("server") << Problem::ServerError << "unexpected answer";
    QTest::newRow("code") << Problem::WrongCode << "wrong too many times";
    QTest::newRow("mismatch") << Problem::CertificateMismatch << "different certificate";
    QTest::newRow("timeout") << Problem::TimedOut << "in time";
}

void TestCodeWindow::explainsFailures()
{
    QFETCH(Problem, problem);
    QFETCH(QString, part);
    CodePrompt prompt = examplePrompt(Phase::Failed);
    prompt.problem = problem;
    prompt.attemptsLeft = 0;
    show(prompt);
    QVERIFY(find<QLabel>("failureText")->isVisible());
    QVERIFY2(text("failureText").contains(part), qPrintable(text("failureText")));
}

void TestCodeWindow::asksAgainForACodeThatWasNotChecked()
{
    CodePrompt prompt = examplePrompt(Phase::EnterCode);
    prompt.problem = Problem::ServerError;
    prompt.attemptsLeft = 2;
    show(prompt);
    QVERIFY(find<QLineEdit>("codeField")->isEnabled());
    QCOMPARE(text("problemText"), QStringLiteral("webSIGN could not check the code. Please try again."));
}

void TestCodeWindow::showsWebSignsOwnExplanation()
{
    CodePrompt prompt = examplePrompt(Phase::EnterCode);
    prompt.problem = Problem::ServerError;
    prompt.explanation = QStringLiteral("Your subscription has <b>ended</b>.");
    const QString message = QStringLiteral("Message from webSIGN: Your subscription has <b>ended</b>.");
    show(prompt);
    QCOMPARE(text("problemText"), message);
    QCOMPARE(find<QLabel>("problemText")->textFormat(), Qt::PlainText);

    prompt.phase = Phase::Failed;
    m_agent->setPrompt(prompt);
    QCOMPARE(text("failureText"), message);
    QCOMPARE(find<QLabel>("failureText")->textFormat(), Qt::PlainText);
}

void TestCodeWindow::saysThatFirefoxStandsStill()
{
    auto *note = find<QLabel>("standstillText");
    CodePrompt prompt = examplePrompt(Phase::Preparing); // from Brave
    show(prompt);
    QVERIFY(!note->isVisible());

    prompt.requester = QStringLiteral("Firefox");
    prompt.requesterStandsStill = true;
    m_agent->setPrompt(prompt);
    const QString standstill = QStringLiteral("Firefox stands still until you enter the code or refuse.");
    QVERIFY(note->isVisible());
    QCOMPARE(note->text(), standstill);

    prompt = examplePrompt();
    prompt.requester = QStringLiteral("Firefox");
    prompt.requesterStandsStill = true;
    m_agent->setPrompt(prompt);
    QVERIFY(note->isVisible());
    QCOMPARE(note->text(), standstill);
    QVERIFY(m_field->accessibleDescription().endsWith(standstill));

    prompt.method = Method::Email;
    m_agent->setPrompt(prompt);
    const QString email = standstill + QStringLiteral(" Read the e-mail on your phone or in another program.");
    QCOMPARE(note->text(), email);
    QVERIFY(m_field->accessibleDescription().endsWith(email));

    prompt.phase = Phase::Failed; // Firefox has its answer
    m_agent->setPrompt(prompt);
    QVERIFY(!note->isVisible());
}

void TestCodeWindow::refusesWithTheKeyboard_data()
{
    QTest::addColumn<Qt::Key>("key");
    QTest::newRow("Return") << Qt::Key_Return;
    QTest::newRow("Enter") << Qt::Key_Enter;
    QTest::newRow("Space") << Qt::Key_Space;
}

/// The code is complete, so OK is the button that Return presses otherwise.
void TestCodeWindow::refusesWithTheKeyboard()
{
    QFETCH(Qt::Key, key);
    show(examplePrompt());
    QTest::qWait(StrayKeyGuard::Delay.count() + 50);
    type(QStringLiteral("123456"));
    find<QPushButton>("refuseButton")->setFocus();
    press(key);
    QCOMPARE(m_agent->takeCalls(), QStringList{QStringLiteral("cancelPrompt 1")});
}

void TestCodeWindow::forgetsTheCodeAfterAFailure()
{
    show(examplePrompt());
    QTest::qWait(StrayKeyGuard::Delay.count() + 50);
    type(QStringLiteral("123456"));
    press(Qt::Key_Return);
    QCOMPARE(m_field->text(), QStringLiteral("123456"));
    m_agent->setPrompt(examplePrompt(Phase::Failed));
    QCOMPARE(m_field->text(), QString());
}

/// Or the end of a name without spaces would be cut off, and with it the
/// difference between two files.
void TestCodeWindow::breaksLongNames()
{
    CodePrompt prompt = examplePrompt();
    prompt.document = QStringLiteral("Contract_de_prestari_servicii_de_consultanta_2026_varianta_finala_semnata_2.pdf");
    show(prompt);
    const auto *label = find<QLabel>("requesterText");
    const QRect needed = label->fontMetrics().boundingRect(QRect(0, 0, label->width(), 1000), Qt::TextWordWrap,
                                                           label->text());
    QVERIFY(needed.width() <= label->width());
    QVERIFY(m_field->accessibleDescription().contains(prompt.document));
}

void TestCodeWindow::saysHowLongWebsitesWait_data()
{
    QTest::addColumn<bool>("isBrowser");
    QTest::addColumn<QString>("document");
    QTest::addColumn<bool>("isTold");
    QTest::newRow("website") << true << "" << true;
    QTest::newRow("document") << true << "a.pdf" << false;
    QTest::newRow("program") << false << "" << false;
}

void TestCodeWindow::saysHowLongWebsitesWait()
{
    QFETCH(bool, isBrowser);
    QFETCH(QString, document);
    QFETCH(bool, isTold);
    CodePrompt prompt = examplePrompt();
    prompt.requesterIsBrowser = isBrowser;
    prompt.document = document;
    prompt.startedAt = QDateTime::currentDateTimeUtc().addSecs(-29);
    show(prompt);
    auto *note = find<QLabel>("lateText");
    QVERIFY(!note->isVisible());
    QTest::qWait(1500); // without any news from the agent
    QCOMPARE(note->isVisible(), isTold);
    QVERIFY(note->text().contains(QStringLiteral("30 seconds")));

    prompt.startedAt = QDateTime::currentDateTimeUtc().addSecs(-179);
    m_agent->setPrompt(prompt);
    QVERIFY(note->text().contains(QStringLiteral("30 seconds")));
    QTest::qWait(1500);
    QCOMPARE(note->isVisible(), isTold);
    QVERIFY(note->text().contains(QStringLiteral("ANAF")));
}

SANDBOXED_TEST_MAIN(TestCodeWindow)
#include "test_codewindow.moc"
