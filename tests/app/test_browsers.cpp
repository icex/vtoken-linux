// SPDX-License-Identifier: GPL-3.0-or-later
//
// Connecting browsers: how vtoken-setup is run, and the dialog on top of it.
#include "browsersdialog.h"
#include "fakeinstallation.h"
#include "paths.h"
#include "sandbox.h"
#include "setuptool.h"

#include <QClipboard>
#include <QLabel>
#include <QPushButton>
#include <QSignalSpy>
#include <QTest>

#include <memory>
#include <sys/resource.h>

using namespace vtoken;

namespace {

const QString Chromium = QStringLiteral("chromium");
const QString Firefox = QStringLiteral("firefox");

} // namespace

class TestBrowsers : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase();
    void init();
    void cleanup();

    void readsTheStatus();
    void knowsWhenNothingIsConnected_data();
    void knowsWhenNothingIsConnected();
    void doesOneThingAfterTheOther();
    void reportsWhatWentWrong_data();
    void reportsWhatWentWrong();
    void reportsAMissingProgram();
    void doesNotInterruptAChangeWhenTheAppExits();

    void changesNothingWithoutAClick();
    void connectsAndDisconnects();
    void offersToReplaceAnotherCopy();
    void explainsTheExtension();
    void showsAProblemUntilTheNextTry();
    void warnsAboutAMissingModule();
    void mentionsBrowsersThatCannotBeConnected();
    void staysAsLargeAsItsContent();

private:
    void openDialog();
    QPushButton *button(const QString &name) const { return m_dialog->findChild<QPushButton *>(name); }
    QLabel *problem() const { return m_dialog->findChild<QLabel *>(QStringLiteral("browsersProblem")); }

    std::unique_ptr<FakeInstallation> m_installation;
    std::unique_ptr<SetupTool> m_setup;
    std::unique_ptr<BrowsersDialog> m_dialog;
};

void TestBrowsers::initTestCase()
{
    // One program below crashes on purpose. That is no news for whoever collects
    // the system's crash reports; 1 is the kernel's special value for "never".
    const rlimit none = {1, 1};
    QCOMPARE(setrlimit(RLIMIT_CORE, &none), 0);
}

void TestBrowsers::init()
{
    m_installation = std::make_unique<FakeInstallation>();
    m_setup = std::make_unique<SetupTool>();
}

void TestBrowsers::cleanup()
{
    m_dialog.reset();
    m_setup.reset();
    m_installation.reset();
}

void TestBrowsers::openDialog()
{
    m_dialog = std::make_unique<BrowsersDialog>(*m_setup);
    m_dialog->show();
    QTRY_VERIFY(!m_setup->isBusy());
}

void TestBrowsers::readsTheStatus()
{
    m_installation->setStatus(someConnected());
    QVERIFY(!m_setup->status());
    m_setup->refresh();
    QVERIFY(m_setup->isBusy());
    QTRY_VERIFY(!m_setup->isBusy());
    QVERIFY(m_setup->status());
    const SetupTool::Status &status = *m_setup->status();
    QVERIFY(status.moduleExists);
    QVERIFY(!status.autostart);
    QCOMPARE(status.targets.size(), 3);
    QCOMPARE(status.targets.at(1).id, Firefox);
    QCOMPARE(status.targets.at(1).name, QStringLiteral("Firefox"));
    QVERIFY(status.targets.at(1).connected);
    QVERIFY(status.targets.at(1).outdated);
    QVERIFY(!status.targets.at(1).isExtension);
    QVERIFY(status.targets.at(2).isExtension);
    QCOMPARE(status.targets.at(2).folder, QStringLiteral("/home/ion/.local/share/vtoken/extension"));
}

void TestBrowsers::knowsWhenNothingIsConnected_data()
{
    QTest::addColumn<QByteArray>("status");
    QTest::addColumn<bool>("isNothingConnected");
    const QByteArray outdated =
        nothingConnected().replace("\"connected\": false, \"outdated\": false", "\"connected\": true, \"outdated\": true");
    const QByteArray onlyExtension =
        someConnected().replace("\"kind\": \"nss\", \"paths\": [], \"connected\": true",
                                "\"kind\": \"nss\", \"paths\": [], \"connected\": false");
    QTest::newRow("nothing") << nothingConnected() << true;
    QTest::newRow("a browser") << someConnected() << false;
    QTest::newRow("only another copy") << outdated << true;
    QTest::newRow("only the PDF button") << onlyExtension << true;
}

