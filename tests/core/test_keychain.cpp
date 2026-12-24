// SPDX-License-Identifier: GPL-3.0-or-later
//
// The password store: a real GNOME Keyring, on a D-Bus of its own and with
// files of its own, so that it is not the user's.
#include "keychainstore.h"
#include "sandbox.h"
#include "settings.h"

#include <QLibrary>
#include <QProcess>
#include <QStandardPaths>

#include <qt6keychain/keychain.h>

#include <sys/prctl.h>

#include <memory>
#include <optional>

using namespace vtoken;
using namespace Qt::StringLiterals;

class KeychainTest : public QObject
{
    Q_OBJECT

private:
    QProcess m_bus;
    QProcess m_keyring;

    void startKeyring()
    {
        // libsecret would hold on to the service that it has found first.
        const auto forgetService = QLibrary::resolve(u"secret-1"_s, 0, "secret_service_disconnect");
        QVERIFY(forgetService);
        forgetService();
        // With the rights that its file may have, it would not trust our environment.
        m_keyring.setChildProcessModifier([] { prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0); });
        m_keyring.start(QStringLiteral(TEST_KEYRING), {u"--foreground"_s, u"--unlock"_s, u"--components=secrets"_s});
        m_keyring.write("password of the user\n");
        m_keyring.closeWriteChannel();
        QVERIFY(m_keyring.waitForStarted());
        // It is there as soon as it gives an answer, whatever that says.
        const auto answers = [] {
            const QKeychain::Error error = content().error;
            return error == QKeychain::NoError || error == QKeychain::EntryNotFound;
        };
        QTRY_VERIFY(answers());
    }

    void stopKeyring()
    {
        m_keyring.terminate();
        QVERIFY(m_keyring.waitForFinished());
    }

    struct Content {
        QKeychain::Error error;
        QByteArray session;
    };
    /// What is in the store, without asking our class.
    static Content content()
    {
        QKeychain::ReadPasswordJob job(u"vTOKEN"_s);
        job.setAutoDelete(false);
        job.setKey(u"webSIGN session"_s);
        bool isDone = false;
        connect(&job, &QKeychain::Job::finished, &job, [&] { isDone = true; });
        job.start();
        if (!waitFor([&] { return isDone; }))
            qFatal("The password store does not answer");
        return {job.error(), job.binaryData()};
    }

    /// Empties the store, also without our class.
    static void cleanUp()
    {
        auto *job = new QKeychain::DeletePasswordJob(u"vTOKEN"_s);
        job->setKey(u"webSIGN session"_s);
        job->start();
        QTRY_VERIFY(content().error == QKeychain::EntryNotFound);
    }

    /// What a store gives us, if it ever calls back.
    static std::optional<QByteArray> load(KeychainStore &store)
    {
        std::optional<QByteArray> loaded;
        QObject context;
        store.load(&context, [&](const Secret &session) { loaded = detached(session.bytes()); });
        waitFor([&] { return loaded.has_value(); });
        return loaded;
    }

    static Secret secret(const char *text) { return Secret(QByteArray(text, qstrlen(text))); }

