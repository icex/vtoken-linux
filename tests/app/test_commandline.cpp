// SPDX-License-Identifier: GPL-3.0-or-later
//
// What a second start of vtoken asks the first one for. How a program reads
// its own command line is tested in test_program.py.
#include "commandline.h"

#include <QTest>

using namespace vtoken;
using Action = Command::Action;

class TestCommandLine : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void readsCommands_data();
    void readsCommands();
};

void TestCommandLine::readsCommands_data()
{
    QTest::addColumn<QStringList>("arguments");
    QTest::addColumn<Action>("action");
    QTest::addColumn<QString>("file");
    const QString program = QStringLiteral("vtoken");
    QTest::newRow("click on the app") << QStringList{program} << Action::ShowWindow << "";
    QTest::newRow("D-Bus activation") << QStringList() << Action::ShowWindow << "";
    QTest::newRow("autostart") << QStringList{program, QStringLiteral("--background")} << Action::StayInBackground << "";
    QTest::newRow("sign in") << QStringList{program, QStringLiteral("--sign-in")} << Action::SignIn << "";
    QTest::newRow("browsers") << QStringList{program, QStringLiteral("--connect-browsers")} << Action::ConnectBrowsers
                              << "";
    QTest::newRow("some PDF") << QStringList{program, QStringLiteral("--sign-pdf")} << Action::SignPdf << "";
    QTest::newRow("PDF here") << QStringList{program, QStringLiteral("--sign-pdf"), QStringLiteral("a b.pdf")}
                              << Action::SignPdf << "/home/ion/Documente/a b.pdf";
    QTest::newRow("PDF elsewhere") << QStringList{program, QStringLiteral("--sign-pdf"), QStringLiteral("/tmp/ș.pdf")}
                                   << Action::SignPdf << "/tmp/ș.pdf";
}

void TestCommandLine::readsCommands()
{
    QFETCH(QStringList, arguments);
    QFETCH(Action, action);
    QFETCH(QString, file);
    const Command command = readCommandLine(arguments, QStringLiteral("/home/ion/Documente"));
    QCOMPARE(command.action, action);
    QCOMPARE(command.file, file);
}

QTEST_GUILESS_MAIN(TestCommandLine)
#include "test_commandline.moc"
