// SPDX-License-Identifier: GPL-3.0-or-later
//
// Choosing a language. The catalogue fr.po in this directory translates a few
// texts to "fr: …".
#include "browsersdialog.h"
#include "codewindow.h"
#include "fakeagent.h"
#include "fakeinstallation.h"
#include "language.h"
#include "loginwindow.h"
#include "sandbox.h"
#include "setuptool.h"

#include <KLocalizedString>

#include <QComboBox>
#include <QDateTime>
#include <QLabel>
#include <QPushButton>
#include <QTest>

#include <clocale>

using namespace vtoken;

class TestLanguage : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase();
    void init();

    void followsTheDesktop();
    void remembersTheChoice();
    void ignoresAnUnknownChoice();
    void changesAllWindowsAtOnce();
    void writesDates_data();
    void writesDates();

private:
    static QString settingsFile() { return qEnvironmentVariable("XDG_CONFIG_HOME") + QStringLiteral("/vtokenrc"); }
    static QByteArray settings()
    {
        QFile file(settingsFile());
        return file.open(QFile::ReadOnly) ? file.readAll() : QByteArray();
    }
    static void setSettings(const QByteArray &content)
    {
        QFile file(settingsFile());
        QVERIFY(file.open(QFile::WriteOnly) && file.write(content) == content.size());
    }
};

void TestLanguage::initTestCase()
{
    KLocalizedString::setApplicationDomain("vtoken");
    KLocalizedString::addDomainLocaleDir("vtoken", QStringLiteral(TEST_LOCALE_DIR));
}

void TestLanguage::init()
{
    QFile::remove(settingsFile());
    KLocalizedString::clearLanguages();
}

void TestLanguage::followsTheDesktop()
{
    language::load();
    QCOMPARE(language::current(), QStringLiteral("ro")); // see main() below
}

void TestLanguage::remembersTheChoice()
{
    setSettings("[Session]\nClientId=7\n");
    language::choose(QStringLiteral("sq"));
    QCOMPARE(language::current(), QStringLiteral("sq"));
    QVERIFY2(settings().contains("Language=sq"), settings());
    QVERIFY2(settings().contains("ClientId=7"), settings()); // the core's

    KLocalizedString::clearLanguages(); // as after a new start
    language::load();
    QCOMPARE(language::current(), QStringLiteral("sq"));
}

void TestLanguage::ignoresAnUnknownChoice()
{
    setSettings("[General]\nLanguage=tlh\n");
    QTest::ignoreMessage(QtWarningMsg, "vtokenrc asks for the unknown language \"tlh\", so the desktop's is used");
    language::load();
    QCOMPARE(language::current(), QStringLiteral("ro"));
}

void TestLanguage::changesAllWindowsAtOnce()
{
    if (!setlocale(LC_MESSAGES, "en_US.UTF-8"))
        QSKIP("gettext does not translate in the C locale, and the locale en_US.UTF-8 is not installed");
    language::choose(QStringLiteral("en"));

    const FakeInstallation installation;
    FakeAgent agent;
    SetupTool setup;
    LoginWindow loginWindow(agent, setup);
    loginWindow.show();
    CodeWindow codeWindow(agent); // hidden
    agent.setPrompt(examplePrompt());
    codeWindow.hide();
    BrowsersDialog browsersDialog(setup); // has never been shown

    const auto *signIn = loginWindow.findChild<QPushButton *>(QStringLiteral("signInButton"));
    const auto *instruction = codeWindow.findChild<QLabel *>(QStringLiteral("instructionText"));
    QCOMPARE(signIn->text(), QStringLiteral("Sign in"));

    auto *box = loginWindow.findChild<QComboBox *>(QStringLiteral("languageBox"));
    QStringList names;
    for (int i = 0; i < box->count(); ++i)
        names << box->itemText(i);
    QCOMPARE(names, (QStringList{QStringLiteral("English"), QStringLiteral("Română"), QStringLiteral("Français"),
                                 QStringLiteral("Shqip")}));

    QTest::keyClick(box, Qt::Key_F);
    QCOMPARE(box->currentText(), QStringLiteral("Français"));
    QTRY_COMPARE(signIn->text(), QStringLiteral("fr: Sign in"));
    QCOMPARE(instruction->text(), QStringLiteral("fr: Enter the 6-digit code that your authenticator app shows now."));
    QCOMPARE(browsersDialog.windowTitle(), QStringLiteral("fr: Connect browsers"));
    QVERIFY2(settings().contains("Language=fr"), settings());

    QTest::keyClick(box, Qt::Key_Home);
    QTRY_COMPARE(signIn->text(), QStringLiteral("Sign in"));
    QCOMPARE(browsersDialog.windowTitle(), QStringLiteral("Connect browsers"));
}

void TestLanguage::writesDates_data()
{
    QTest::addColumn<QString>("code");
    QTest::addColumn<QString>("expected");
    QTest::newRow("en") << "en" << "1 March 2027";
    QTest::newRow("ro") << "ro" << "1 martie 2027";
    QTest::newRow("fr") << "fr" << "1 mars 2027";
    QTest::newRow("sq") << "sq" << "1 mars 2027";
}

void TestLanguage::writesDates()
{
    QFETCH(QString, code);
    QFETCH(QString, expected);
    language::choose(code);
    QCOMPARE(language::dayText(QDateTime(QDate(2027, 3, 1), QTime(12, 0))), expected);
}

int main(int argc, char *argv[])
{
    const Sandbox sandbox;
    qputenv("LANGUAGE", "ro:de"); // the desktop's
    QApplication app(argc, argv);
    TestLanguage test;
    return QTest::qExec(&test, argc, argv);
}
#include "test_language.moc"