void TestBrowsers::knowsWhenNothingIsConnected()
{
    QFETCH(QByteArray, status);
    QFETCH(bool, isNothingConnected);
    QVERIFY(!m_setup->isNothingConnected()); // nobody knows yet
    m_installation->setStatus(status);
    m_setup->refresh();
    QTRY_VERIFY(!m_setup->isBusy());
    QCOMPARE(m_setup->isNothingConnected(), isNothingConnected);
}

void TestBrowsers::doesOneThingAfterTheOther()
{
    m_setup->connectTarget(Chromium);
    m_setup->setAutostart(true);
    m_setup->disconnectTarget(Chromium);
    QTRY_VERIFY(!m_setup->isBusy());
    QCOMPARE(m_installation->takeCalls(),
             (QStringList{QStringLiteral("connect chromium"), QStringLiteral("status --json"),
                          QStringLiteral("autostart on"), QStringLiteral("status --json"),
                          QStringLiteral("disconnect chromium"), QStringLiteral("status --json")}));
    QVERIFY(m_setup->status()->autostart);
}

void TestBrowsers::reportsWhatWentWrong_data()
{
    QTest::addColumn<QByteArray>("script");
    QTest::addColumn<QString>("message");
    QTest::newRow("with a reason") << QByteArray("echo 'modutil says no' >&2; exit 1") << "modutil says no";
    QTest::newRow("without a reason") << QByteArray("exit 3") << "exit status 3";
    QTest::newRow("crash") << QByteArray("kill -SEGV $$") << "has crashed";
    QTest::newRow("nonsense") << QByteArray("echo '{\"targets\": 7}'") << "does not understand";
}

void TestBrowsers::reportsWhatWentWrong()
{
    QFETCH(QByteArray, script);
    QFETCH(QString, message);
    m_installation->addProgram(QStringLiteral("vtoken-setup"), script);
    QSignalSpy failed(m_setup.get(), &SetupTool::failed);
    m_setup->refresh();
    QTRY_VERIFY(!m_setup->isBusy());
    QCOMPARE(failed.count(), 1);
    QCOMPARE(failed.first().first().value<SetupTool::Command>(), SetupTool::Command::Status);
    const QString reason = failed.first().last().toString();
    QVERIFY2(reason.contains(message), qPrintable(reason));
    QVERIFY(!m_setup->status());
}

void TestBrowsers::reportsAMissingProgram()
{
    QVERIFY(QFile::remove(paths::program(QStringLiteral("vtoken-setup"))));
    QSignalSpy failed(m_setup.get(), &SetupTool::failed);
    m_setup->connectTarget(Chromium);
    QTRY_VERIFY(!m_setup->isBusy());
    QCOMPARE(failed.count(), 2); // connecting, and looking what has come of it
    QVERIFY(failed.first().last().toString().contains(QStringLiteral("cannot be started")));
}

void TestBrowsers::doesNotInterruptAChangeWhenTheAppExits()
{
    m_installation->addProgram(QStringLiteral("vtoken-setup"), "sleep 0.3; touch \"$0.done\"");
    m_setup->connectTarget(Chromium);
    m_setup.reset();
    QVERIFY(QFile::exists(paths::program(QStringLiteral("vtoken-setup.done"))));
}

void TestBrowsers::changesNothingWithoutAClick()
{
    openDialog();
    QCOMPARE(m_installation->takeCalls(), QStringList{QStringLiteral("status --json")});
}

void TestBrowsers::connectsAndDisconnects()
{
    openDialog();
    m_installation->takeCalls();
    QPushButton *connectFirefox = button(QStringLiteral("connect:") + Firefox);
    QVERIFY(connectFirefox);
    connectFirefox->click();
    QVERIFY(!button(QStringLiteral("connect:chromium"))->isEnabled()); // one thing at a time
    QTRY_VERIFY(!m_setup->isBusy());
    QVERIFY(button(QStringLiteral("connect:chromium"))->isEnabled());

    QPushButton *disconnectFirefox = button(QStringLiteral("disconnect:") + Firefox);
    QVERIFY(disconnectFirefox);
    disconnectFirefox->click();
    QTRY_VERIFY(!m_setup->isBusy());
    QVERIFY(button(QStringLiteral("connect:") + Firefox));
    QCOMPARE(m_installation->takeCalls(),
             (QStringList{QStringLiteral("connect ") + Firefox, QStringLiteral("status --json"),
                          QStringLiteral("disconnect ") + Firefox, QStringLiteral("status --json")}));
}