private Q_SLOTS:
    void initTestCase()
    {
        const QString file = Sandbox::runtime() + u"/bus.conf"_s;
        Sandbox::write(file, "<busconfig><type>session</type><listen>unix:dir=" + Sandbox::runtime().toUtf8()
                                 + "</listen><policy context=\"default\"><allow send_destination=\"*\"/>"
                                   "<allow receive_sender=\"*\"/><allow own=\"*\"/></policy></busconfig>");
        m_bus.start(u"dbus-daemon"_s, {u"--config-file="_s + file, u"--nofork"_s, u"--print-address"_s});
        QVERIFY(m_bus.waitForReadyRead());
        qputenv("DBUS_SESSION_BUS_ADDRESS", m_bus.readLine().trimmed());
        startKeyring();
    }

    void cleanupTestCase()
    {
        for (QProcess *process : {&m_keyring, &m_bus}) {
            process->terminate();
            process->waitForFinished();
        }
    }

    void init()
    {
        if (m_keyring.state() == QProcess::NotRunning)
            startKeyring();
        cleanUp();
        Settings().setSessionKept(false);
        Settings().setSessionLeftOver(false);
    }

    void theNextStart()
    {
        KeychainStore first;
        QVERIFY(first.isEmpty());
        first.save(secret("access\nrefresh"));
        QVERIFY(!first.isEmpty());
        QTRY_COMPARE(content().session, "access\nrefresh");

        KeychainStore second;
        QVERIFY(!second.isEmpty());
        QCOMPARE(load(second), "access\nrefresh");
        QCOMPARE(load(second), "access\nrefresh"); // reading it does not remove it

        // It is not in our own files.
        const QByteArray settings = Sandbox::read(Sandbox::config() + u"/vtokenrc"_s);
        QVERIFY(settings.contains("Kept=true"));
        QVERIFY(!settings.contains("refresh"));
    }

    void anotherSession()
    {
        KeychainStore store;
        store.save(secret("one"));
        store.save(secret("two"));
        QTRY_COMPARE(content().session, "two");
        QCOMPARE(load(store), "two");
    }

    void signingOut()
    {
        KeychainStore store;
        store.save(secret("session"));
        QTRY_COMPARE(content().session, "session");
        store.remove([] { QFAIL("It did not work"); });
        QVERIFY(store.isEmpty()); // at once
        QTRY_VERIFY(content().error == QKeychain::EntryNotFound);
        QVERIFY(KeychainStore().isEmpty());
        QVERIFY(!Settings().isSessionLeftOver()); // so the next start leaves the store alone
    }

    void oneRightAfterTheOther()
    {
        KeychainStore store;
        store.save(secret("one"));
        store.remove({});
        QTest::qWait(100);
        QVERIFY(store.isEmpty());
        QVERIFY(content().error == QKeychain::EntryNotFound);

        store.save(secret("two"));
        store.remove({});
        store.save(secret("three"));
        QTest::qWait(100);
        QVERIFY(!store.isEmpty());
        QCOMPARE(content().session, "three");
    }

    /// Such as after somebody has cleaned up in there.
    void nothingInIt()
    {
        KeychainStore store;
        store.save(secret("session"));
        QTRY_COMPARE(content().session, "session");
        cleanUp();

        QVERIFY(!store.isEmpty());
        QCOMPARE(load(store), "");
        QVERIFY(store.isEmpty());
        QVERIFY(KeychainStore().isEmpty());
    }

    /// Seen with KWallet 6.24: no error, but nothing else either.
    void nothingFromIt()
    {
        KeychainStore store;
        store.save(secret(""));
        QTRY_COMPARE(content().error, QKeychain::NoError);
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(u"it does not give it to us"_s));
        QCOMPARE(load(store), "");
        QVERIFY(!store.isEmpty()); // the next start may have more luck
    }

    void nobodyWaitsAnyMore()
    {
        KeychainStore store;
        store.save(secret("session"));
        auto context = std::make_unique<QObject>();
        store.load(context.get(), [](const Secret &) { QFAIL("Nobody wants to know"); });
        context.reset();
        QTest::qWait(100);
        QCOMPARE(load(store), "session");
    }

    // --- the password store is not always there ----------------------------------------

    void noStoreToReadFrom()
    {
        KeychainStore().save(secret("session"));
        QCOMPARE(content().session, "session");
        stopKeyring();
        KeychainStore store;
        QCOMPARE(load(store), "");
        QVERIFY(store.isEmpty()); // nobody is asked again
        QVERIFY(!KeychainStore().isEmpty()); // except after the next start
    }

    void noStoreToWriteTo()
    {
        stopKeyring();
        KeychainStore store;
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(u"The session will end with vTOKEN"_s));
        store.save(secret("session"));
        QTRY_VERIFY(store.isEmpty());
        store.save(secret("again")); // is not even tried
        QVERIFY(store.isEmpty());
        QVERIFY(KeychainStore().isEmpty());
        QVERIFY(!Settings().isSessionLeftOver()); // there never was one
    }

    /// The user has signed out, so nobody may go on with the session, and it must not stay there.
    void noStoreToRemoveFrom()
    {
        KeychainStore store;
        store.save(secret("session"));
        QCOMPARE(content().session, "session");
        stopKeyring();
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(u"still has the old session"_s));
        bool hasFailed = false;
        store.remove([&] { hasFailed = true; });
        content(); // comes after it
        QVERIFY(hasFailed);
        QVERIFY(store.isEmpty());

        startKeyring();
        QCOMPARE(content().session, "session");
        KeychainStore next;
        QVERIFY(next.isEmpty());
        QVERIFY(content().error == QKeychain::EntryNotFound);
    }

    /// The app may exit before the store has done it.
    void exitRightAfterSigningOut()
    {
        KeychainStore().save(secret("session"));
        QCOMPARE(content().session, "session");
        stopKeyring();
        KeychainStore().remove({});
        QVERIFY(Sandbox::read(Sandbox::config() + u"/vtokenrc"_s).contains("Leftover=true"));
        content();
        startKeyring();
        QCOMPARE(content().session, "session");
        KeychainStore next;
        QVERIFY(next.isEmpty());
        QVERIFY(content().error == QKeychain::EntryNotFound);
    }

    void anOlderSessionStays_data()
    {
        QTest::addColumn<bool>("isNextStart");
        QTest::newRow("until the user signs out") << false;
        QTest::newRow("until the next start") << true;
    }
    /// If the store cannot be written to, it still has what it had.
    void anOlderSessionStays()
    {
        QFETCH(const bool, isNextStart);
        KeychainStore store;
        store.save(secret("old"));
        QCOMPARE(content().session, "old");
        stopKeyring();
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(u"The session will end with vTOKEN"_s));
        store.save(secret("new"));
        QTRY_VERIFY(store.isEmpty());

        startKeyring();
        QCOMPARE(content().session, "old");
        std::optional<KeychainStore> next;
        if (isNextStart)
            QVERIFY(next.emplace().isEmpty());
        else
            store.remove({});
        QVERIFY(content().error == QKeychain::EntryNotFound);
    }

    /// The user signs in again before the old session is gone.
    void aNewSessionInItsPlace()
    {
        KeychainStore().save(secret("old"));
        QCOMPARE(content().session, "old");
        stopKeyring();
        KeychainStore().remove({});
        content();

        startKeyring();
        KeychainStore next;
        next.save(secret("new"));
        QVERIFY(!next.isEmpty());
        QCOMPARE(content().session, "new");
        KeychainStore third;
        QVERIFY(!third.isEmpty());
        QCOMPARE(load(third), "new");
        QCOMPARE(content().session, "new");
    }
};

int main(int argc, char *argv[])
{
    qputenv("XDG_CURRENT_DESKTOP", "GNOME"); // for QtKeychain
    return runTest<KeychainTest>(argc, argv);
}

#include "test_keychain.moc"
