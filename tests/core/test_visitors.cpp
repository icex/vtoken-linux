// SPDX-License-Identifier: GPL-3.0-or-later
//
// How well the app knows the programs that use the module. The lines in the log
// are in test_headless.py, and those about real browsers in tests/e2e.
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

    const ProcessId m_me = ProcessId::of(getpid());
    /// It had our pid before us.
    const ProcessId m_ended = {.pid = m_me.pid, .startedAt = m_me.startedAt - 1};

private Q_SLOTS:
    void initTestCase()
    {
        s_print = qInstallMessageHandler([](QtMsgType type, const QMessageLogContext &context, const QString &text) {
            if (text.endsWith(u"has loaded the module"))
                ++s_newcomers;
            s_print(type, context, text);
        });
    }

    void init() { s_newcomers = 0; }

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
