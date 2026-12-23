// SPDX-License-Identifier: GPL-3.0-or-later
//
// What cannot be reached from outside in reasonable time: rules that depend on
// the clock, and saving files when something is in the way.
#include "accessguard.h"
#include "certificatename.h"
#include "filenames.h"
#include "http.h"
#include "lifetime.h"
#include "peer.h"

#include <QDir>
#include <QTemporaryDir>
#include <QTest>

#include <arpa/inet.h>
#include <csignal>
#include <set>
#include <sys/resource.h>
#include <sys/stat.h>
#include <thread>

using namespace vtoken::sign;
using namespace std::chrono_literals;
using namespace Qt::StringLiterals;

namespace {

/// Limits the size of files that this process may write.
class FileSizeLimit
{
public:
    explicit FileSizeLimit(rlim_t bytes)
    {
        getrlimit(RLIMIT_FSIZE, &m_before);
        m_signal = std::signal(SIGXFSZ, SIG_IGN);
        const rlimit limit{bytes, m_before.rlim_max};
        setrlimit(RLIMIT_FSIZE, &limit);
    }
    ~FileSizeLimit()
    {
        setrlimit(RLIMIT_FSIZE, &m_before);
        std::signal(SIGXFSZ, m_signal);
    }
    FileSizeLimit(const FileSizeLimit &) = delete;
    FileSizeLimit &operator=(const FileSizeLimit &) = delete;

private:
    rlimit m_before{};
    sighandler_t m_signal = nullptr;
};

} // namespace

class TestParts : public QObject
{
    Q_OBJECT

private:
    /// A folder with the document, and the only place that is written to.
    struct Folder {
        QTemporaryDir directory;
        QString original = path(u"contract.pdf"_s);

        Folder() { write(u"contract.pdf"_s, "the original"); }
        QString path(const QString &name) const { return directory.filePath(name); }
        void write(const QString &name, const QByteArray &content) const
        {
            QFile file(path(name));
            QVERIFY(file.open(QIODevice::WriteOnly) && file.write(content) == content.size());
        }
        QByteArray read(const QString &name) const
        {
            QFile file(path(name));
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        }
        QStringList names() const
        {
            return QDir(directory.path()).entryList(QDir::Files | QDir::System, QDir::Name);
        }
        mode_t mode(const QString &file) const
        {
            struct stat info{};
            stat(QFile::encodeName(file).constData(), &info);
            return info.st_mode & 0777;
        }
    };

private Q_SLOTS:
    void launchCodeExpires();
    void ownersOfConnections();
    void namesFromCertificates();
    void serverOutlivesAnIdlePageByTenMinutes();
    void serverEndsSoonAfterTheGoodbye();
    void aReloadIsNoGoodbye_data();
    void aReloadIsNoGoodbye();
    void everyTabHasToSayGoodbye();
    void aSignatureKeepsTheServerAlive();
    void namesOfSignedCopies_data();
    void namesOfSignedCopies();
    void longNamesStillFitTheFileSystem();
    void savingNeverOverwrites();
    void savingAtTheSameTime();
    void copiesAreAsPrivateAsTheOriginal();
    void failedSavingLeavesNothing();
};

void TestParts::launchCodeExpires()
{
    AccessGuard::Clock::time_point now;
    AccessGuard guard(1234, [&now] { return now; });
    const QByteArray code = guard.launchUrl().section(u'#', 1).toLatin1();

    now += 2min;
    QVERIFY_THROWS_EXCEPTION(HttpError, guard.openSession(code));
    now -= 1ms;
    QVERIFY(!guard.openSession(code).isEmpty());
}

void TestParts::namesFromCertificates()
{
    QCOMPARE(withoutEscapes(u"Ștefan Țăranu"_s), u"Ștefan Țăranu"_s);
    QCOMPARE(withoutEscapes(u"SC \\\"Casa\\\" SRL"_s), u"SC \"Casa\" SRL"_s);
    QCOMPARE(withoutEscapes(u"a\\\\\\\"b"_s), u"a\\\"b"_s);
    QCOMPARE(withoutEscapes(u"a\\,b\\"_s), u"a\\,b\\"_s);
}