void TestBrowsers::offersToReplaceAnotherCopy()
{
    m_installation->setStatus(someConnected());
    openDialog();
    m_installation->takeCalls();
    QPushButton *connectFirefox = button(QStringLiteral("connect:") + Firefox);
    QVERIFY(connectFirefox);
    connectFirefox->click();
    QTRY_VERIFY(!m_setup->isBusy());
    QCOMPARE(m_installation->takeCalls().first(), QStringLiteral("connect ") + Firefox);
    QVERIFY(button(QStringLiteral("disconnect:") + Firefox));
}

/// The browser does not let anybody else load the extension.
void TestBrowsers::explainsTheExtension()
{
    openDialog();
    const auto findCopyButton = [this]() -> QPushButton * {
        const QList<QPushButton *> buttons = m_dialog->findChildren<QPushButton *>();
        for (QPushButton *candidate : buttons) {
            if (candidate->isVisible() && candidate->text() == QStringLiteral("Copy the folder's path"))
                return candidate;
        }
        return nullptr;
    };
    QVERIFY(!findCopyButton());

    button(QStringLiteral("connect:extension"))->click();
    QTRY_VERIFY(!m_setup->isBusy());
    QVERIFY(findCopyButton());
    findCopyButton()->click();
    QCOMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("/home/ion/.local/share/vtoken/extension"));
}

void TestBrowsers::showsAProblemUntilTheNextTry()
{
    m_installation->setComplaint("modutil: Firefox is running");
    openDialog();
    QVERIFY(!problem()->isVisible());
    button(QStringLiteral("connect:") + Firefox)->click();
    QTRY_VERIFY(!m_setup->isBusy());
    QVERIFY(problem()->isVisible());
    QCOMPARE(problem()->text(), QStringLiteral("modutil: Firefox is running"));
    QVERIFY(button(QStringLiteral("connect:") + Firefox)->isEnabled());

    button(QStringLiteral("connect:") + Firefox)->click();
    QVERIFY(!problem()->isVisible());
    QTRY_VERIFY(!m_setup->isBusy());
}

void TestBrowsers::warnsAboutAMissingModule()
{
    m_installation->setStatus(nothingConnected().replace("\"moduleExists\": true", "\"moduleExists\": false"));
    openDialog();
    QVERIFY(problem()->isVisible());
    QVERIFY(problem()->text().contains(QStringLiteral("install vTOKEN again")));
    QVERIFY(!button(QStringLiteral("connect:chromium"))->isEnabled());
}

void TestBrowsers::mentionsBrowsersThatCannotBeConnected()
{
    openDialog();
    const auto *text = m_dialog->findChild<QLabel *>(QStringLiteral("sandboxedText"));
    QVERIFY(!text->isVisible());
    m_installation->setStatus(R"({"moduleExists": true, "targets": [], "sandboxed": [
        {"name": "Brave", "system": "Flatpak"}, {"name": "Firefox", "system": "Snap"}]})");
    m_setup->refresh();
    QTRY_VERIFY(!m_setup->isBusy());
    QVERIFY(text->isVisible());
    QVERIFY(text->text().startsWith(QStringLiteral("Brave from Flatpak cannot be connected.")));
    QVERIFY(text->text().contains(QStringLiteral("\nFirefox from Snap cannot be connected.")));
}

/// On Wayland the desktop can answer with a size that is out of date.
void TestBrowsers::staysAsLargeAsItsContent()
{
    openDialog();
    const QSize size = m_dialog->size();
    m_dialog->windowHandle()->resize(size - QSize(0, 40));
    QTRY_COMPARE(m_dialog->height(), size.height() - 40);
    QTRY_COMPARE(m_dialog->size(), size);
}

SANDBOXED_TEST_MAIN(TestBrowsers)
#include "test_browsers.moc"
