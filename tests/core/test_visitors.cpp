// SPDX-License-Identifier: GPL-3.0-or-later
//
// How well the app knows the programs that use the module. The lines in the log
// are in test_headless.py, and those about real browsers in tests/e2e.
#include "requester.h"
#include "sandbox.h"
#include "visitors.h"

#include <QFile>
#include <QProcess>

#include <ctime>
#include <unistd.h>

using namespace vtoken;
using namespace Qt::StringLiterals;

class VisitorsTest : public QObject
{
    Q_OBJECT

private:
    static inline QtMessageHandler s_print = nullptr;
    static inline int s_newcomers = 0; ///< that the log speaks of
    static inline QString s_newcomer;  ///< what it says of the last one

    const ProcessId m_me = ProcessId::of(getpid());
    /// It had our pid before us.
    const ProcessId m_ended = {.pid = m_me.pid, .startedAt = m_me.startedAt - 1};

private Q_SLOTS:
    void initTestCase()
    {
        s_print = qInstallMessageHandler([](QtMsgType type, const QMessageLogContext &context, const QString &text) {
            if (text.endsWith(u"has loaded the module")) {
                ++s_newcomers;
                s_newcomer = text;
            }
            s_print(type, context, text);
        });
    }

    void init() { s_newcomers = 0; }

    void name_data()
    {
        QTest::addColumn<QString>("executable");
        QTest::addColumn<QString>("name");
        QTest::newRow("from the distribution") << u"/usr/lib/firefox/firefox"_s << u"Firefox"_s;
        QTest::newRow("from Snap") << u"/snap/firefox/7300/usr/lib/firefox/firefox"_s << u"Firefox"_s;
        const QString chromium = u"/snap/chromium/3390/usr/lib/chromium-browser/chrome"_s;
        QTest::newRow("Chromium from Snap") << chromium << u"Chromium"_s;
        QTest::newRow("Snap on other distributions") << u"/var/lib/snapd"_s + chromium << u"Chromium"_s;
        QTest::newRow("in the user's folder of a snap") << u"/home/test/snap/code/common/chrome"_s << u"Google Chrome"_s;
        QTest::newRow("unknown") << u"/opt/signer/some-signer"_s << u"some-signer"_s;
        QTest::newRow("path is hidden") << u"firefox"_s << u"Firefox"_s;
    }

    void name()
    {
        QFETCH(const QString, executable);
        QTEST(describeProgram(executable).name, "name");
    }

    void sameProcess()
    {
        Visitors visitors;
        for (int i = 0; i < 3; ++i)
            visitors.hasAsked(ProcessId::of(getpid()));
        QCOMPARE(s_newcomers, 1);
    }

    void samePid()
    {
        Visitors visitors;
        visitors.hasAsked(m_ended);
        visitors.hasAsked(m_me);
        QCOMPARE(s_newcomers, 2);
    }

    /// Or there would be more and more of them.
    void endedProcessesAreForgotten()
    {
        Visitors visitors;
        visitors.hasAsked(m_me);
        visitors.hasAsked(m_ended);
        visitors.hasAsked({.pid = getppid(), .startedAt = 1});
        s_newcomers = 0;
        visitors.hasAsked(m_me);
        QCOMPARE(s_newcomers, 0);
        visitors.hasAsked(m_ended);
        QCOMPARE(s_newcomers, 1);
    }

    /// A program could start one process after the other until there is nothing else in the log.
    void manyProcesses()
    {
        CoreOptions options;
        options.rateLimit = 3;
        options.ratePeriod = std::chrono::milliseconds(500);
        Visitors visitors(options);
        for (quint64 startedAt = 1; startedAt <= 10; ++startedAt)
            visitors.hasAsked({.pid = m_me.pid, .startedAt = startedAt});
        QCOMPARE(s_newcomers, 3);
        visitors.hasAsked({.pid = getppid(), .startedAt = 1}); // of another program
        QCOMPARE(s_newcomers, 4);
        QTest::qWait(500);
        visitors.hasAsked(m_me);
        QCOMPARE(s_newcomers, 5);
    }

    /// As in the popup, whatever its file is called.
    void nameInsideOfASnap()
    {
        Visitors visitors;
        visitors.hasAsked(m_me, &snaps::browsers[0]);
        QCOMPARE(s_newcomer, u"Brave, process %1: has loaded the module"_s.arg(getpid()));
    }

    void startTime_data()
    {
        QTest::addColumn<QString>("name");
        QTest::newRow("ordinary name") << u"brave"_s;
        QTest::newRow("name like the text around it") << u"a) S 1 (b) R 2"_s;
        QTest::newRow("name with a line break") << u"a)\nb"_s;
    }
    void startTime()
    {
        QFETCH(const QString, name);
        const QTemporaryDir dir;
        QVERIFY(QFile::copy(QStringLiteral(TEST_FAKE_PROGRAM), dir.filePath(name)));
        QProcess program;
        program.start(dir.filePath(name), {u"/no/socket"_s});
        QVERIFY(program.waitForStarted());

        const ProcessId process = ProcessId::of(pid_t(program.processId()));
        QVERIFY(process.isRunning());
        timespec now = {};
        QCOMPARE(clock_gettime(CLOCK_BOOTTIME, &now), 0);
        const qint64 age = now.tv_sec - qint64(process.startedAt) / sysconf(_SC_CLK_TCK);
        QVERIFY2(age >= 0 && age < 60, qPrintable(u"%1 seconds"_s.arg(age)));

        program.kill();
        QVERIFY(program.waitForFinished());
        QVERIFY(!process.isRunning());
        QCOMPARE(ProcessId::of(process.pid).startedAt, 0u);
    }
};

int main(int argc, char *argv[])
{
    return runTest<VisitorsTest>(argc, argv);
}

#include "test_visitors.moc"