void TestParts::ownersOfConnections()
{
    const auto address = [](const char *ip, quint16 port) {
        sockaddr_in result{};
        result.sin_family = AF_INET;
        result.sin_port = htons(port);
        inet_pton(AF_INET, ip, &result.sin_addr);
        return result;
    };
    const sockaddr_in server = address("127.0.0.1", 0x9E97);
    // Lines as Linux writes them on a little-endian computer, the wrong way
    // round for others, which is what inTable() is there for.
    if constexpr (Q_BYTE_ORDER != Q_LITTLE_ENDIAN)
        QSKIP("The table below is from another kind of computer");
    const QByteArray table =
        "  sl  local_address rem_address   st tx_queue rx_queue tr tm->when retrnsmt   uid  timeout inode\n"
        "   0: 0100007F:9E97 00000000:0000 0A 00000000:00000000 00:00000000 00000000  1000        0 27851 1 0 100 0 0 10 0\n"
        "   1: 0100007F:9E97 0100007F:D431 01 00000000:00000000 00:00000000 00000000  1000        0 27852 1 0 20 4 30 10 -1\n"
        "   2: 0100007F:D431 0100007F:9E97 01 00000000:00000000 02:000001D6 00000000  1001        0 27853 2 0 20 4 30 10 -1\n"
        "   3: 0100007F:00D4 0100007F:9E97 01 00000000:00000000 02:000001D6 00000000     0        0 27854 2 0 20 4 30 10 -1\n"
        "   4: 0200007F:D432 0100007F:9E97 01 00000000:00000000 02:000001D6 00000000  1002        0 27855 2 0 20 4 30 10 -1\n"
        "   5: 0000000000000000FFFF00000100007F:D433 0000000000000000FFFF00000100007F:9E97 01 00000000:00000000 "
        "00:00000000 00000000  1003        0 27856 1 0 20 4 30 10 -1\n"
        "   6: 0100007F:D434 0100007F:9E97 01 00000000";
    QCOMPARE(ownerOfConnection(table, address("127.0.0.1", 0xD431), server), std::optional<uid_t>(1001));
    QCOMPARE(ownerOfConnection(table, server, address("127.0.0.1", 0xD431)), std::optional<uid_t>(1000));
    QCOMPARE(ownerOfConnection(table, address("127.0.0.1", 0xD4), server), std::optional<uid_t>(0));
    QCOMPARE(ownerOfConnection(table, address("127.0.0.2", 0xD432), server), std::optional<uid_t>(1002));
    QCOMPARE(ownerOfConnection(table, address("127.0.0.1", 0xD433), server), std::optional<uid_t>(1003));
    QCOMPARE(ownerOfConnection(table, address("127.0.0.1", 0xD432), server), std::nullopt);
    QCOMPARE(ownerOfConnection(table, address("127.0.0.1", 0xD434), server), std::nullopt); // half a line
    QCOMPARE(ownerOfConnection(QByteArray(), server, server), std::nullopt);
}

void TestParts::serverOutlivesAnIdlePageByTenMinutes()
{
    Lifetime::Clock::time_point now;
    Lifetime lifetime(now);
    QVERIFY(!lifetime.isOver(now + 10min - 1ms));
    QVERIFY(lifetime.isOver(now + 10min));

    now += 5min;
    lifetime.requestReceived(now);
    QVERIFY(!lifetime.isOver(now + 10min - 1ms));
    QVERIFY(lifetime.isOver(now + 10min));
}

void TestParts::serverEndsSoonAfterTheGoodbye()
{
    const Lifetime::Clock::time_point now;
    Lifetime lifetime(now);
    lifetime.pageOpened(now);
    lifetime.pageClosed(now);
    QVERIFY(!lifetime.isOver(now + 15s - 1ms));
    QVERIFY(lifetime.isOver(now + 15s));

    // The browser had kept the page and shows it again.
    lifetime.requestReceived(now + 10s);
    QVERIFY(!lifetime.isOver(now + 1min));
}

void TestParts::aReloadIsNoGoodbye_data()
{
    QTest::addColumn<bool>("goodbyeFirst");
    QTest::newRow("the old page says goodbye before the new one is fetched") << true;
    QTest::newRow("the new page is fetched before the old one says goodbye") << false;
}

void TestParts::aReloadIsNoGoodbye()
{
    QFETCH(const bool, goodbyeFirst);
    const Lifetime::Clock::time_point now;
    Lifetime lifetime(now);
    lifetime.pageOpened(now);
    if (goodbyeFirst)
        lifetime.pageClosed(now);
    lifetime.pageOpened(now);
    if (!goodbyeFirst)
        lifetime.pageClosed(now);
    QVERIFY(!lifetime.isOver(now + 1min));
}

void TestParts::everyTabHasToSayGoodbye()
{
    const Lifetime::Clock::time_point now;
    Lifetime lifetime(now);
    lifetime.pageOpened(now);
    lifetime.pageOpened(now);
    lifetime.pageClosed(now);
    QVERIFY(!lifetime.isOver(now + 1min));
    lifetime.pageClosed(now);
    QVERIFY(lifetime.isOver(now + 1min));
}

void TestParts::aSignatureKeepsTheServerAlive()
{
    const Lifetime::Clock::time_point now;
    Lifetime lifetime(now);
    lifetime.pageOpened(now);
    lifetime.prolong(now + 9min);
    QVERIFY(!lifetime.isOver(now + 15min));

    // It does not take back a goodbye.
    lifetime.pageClosed(now + 9min);
    lifetime.prolong(now + 12min);
    QVERIFY(!lifetime.isOver(now + 12min));
    QVERIFY(lifetime.isOver(now + 12min + 15s));
}

