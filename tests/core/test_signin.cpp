// SPDX-License-Identifier: GPL-3.0-or-later
//
// Signing in and out, and what stays on disk in between.
#include "sandbox.h"
#include "testapp.h"

#include <QCryptographicHash>
#include <QDirIterator>
#include <QFile>
#include <QProcess>
#include <QRegularExpression>

#include <memory>

using namespace vtoken;
using namespace Qt::StringLiterals;

namespace {

constexpr QFileDevice::Permissions onlyOwner = QFileDevice::ReadOwner | QFileDevice::WriteOwner
    | QFileDevice::ReadUser | QFileDevice::WriteUser;

QString certificatesFile()
{
    return Sandbox::data() + u"/vtoken/certificates.json"_s;
}

QString issuerDirectory()
{
    return Sandbox::cache() + u"/vtoken/issuers"_s;
}

/// The phases that differ from the one before.
QList<LoginState::Phase> phases(const QList<LoginState> &logins)
{
    QList<LoginState::Phase> result;
    for (const LoginState &login : logins) {
        if (result.isEmpty() || result.last() != login.phase)
            result.append(login.phase);
    }
    return result;
}

/// How many certificates of which kind a program finds on the token.
struct Listed {
    int holders = 0;
    int issuers = 0;
    bool operator==(const Listed &) const = default;
};

Listed listed()
{
    ModuleClient client(ModuleClient::frame(VTK_LIST));
    if (!waitFor([&] { return client.isOver(); }) || client.status() != VTK_OK)
        return {};
    PayloadReader reader(client.payload());
    reader.number(); // generation
    Listed result;
    for (quint32 count = reader.number(); count > 0; --count) {
        reader.blob(); // id
        ++(reader.number() == VTK_CERT_USER ? result.holders : result.issuers);
        for (int field = 0; field < 9; ++field)
            reader.blob();
    }
    return reader.atEnd() ? result : Listed();
}

quint32 generation()
{
    ModuleClient client(ModuleClient::frame(VTK_STATUS));
    if (!waitFor([&] { return client.isOver(); }) || client.status() != VTK_OK)
        return 0;
    PayloadReader reader(client.payload());
    return reader.number() == 1 ? reader.number() : 0;
}

} // namespace

class SignInTest : public QObject
{
    Q_OBJECT

private:
    MockServer m_server;

    /// A new start of the app.
    std::unique_ptr<TestApp> startApp()
    {
        auto app = std::make_unique<TestApp>();
        QString error;
        return app->agent().start(&error) ? std::move(app) : nullptr;
    }

private Q_SLOTS:
    void init()
    {
        Sandbox::clear();
        Sandbox::writeSettings(m_server.root(), m_server.caFile());
        m_server.command("reset");
        m_server.configure({{u"send_interval"_s, false}, {u"poll_interval"_s, 0}});
    }

    void cleanup() { QCOMPARE(m_server.violations(), QStringList()); }

