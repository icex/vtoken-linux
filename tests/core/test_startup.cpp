// SPDX-License-Identifier: GPL-3.0-or-later
//
// The log file, and what else has to happen before anything secret is around.
#include "log.h"
#include "sandbox.h"
#include "startup.h"

#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>

#include <sys/resource.h>
#include <sys/stat.h>

#include <thread>
#include <vector>

using namespace vtoken;
using namespace Qt::StringLiterals;

Q_LOGGING_CATEGORY(lcWindows, "vtoken.app")
Q_LOGGING_CATEGORY(lcLibrary, "kf.some.library")

namespace {

int mode(const QString &path)
{
    struct stat info = {};
    return stat(QFile::encodeName(path).constData(), &info) == 0 ? info.st_mode & 07777 : -1;
}

} // namespace

class StartupTest : public QObject
{
    Q_OBJECT

private:
    const QString m_path = Sandbox::state() + u"/vtoken/vtoken.log"_s;

    QString lastLine() const { return QString::fromUtf8(Sandbox::read(m_path)).section(u'\n', -2, -2); }

private Q_SLOTS:
    void initTestCase() { prepareProcess(); }

    void noCoreDumps()
    {
        rlimit limit = {0, 0};
        QCOMPARE(getrlimit(RLIMIT_CORE, &limit), 0);
        QCOMPARE(limit.rlim_cur, rlim_t(1)); // which the kernel takes for "never", 0 is not enough
        QCOMPARE(limit.rlim_max, rlim_t(1)); // it cannot be turned on again
    }

    void file()
    {
        QCOMPARE(logFilePath(), m_path);
        QCOMPARE(mode(m_path), 0600);
        QCOMPARE(mode(QFileInfo(m_path).path()), 0700);
        QVERIFY(lastLine().contains(u" info vtoken.core: vTOKEN "_s));
    }

    void relativeStateDirectory()
    {
        // The XDG specification says to ignore it.
        const QByteArray before = qgetenv("XDG_STATE_HOME");
        qputenv("XDG_STATE_HOME", "somewhere");
        const QString path = logFilePath();
        qputenv("XDG_STATE_HOME", before);
        QCOMPARE(path, QDir::homePath() + u"/.local/state/vtoken/vtoken.log"_s);
    }

    void line()
    {
        qCInfo(lcWindows, "Ștefan clicked");
        static const QRegularExpression format(
            u"^\\d{4}-\\d\\d-\\d\\d \\d\\d:\\d\\d:\\d\\d\\.\\d{3} info vtoken\\.app: Ștefan clicked$"_s);
        QVERIFY2(format.match(lastLine()).hasMatch(), qPrintable(lastLine()));
    }

    /// The name of the user is in it, and people send logs to others.
    void homeDirectory()
    {
        const QString home = QDir::homePath();
        qCInfo(lcWindows).noquote() << "Cannot read" << home + u"/a/file:"_s << home + u"2/b"_s << home;
        QVERIFY2(lastLine().endsWith(u": Cannot read ~/a/file: "_s + home + u"2/b ~"_s), qPrintable(lastLine()));
    }

    void otherCategories()
    {
        const QString before = lastLine();
        qCInfo(lcLibrary, "chatter");
        QCOMPARE(lastLine(), before);
        // stderr must not get more than the file.
        QTest::ignoreMessage(QtWarningMsg, "https://websign.ro/x?<26 characters> failed");
        qCWarning(lcLibrary, "https://websign.ro/x?token=eyJhbGciOiJSUzI1NiJ9 failed");
        QVERIFY(lastLine().endsWith(u"warning kf.some.library: https://websign.ro/x?<26 characters> failed"_s));
        QTest::ignoreMessage(QtWarningMsg, "<6 characters>");
        qWarning("123456"); // without any category
        QVERIFY(lastLine().endsWith(u"warning default: <6 characters>"_s));
    }

    void rotation()
    {
        // From several threads, as Qt's own warnings may come.
        const QString text(1000, u'x');
        constexpr int threadCount = 4;
        constexpr int linesEach = 400; // more than one MiB, less than two
        std::vector<std::thread> threads;
        for (int i = 0; i < threadCount; ++i) {
            threads.emplace_back([&text] {
                for (int line = 0; line < linesEach; ++line)
                    qCInfo(lcWindows).noquote() << text;
            });
        }
        for (std::thread &thread : threads)
            thread.join();

        const QByteArray older = Sandbox::read(m_path + u".1"_s);
        const QByteArray newer = Sandbox::read(m_path);
        QVERIFY(older.size() > 1024 * 1024 - 2000 && older.size() <= 1024 * 1024);
        QVERIFY(older.endsWith('\n'));
        QCOMPARE(mode(m_path + u".1"_s), 0600);
        QCOMPARE(mode(m_path), 0600);
        QCOMPARE((older + newer).count("info vtoken.app: " + text.toUtf8() + '\n'), threadCount * linesEach);
    }

    void rotatedByAnotherProcess()
    {
        QVERIFY(QFile::remove(m_path + u".1"_s));
        QVERIFY(QFile::rename(m_path, m_path + u".1"_s));
        qCInfo(lcWindows, "after that");
        QVERIFY(lastLine().endsWith(u"after that"_s));
        QCOMPARE(mode(m_path), 0600);
    }
};

int main(int argc, char *argv[])
{
    return runTest<StartupTest>(argc, argv);
}

#include "test_startup.moc"