void TestParts::namesOfSignedCopies_data()
{
    QTest::addColumn<QString>("name");
    QTest::addColumn<QString>("language");
    QTest::addColumn<QString>("expected");
    QTest::newRow("English") << u"contract.pdf"_s << u"en"_s << u"contract-signed.pdf"_s;
    QTest::newRow("Romanian") << u"Ședință.pdf"_s << u"ro"_s << u"Ședință-semnat.pdf"_s;
    QTest::newRow("French") << u"contract.pdf"_s << u"fr"_s << u"contract-signé.pdf"_s;
    QTest::newRow("Albanian") << u"contract.pdf"_s << u"sq"_s << u"contract-nënshkruar.pdf"_s;
    QTest::newRow("capital letters") << u"SCAN.PDF"_s << u"en"_s << u"SCAN-signed.pdf"_s;
    QTest::newRow("no suffix") << u"contract v1.2"_s << u"en"_s << u"contract v1.2-signed.pdf"_s;
}

void TestParts::namesOfSignedCopies()
{
    QFETCH(const QString, name);
    QFETCH(const QString, language);
    QTEST(signedFileName(name, language), "expected");
}

void TestParts::longNamesStillFitTheFileSystem()
{
    const Folder folder;
    const QString name = signedFileName(safeFileName(u"ș"_s.repeated(200) + u".pdf"_s), u"ro"_s);
    folder.write(u"first"_s, {});
    for (int copy = 0; copy < 3; ++copy) {
        const QString path = saveNextTo(folder.original, name, "signed");
        QVERIFY2(path.startsWith(folder.path(u"șșș"_s)) && !path.contains(QChar::ReplacementCharacter), qPrintable(path));
        QVERIFY(path.contains(u"-semnat"));
    }
    QCOMPARE(folder.names().size(), 5);
}

void TestParts::savingNeverOverwrites()
{
    const Folder folder;
    folder.write(u"contract-signed.pdf"_s, "mine");
    // A link that leads nowhere is not a free place either.
    QVERIFY(QFile::link(folder.path(u"elsewhere.pdf"_s), folder.path(u"contract-signed (1).pdf"_s)));

    QCOMPARE(saveNextTo(folder.original, u"contract-signed.pdf"_s, "signed"), folder.path(u"contract-signed (2).pdf"_s));
    QCOMPARE(folder.read(u"contract-signed (2).pdf"_s), "signed");
    QCOMPARE(folder.read(u"contract-signed.pdf"_s), "mine");
    QCOMPARE(folder.read(u"contract.pdf"_s), "the original");
    QVERIFY(!QFile::exists(folder.path(u"elsewhere.pdf"_s)));
}

void TestParts::savingAtTheSameTime()
{
    constexpr int Copies = 16;
    const Folder folder;
    std::vector<QString> paths(Copies);
    std::vector<std::thread> threads;
    for (int copy = 0; copy < Copies; ++copy) {
        threads.emplace_back([&, copy] {
            paths[copy] = saveNextTo(folder.original, u"contract-signed.pdf"_s, QByteArray(100'000, char('a' + copy)));
        });
    }
    for (std::thread &thread : threads)
        thread.join();

    QCOMPARE(std::set<QString>(paths.begin(), paths.end()).size(), Copies);
    for (int copy = 0; copy < Copies; ++copy)
        QCOMPARE(folder.read(paths[copy].section(u'/', -1)), QByteArray(100'000, char('a' + copy)));
}

void TestParts::copiesAreAsPrivateAsTheOriginal()
{
    const mode_t mask = umask(022);
    for (const auto &[original, expected] : {std::pair<mode_t, mode_t>{0600, 0600}, {0644, 0644}, {0666, 0644},
                                             {0440, 0640}, {0755, 0644}}) {
        const Folder folder;
        chmod(QFile::encodeName(folder.original).constData(), original);
        QCOMPARE(folder.mode(saveNextTo(folder.original, u"copy.pdf"_s, "signed")), expected);
    }
    umask(mask);
}

void TestParts::failedSavingLeavesNothing()
{
    const Folder folder;
    {
        const FileSizeLimit limit(1000);
        QVERIFY_THROWS_EXCEPTION(HttpError, saveNextTo(folder.original, u"copy.pdf"_s, QByteArray(100'000, 'x')));
    }
    QCOMPARE(folder.names(), QStringList{u"contract.pdf"_s});
    QVERIFY_THROWS_EXCEPTION(HttpError, saveNextTo(folder.path(u"missing/contract.pdf"_s), u"copy.pdf"_s, "signed"));
}

QTEST_GUILESS_MAIN(TestParts)
#include "test_parts.moc"