    void completeSignIn()
    {
        using Phase = LoginState::Phase;
        const auto app = startApp();
        app->agent().signIn();
        QTRY_COMPARE(app->loginPhase(), Phase::WaitingForApproval);

        const LoginState state = app->agent().login();
        static const QRegularExpression digits(u"^\\d{4}-\\d{4}-\\d{4}$"_s);
        QVERIFY(digits.match(state.userCode).hasMatch());
        QVERIFY(state.approvalUrl.toString().endsWith(state.userCode));
        QTRY_COMPARE(app->openedUrls, QList<QUrl>{state.approvalUrl});
        QVERIFY(qAbs(QDateTime::currentDateTimeUtc().secsTo(state.expiresAt) - 594) <= 2);
        QVERIFY(app->agent().certificates().isEmpty());

        m_server.command("approve");
        QTRY_COMPARE(app->loginPhase(), Phase::SignedIn);
        const QList<Phase> expected = {Phase::Connecting, Phase::WaitingForApproval, Phase::LoadingCertificates,
                                       Phase::SignedIn};
        QTRY_COMPARE(phases(app->logins), expected);
        QCOMPARE(app->agent().login().problem, Problem::None);
        QVERIFY(app->agent().login().userCode.isEmpty());

        const QList<Certificate> certificates = app->agent().certificates();
        QCOMPARE(certificates.size(), 1);
        QCOMPARE(certificates.first().id, m_server.keyId("user"));
        QCOMPARE(certificates.first().der, Sandbox::read(m_server.pki("user.der")));
        QCOMPARE(certificates.first().label, u"Ștefan Țăranu-Test"_s);
        QCOMPARE(certificates.first().subjectName, u"Ștefan Țăranu-Test"_s);
        QCOMPARE(certificates.first().issuerName, u"vTOKEN Test Qualified CA"_s);
        const qint64 days = certificates.first().notBefore.daysTo(certificates.first().notAfter);
        QCOMPARE(days, 366);
        // The configuration is loaded again from where the token says.
        QCOMPARE(m_server.count("appConfig.json"), 2);
    }

    void whatIsRemembered()
    {
        m_server.configure({{u"refresh_tokens"_s, true}});
        const auto app = startApp();
        QVERIFY(app->signIn(m_server));

        QCOMPARE(QFile::permissions(certificatesFile()), onlyOwner);
        const QByteArray settings = Sandbox::read(Sandbox::config() + u"/vtokenrc"_s);
        QVERIFY(settings.contains("ClientId=11112222-3333-4444-5555-666677778888"));

        // No part of a token is on disk. The access token starts with {"alg":…
        for (const QString &base : {Sandbox::config(), Sandbox::data(), Sandbox::state(), Sandbox::cache()}) {
            QDirIterator files(base, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
            while (files.hasNext()) {
                const QByteArray content = Sandbox::read(files.next());
                QVERIFY(!content.contains("eyJhbGciOi"));
                QVERIFY(!content.contains("refresh+/") && !content.contains("refresh%2B"));
            }
        }
    }

    void secondSignInWhileOneIsUnderWay()
    {
        const auto app = startApp();
        app->agent().signIn();
        app->agent().signIn();
        QTRY_COMPARE(app->loginPhase(), LoginState::Phase::WaitingForApproval);
        app->agent().signIn();
        m_server.command("approve");
        QTRY_COMPARE(app->loginPhase(), LoginState::Phase::SignedIn);
        app->agent().signIn();
        QTest::qWait(100);
        QCOMPARE(app->loginPhase(), LoginState::Phase::SignedIn);
        QCOMPARE(m_server.count("device"), 1);
    }

    void refusedInTheBrowser()
    {
        const auto app = startApp();
        app->agent().signIn();
        QTRY_COMPARE(app->loginPhase(), LoginState::Phase::WaitingForApproval);
        m_server.command("deny");
        QTRY_COMPARE(app->loginPhase(), LoginState::Phase::Failed);
        QCOMPARE(app->agent().login().problem, Problem::SignInFailed);

        QVERIFY(app->signIn(m_server));
        QCOMPARE(app->agent().login().problem, Problem::None);
    }

    void cancelling_data()
    {
        QTest::addColumn<QString>("slowCall");
        QTest::addColumn<LoginState::Phase>("phase");
        QTest::newRow("connecting") << u"appConfig"_s << LoginState::Phase::Connecting;
        QTest::newRow("waiting for approval") << QString() << LoginState::Phase::WaitingForApproval;
        QTest::newRow("loading certificates") << u"certificates"_s << LoginState::Phase::LoadingCertificates;
    }
    void cancelling()
    {
        QFETCH(const QString, slowCall);
        QFETCH(const LoginState::Phase, phase);
        m_server.configure({{u"delay_ms"_s, QJsonObject{{slowCall, 300}}},
                            {u"auto_approve"_s, phase == LoginState::Phase::LoadingCertificates}});
        const auto app = startApp();
        app->agent().signIn();
        QTRY_COMPARE(app->loginPhase(), phase);
        app->agent().cancelSignIn();
        QCOMPARE(app->loginPhase(), LoginState::Phase::Idle);

        // Nothing goes on behind the scenes.
        const int polls = m_server.count("token");
        QTest::qWait(400);
        QCOMPARE(m_server.count("token"), polls);
        QCOMPARE(app->loginPhase(), LoginState::Phase::Idle);
        QVERIFY(app->agent().certificates().isEmpty());

        QVERIFY(app->signIn(m_server));
    }

    void cancellingAfterAFailure()
    {
        m_server.configure({{u"fail"_s, QJsonObject{{u"device"_s, 500}}}});
        const auto app = startApp();
        app->agent().signIn();
        QTRY_COMPARE(app->loginPhase(), LoginState::Phase::Failed);
        app->agent().cancelSignIn();
        QCOMPARE(app->loginPhase(), LoginState::Phase::Idle);
        QCOMPARE(app->agent().login().problem, Problem::None);
    }

    void failures_data()
    {
        QTest::addColumn<QString>("call");
        QTest::addColumn<int>("status");
        QTest::addColumn<Problem>("problem");
        for (const QString &call : {u"appConfig"_s, u"device"_s, u"token"_s, u"certificates"_s}) {
            QTest::addRow("%s 500", qPrintable(call)) << call << 500 << Problem::ServerError;
            QTest::addRow("%s 404", qPrintable(call)) << call << 404 << Problem::ServerError;
            QTest::addRow("%s 427", qPrintable(call)) << call << 427 << Problem::UpdateRequired;
        }
        QTest::newRow("certificates 401") << u"certificates"_s << 401 << Problem::ServerError;
    }
    void failures()
    {
        QFETCH(const QString, call);
        QFETCH(const int, status);
        QFETCH(const Problem, problem);
        m_server.configure({{u"fail"_s, QJsonObject{{call, status}}}, {u"auto_approve"_s, true}});
        const auto app = startApp();
        app->agent().signIn();
        QTRY_COMPARE(app->loginPhase(), LoginState::Phase::Failed);
        QCOMPARE(app->agent().login().problem, problem);
        const bool mustUpdate = app->agent().login().update.need == UpdateNotice::Need::Required;
        QCOMPARE(mustUpdate, problem == Problem::UpdateRequired);

        m_server.configure({{u"fail"_s, QJsonObject()}});
        QVERIFY(app->signIn(m_server));
    }

    void noConnection()
    {
        Sandbox::writeSettings(u"https://127.0.0.1:1"_s, m_server.caFile());
        const auto app = startApp();
        app->agent().signIn();
        QTRY_COMPARE(app->loginPhase(), LoginState::Phase::Failed);
        QCOMPARE(app->agent().login().problem, Problem::NoConnection);
    }

    void unknownCertificateAuthority()
    {
        Sandbox::writeSettings(m_server.root(), {});
        const auto app = startApp();
        app->agent().signIn();
        QTRY_COMPARE(app->loginPhase(), LoginState::Phase::Failed);
        QCOMPARE(app->agent().login().problem, Problem::NoConnection);
        QCOMPARE(m_server.count("appConfig.json"), 0);
    }

    void updateNotice_data()
    {
        QTest::addColumn<QString>("upgrade");
        QTest::addColumn<UpdateNotice::Need>("need");
        QTest::newRow("no") << u"no"_s << UpdateNotice::Need::None;
        QTest::newRow("can") << u"can"_s << UpdateNotice::Need::Optional;
        QTest::newRow("must") << u"must"_s << UpdateNotice::Need::Required;
    }
    void updateNotice()
    {
        QFETCH(const QString, upgrade);
        QFETCH(const UpdateNotice::Need, need);
        m_server.configure({{u"upgrade"_s, upgrade}});
        const auto app = startApp();
        // Even "must" does not keep the user from trying.
        QVERIFY(app->signIn(m_server));
        const UpdateNotice notice = app->agent().login().update;
        QCOMPARE(notice.need, need);
        QCOMPARE(notice.url, QUrl(m_server.root() + u"/download/setup.exe"_s));
        QCOMPARE(notice.deadline.date(), QDate(2027, 6, 30));
    }

    void versionCheckFails()
    {
        m_server.configure({{u"fail"_s, QJsonObject{{u"CheckVersion"_s, 500}}}});
        const auto app = startApp();
        QVERIFY(app->signIn(m_server));
    }

    void whichCertificatesAreOffered_data()
    {
        QTest::addColumn<QStringList>("onServer");
        QTest::addColumn<QStringList>("offered");
        QTest::newRow("two holders") << QStringList{u"user"_s, u"other"_s} << QStringList{u"user"_s, u"other"_s};
        QTest::newRow("not RSA") << QStringList{u"ec"_s, u"user"_s} << QStringList{u"user"_s};
        QTest::newRow("expired") << QStringList{u"expired"_s, u"user"_s} << QStringList{u"user"_s};
        QTest::newRow("only expired") << QStringList{u"expired"_s} << QStringList{u"expired"_s};
        QTest::newRow("listed twice") << QStringList{u"user"_s, u"user"_s} << QStringList{u"user"_s};
    }
    void whichCertificatesAreOffered()
    {
        QFETCH(const QStringList, onServer);
        QFETCH(const QStringList, offered);
        m_server.configure({{u"certificates"_s, QJsonArray::fromStringList(onServer)}});
        const auto app = startApp();
        QVERIFY(app->signIn(m_server));
        QList<QByteArray> expected;
        for (const QString &name : offered)
            expected.append(m_server.keyId(qPrintable(name)));
        QList<QByteArray> ids;
        const QList<Certificate> certificates = app->agent().certificates();
        for (const Certificate &certificate : certificates)
            ids.append(certificate.id);
        QCOMPARE(ids, expected);
    }

    void noUsableCertificate_data()
    {
        QTest::addColumn<QStringList>("onServer");
        QTest::newRow("none") << QStringList();
        QTest::newRow("not RSA") << QStringList{u"ec"_s};
    }
    void noUsableCertificate()
    {
        QFETCH(const QStringList, onServer);
        const auto app = startApp();
        QVERIFY(app->signIn(m_server)); // which leaves a certificate that has to go
        m_server.command("expire");
        app->quit();

        const auto again = startApp();
        QCOMPARE(again->agent().certificates().size(), 1);
        m_server.configure({{u"certificates"_s, QJsonArray::fromStringList(onServer)}});
        again->agent().signIn();
        QTRY_COMPARE(again->loginPhase(), LoginState::Phase::Failed);
        QCOMPARE(again->agent().login().problem, Problem::NoCertificate);
        QVERIFY(again->agent().certificates().isEmpty());
        QCOMPARE(generation(), 0u);
    }

    void labels()
    {
        m_server.configure({{u"certificates"_s, QJsonArray{u"user"_s, u"renewed"_s, u"other"_s}}});
        const auto app = startApp();
        QVERIFY(app->signIn(m_server));
        const QList<Certificate> certificates = app->agent().certificates();
        QCOMPARE(certificates.size(), 3);
        const auto year = [&certificates](int i) { return certificates.at(i).notAfter.toUTC().date().year(); };
        QVERIFY(year(0) != year(1));
        QCOMPARE(certificates.at(0).label, u"Ștefan Țăranu-Test (%1)"_s.arg(year(0)));
        QCOMPARE(certificates.at(1).label, u"Ștefan Țăranu-Test (%1)"_s.arg(year(1)));
        QCOMPARE(certificates.at(2).label, u"Ioana Popescu Test"_s); // the name has a colon
    }

    void issuers()
    {
        {
            const auto app = startApp();
            QVERIFY(app->signIn(m_server));
            QCOMPARE(listed(), (Listed{1, 1})); // the CA, but not its root
        }
        const QByteArray ca = QCryptographicHash::hash(Sandbox::read(m_server.pki("ca.der")),
                                                       QCryptographicHash::Sha256).toHex();
        const QString cached = issuerDirectory() + u'/' + QString::fromLatin1(ca) + u".der"_s;
        QCOMPARE(Sandbox::read(cached), Sandbox::read(m_server.pki("ca.der")));

        // They come from the cache next time.
        QVERIFY(QFile::rename(m_server.pki("ca.der"), m_server.pki("ca.hidden")));
        const auto again = startApp();
        const Listed fromCache = listed();
        QVERIFY(QFile::rename(m_server.pki("ca.hidden"), m_server.pki("ca.der")));
        QCOMPARE(fromCache, (Listed{1, 1}));
    }

    void missingIssuer()
    {
        QVERIFY(QFile::rename(m_server.pki("ca.der"), m_server.pki("ca.hidden")));
        auto app = startApp();
        const bool signedIn = app->signIn(m_server);
        const Listed found = listed();
        QVERIFY(QFile::rename(m_server.pki("ca.hidden"), m_server.pki("ca.der")));
        QVERIFY(signedIn);
        QCOMPARE(found, (Listed{1, 0}));

        // The next start of the app tries again.
        app.reset();
        app = startApp();
        QTRY_COMPARE(listed(), (Listed{1, 1}));
    }

    void wrongIssuer()
    {
        // Another authority with the same name.
        const QTemporaryDir other;
        QCOMPARE(QProcess::execute(QStringLiteral(TEST_PYTHON), {QStringLiteral(TEST_PKI), other.path()}), 0);
        QVERIFY(QFile::rename(m_server.pki("ca.der"), m_server.pki("ca.hidden")));
        QVERIFY(QFile::copy(other.filePath(u"ca.der"_s), m_server.pki("ca.der")));
        const auto app = startApp();
        const bool signedIn = app->signIn(m_server);
        const Listed found = listed();
        QVERIFY(QFile::remove(m_server.pki("ca.der")));
        QVERIFY(QFile::rename(m_server.pki("ca.hidden"), m_server.pki("ca.der")));

        QVERIFY(signedIn);
        QCOMPARE(found, (Listed{1, 0}));
        QVERIFY(QDir(issuerDirectory()).entryList(QDir::Files).isEmpty());
    }

    void wrongIssuerInTheCache()
    {
        const QTemporaryDir other;
        QCOMPARE(QProcess::execute(QStringLiteral(TEST_PYTHON), {QStringLiteral(TEST_PKI), other.path()}), 0);
        Sandbox::write(issuerDirectory() + u"/0000.der"_s, Sandbox::read(other.filePath(u"ca.der"_s)));
        Sandbox::write(issuerDirectory() + u"/1111.der"_s, "garbage");
        const auto app = startApp();
        QVERIFY(app->signIn(m_server));
        QCOMPARE(listed(), (Listed{1, 1})); // the real one
    }

    void restart()
    {
        quint32 before = 0;
        {
            const auto app = startApp();
            QCOMPARE(generation(), 0u);
            QVERIFY(app->signIn(m_server));
            before = generation();
            QVERIFY(before != 0);
        }
        m_server.command("reset");
        const auto app = startApp();
        QCOMPARE(app->loginPhase(), LoginState::Phase::Idle);
        QCOMPARE(app->agent().certificates().size(), 1);
        QCOMPARE(generation(), before);
        QCOMPARE(listed(), (Listed{1, 1}));
        QCOMPARE(m_server.count("appConfig.json"), 0); // that is what the sign-in is for
    }

    void damagedFile_data()
    {
        QTest::addColumn<QByteArray>("content");
        QTest::newRow("empty") << QByteArray();
        QTest::newRow("garbage") << QByteArray("\x00\xff garbage", 10);
        QTest::newRow("other JSON") << QByteArray("[1, 2]");
        QTest::newRow("list of what") << QByteArray(R"({"certificates":[1, null, {}]})");
        QTest::newRow("not base64") << QByteArray(R"({"certificates":["%%%"]})");
        QTest::newRow("not a certificate") << QByteArray(R"({"certificates":["AAAA"]})");
        const QByteArray der = Sandbox::read(m_server.pki("user.der"));
        QTest::newRow("cut off") << QByteArray(R"({"certificates":[")" + der.first(600).toBase64() + R"("]})");
        QTest::newRow("something after it") << QByteArray(R"({"certificates":[")" + (der + "x").toBase64() + R"("]})");
    }
    void damagedFile()
    {
        QFETCH(const QByteArray, content);
        Sandbox::write(certificatesFile(), content);
        const auto app = startApp();
        QVERIFY(app);
        QCOMPARE(generation(), 0u);
        QVERIFY(app->signIn(m_server));
        QVERIFY(generation() != 0);
    }

    void signOut()
    {
        const auto app = startApp();
        QVERIFY(app->signIn(m_server));
        app->openedUrls.clear();
        app->agent().signOut();

        // At once, because the app may be about to exit.
        QCOMPARE(app->openedUrls.size(), 1);
        const QString page = app->openedUrls.first().toString(QUrl::FullyEncoded);
        QVERIFY2(page.startsWith(m_server.root()), qPrintable(page));
        QVERIFY2(page.endsWith(u"/account/forcelogout?client_id=11112222-3333-4444-5555-666677778888"
                               "&disableLoginRedirect=True"_s),
                 qPrintable(page));

        QCOMPARE(app->loginPhase(), LoginState::Phase::Idle);
        QVERIFY(app->agent().certificates().isEmpty());
        QCOMPARE(generation(), 0u);
        QVERIFY(!QFile::exists(certificatesFile()));
        QVERIFY(!QFile::exists(issuerDirectory()));
        QVERIFY(!Sandbox::read(Sandbox::config() + u"/vtokenrc"_s).contains("11112222"));

        app->quit();
        QVERIFY(startApp()->agent().certificates().isEmpty());
    }

    void signOutWithoutASignIn()
    {
        {
            const auto app = startApp();
            QVERIFY(app->signIn(m_server));
        }
        const auto app = startApp();
        app->agent().signOut();
        QVERIFY(app->agent().certificates().isEmpty());
        QVERIFY(!QFile::exists(certificatesFile()));
        // The page is known only after asking webSIGN.
        QTRY_COMPARE(app->openedUrls.size(), 1);
        QVERIFY(app->openedUrls.first().toString().contains(u"forcelogout?client_id=11112222"_s));
    }

    void signOutDuringASignIn()
    {
        const auto app = startApp();
        app->agent().signIn();
        QTRY_COMPARE(app->loginPhase(), LoginState::Phase::WaitingForApproval);
        app->agent().signOut();
        QCOMPARE(app->loginPhase(), LoginState::Phase::Idle);
        m_server.command("approve");
        QTest::qWait(200);
        QCOMPARE(app->loginPhase(), LoginState::Phase::Idle);
        QVERIFY(app->agent().certificates().isEmpty());
    }

    void quittingDuringASignIn()
    {
        const auto app = startApp();
        app->agent().signIn();
        QTRY_COMPARE(app->loginPhase(), LoginState::Phase::WaitingForApproval);
        app->quit();
        QTest::qWait(100);
    }
};

int main(int argc, char *argv[])
{
    return runTest<SignInTest>(argc, argv);
}

#include "test_signin.moc"
