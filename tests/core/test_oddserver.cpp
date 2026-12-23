// SPDX-License-Identifier: GPL-3.0-or-later
//
// What we send to webSIGN to the letter, and what happens if its answers are
// not what we expect. Most of them have never been seen, only read about.
#include "oddserver.h"
#include "sandbox.h"
#include "testapp.h"
#include "vtoken_config.h"

#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QRegularExpression>
#include <QTemporaryDir>

#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/rsa.h>

#include <memory>

using namespace vtoken;
using namespace Qt::StringLiterals;
using Answer = OddServer::Answer;
using LoginPhase = LoginState::Phase;
using PromptPhase = CodePrompt::Phase;

namespace {

/// A PKCS#1 v1.5 signature of a hash.
QByteArray sign(const QByteArray &digest, const QString &keyFile)
{
    const QByteArray pem = Sandbox::read(keyFile);
    const std::unique_ptr<BIO, decltype(&BIO_free)> input(BIO_new_mem_buf(pem.constData(), int(pem.size())), BIO_free);
    const std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> key(
        PEM_read_bio_PrivateKey(input.get(), nullptr, nullptr, nullptr), EVP_PKEY_free);
    const std::unique_ptr<EVP_PKEY_CTX, decltype(&EVP_PKEY_CTX_free)> context(
        EVP_PKEY_CTX_new_from_pkey(nullptr, key.get(), nullptr), EVP_PKEY_CTX_free);
    EVP_PKEY_sign_init(context.get());
    EVP_PKEY_CTX_set_rsa_padding(context.get(), RSA_PKCS1_PADDING);
    EVP_PKEY_CTX_set_signature_md(context.get(), EVP_sha256());
    QByteArray signature(256, Qt::Uninitialized);
    size_t size = size_t(signature.size());
    EVP_PKEY_sign(context.get(), reinterpret_cast<unsigned char *>(signature.data()), &size,
                  reinterpret_cast<const unsigned char *>(digest.constData()), size_t(digest.size()));
    return signature;
}

} // namespace

class OddServerTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_pki;
    std::unique_ptr<OddServer> m_server;
    std::unique_ptr<TestApp> m_app;

    void startApp(const CoreOptions &options = TestApp::quickOptions())
    {
        m_app = std::make_unique<TestApp>(options);
        QString error;
        QVERIFY2(m_app->agent().start(&error), qPrintable(error));
    }

    /// Whether the user got in.
    bool signIn()
    {
        m_app->agent().signIn();
        const bool isOver = waitFor([this] {
            return m_app->loginPhase() == LoginPhase::SignedIn || m_app->loginPhase() == LoginPhase::Failed;
        });
        return isOver && m_app->loginPhase() == LoginPhase::SignedIn;
    }

    QByteArray keyId() const
    {
        return QCryptographicHash::hash(Sandbox::read(m_pki.filePath(u"user.der"_s)), QCryptographicHash::Sha256);
    }

    /// For a warning in the log that names what was wrong.
    static void expectWarning(const QString &pattern)
    {
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(pattern));
    }

private Q_SLOTS:
    void initTestCase()
    {
        QCOMPARE(QProcess::execute(QStringLiteral(TEST_PYTHON), {QStringLiteral(TEST_PKI), m_pki.path()}), 0);
    }

    void init()
    {
        m_app.reset();
        m_server = std::make_unique<OddServer>(m_pki.path());
        Sandbox::clear();
        Sandbox::writeSettings(m_server->root(), m_pki.filePath(u"tls-ca.pem"_s));
    }

    // --- what we send ------------------------------------------------------------

    void requests()
    {
        startApp();
        QVERIFY(signIn());
        const ModuleClient::SignRequest request = pssRequest(keyId());
        ModuleClient client(request);
        QTRY_VERIFY(m_app->asksForCode());
        m_app->enter("123456");
        QTRY_COMPARE(m_app->prompt().phase, PromptPhase::Failed); // zeros are no signature

        const QByteArray machine = Sandbox::read(u"/etc/machine-id"_s).trimmed();
        const QByteArray machineId =
            "value " + QCryptographicHash::hash(machine + "vtoken-linux", QCryptographicHash::Sha256).toHex();
        const QByteArray token = m_server->usual(u"token"_s).value("access_token"_L1).toString().toLatin1();
        const QByteArray json = "application/json; charset=utf-8";
        const QByteArray form = "application/x-www-form-urlencoded";
        const QJsonObject file = {{u"name"_s, u"data.hash.pkcs1"_s},
                                  {u"content"_s, QString::fromLatin1(request.data.toBase64())}};
        const QJsonObject upload = {{u"signingSessionId"_s, u"the/session"_s}, {u"files"_s, QJsonArray{file}}};
        struct {
            const char *line;
            QByteArray contentType;
            QByteArray accept;
            QByteArray authorization;
            QByteArray body;
        } const expected[] = {
            {"GET /assets/data/appConfig.json", {}, {}, {}, {}},
            {"GET /api-server/api/vToken/CheckVersion", {}, {}, {}, {}},
            {"POST /auth-server/oauth2/device?group_id=FC8CBC92-38FC-439D-A3B2-E063E1F82181"
             "&applicationName=paperLESS%20vTOKEN",
             form, {}, {}, {}},
            {"POST /auth-server/oauth2/token", form, {}, {},
             "grant_type=urn%3Aietf%3Aparams%3Aoauth%3Agrant-type%3Adevice_code&device_code=the%20device%2Fcode%2B"
             "&group_id=FC8CBC92-38FC-439D-A3B2-E063E1F82181"},
            {"GET /assets/data/appConfig.json", {}, {}, {}, {}},
            {"GET /api-server/api/certificates/get", {}, json, token, {}},
            {"POST /api-server/api/signingsession/CreateSession", json, json, token, "{}"},
            {"POST /api-server/api/file/uploadjson", json, json, token, QJsonDocument(upload).toJson()},
            {"POST /api-server/api/paperlessfilessign/sign", json, json, token,
             R"({"signingSessionId":"the/session",)"
             R"("pssparams":{"hashalgorithm":"sha256","maskalgorithm":"mgf1sha256","saltlength":"32"}})"},
            {"GET /api-server/api/paperlessfilessign/signingParams/the%2Fsession", {}, json, token, {}},
            {"POST /api-server/api/paperlessfilessign/authorize", json, json, token,
             R"({"signingSessionId":"the/session","authorizationCode":"123456"})"},
            {"GET /api-server/api/file/download/the%2Ffile", {}, "application/octet-stream", token, {}},
        };
        QCOMPARE(m_server->requests.size(), qsizetype(std::size(expected)));
        for (size_t i = 0; i < std::size(expected); ++i) {
            const OddServer::Request &sent = m_server->requests.at(qsizetype(i));
            QCOMPARE(sent.line, QByteArray(expected[i].line) + " HTTP/1.1");
            QCOMPARE(sent.headers.value("user-agent"),
                     QByteArray("vToken-x64/1.0.9581.20968 (Linux; x64) vtoken-linux/" VTOKEN_VERSION));
            QCOMPARE(sent.headers.value("x-machine-id"), machineId);
            QCOMPARE(sent.headers.value("content-type"), expected[i].contentType);
            QCOMPARE(sent.headers.value("accept"), expected[i].accept);
            QCOMPARE(sent.headers.value("authorization"),
                     expected[i].authorization.isEmpty() ? QByteArray() : "Bearer " + expected[i].authorization);
            if (expected[i].contentType == json) {
                QCOMPARE(QJsonDocument::fromJson(sent.body), QJsonDocument::fromJson(expected[i].body));
            } else {
                QCOMPARE(sent.body, expected[i].body);
            }
        }
    }

    void digestInfo()
    {
        startApp();
        QVERIFY(signIn());
        const ModuleClient::SignRequest request = pkcs1Request(keyId());
        const ModuleClient client(request);
        QTRY_VERIFY(m_app->asksForCode());
        const QJsonObject file = QJsonDocument::fromJson(m_server->last(u"uploadjson"_s).body)
                                     .object()["files"_L1][0].toObject();
        QCOMPARE(file["name"_L1].toString(), u"data.digestinfo.pkcs1"_s);
        QCOMPARE(QByteArray::fromBase64(file["content"_L1].toString().toLatin1()), request.data);
        QCOMPARE(m_server->last(u"sign"_s).body, QByteArray(R"({"signingSessionId":"the/session"})"));
    }

    void rememberedAccount()
    {
        startApp();
        QVERIFY(signIn());
        QVERIFY(m_server->last(u"device"_s).line.contains("?group_id="));
        m_app.reset();

        startApp();
        QVERIFY(signIn());
        QVERIFY(m_server->last(u"device"_s).line.contains("?client_id=the-account&applicationName="));
        QVERIFY(m_server->last(u"token"_s).body.endsWith("&client_id=the-account"));
    }

    void rememberedAccountIsRefused()
    {
        Sandbox::writeSettings(m_server->root(), m_pki.filePath(u"tls-ca.pem"_s), u"deleted-account"_s);
        m_server->answer(u"device"_s, {Answer{.status = 400, .body = R"({"error":"invalid_client"})"},
                                       Answer{.body = QJsonDocument(m_server->usual(u"device"_s)).toJson()}});
        startApp();
        QVERIFY(signIn());
        QCOMPARE(m_server->count(u"device"_s), 2);
        QVERIFY(m_server->last(u"device"_s).line.contains("?group_id="));
        QVERIFY(m_server->last(u"token"_s).body.contains("&group_id="));
    }

    void cookies()
    {
        m_server->answer(u"CheckVersion"_s, {Answer{.body = "{}", .header = "Set-Cookie: affinity=7; path=/; HttpOnly"}});
        startApp();
        QVERIFY(signIn());
        QCOMPARE(m_server->last(u"certificates"_s).headers.value("cookie"), QByteArray("affinity=7"));

        // They belong to the session, and it is over.
        m_app->agent().signOut();
        m_server->answerAsUsual();
        QVERIFY(signIn());
        QVERIFY(!m_server->last(u"certificates"_s).headers.contains("cookie"));
    }

    // --- polling -----------------------------------------------------------------

    void pollInterval()
    {
        QJsonObject device = m_server->usual(u"device"_s);
        device.insert(u"interval"_s, 2);
        m_server->answer(u"device"_s, device);
        startApp();
        m_app->agent().signIn();
        QTRY_COMPARE(m_app->loginPhase(), LoginPhase::WaitingForApproval);
        QTest::qWait(1000);
        QCOMPARE(m_server->count(u"token"_s), 0);
        QTRY_COMPARE(m_app->loginPhase(), LoginPhase::SignedIn);
    }

    void slowDown()
    {
        m_server->answer(u"token"_s, {Answer{.status = 400, .body = R"({"error":"slow_down"})"}});
        CoreOptions options;
        options.pollInterval = std::chrono::milliseconds(100);
        startApp(options);
        m_app->agent().signIn();
        QTest::qWait(1000);
        // After 100, 300, 600, 1000 … ms, and not every 100 ms.
        QVERIFY(m_server->count(u"token"_s) >= 2);
        QVERIFY(m_server->count(u"token"_s) <= 4);
    }

    void networkTroubleWhilePolling()
    {
        const QJsonDocument usual(m_server->usual(u"token"_s));
        m_server->answer(u"token"_s, {Answer{.cutAfter = 0}, Answer{.body = "{\"acce", .cutAfter = 3},
                                      Answer{.status = 400, .body = R"({"error":"authorization_pending"})"},
                                      Answer{.body = usual.toJson()}});
        startApp();
        QVERIFY(signIn());
    }

    void nobodyApproves()
    {
        QJsonObject device = m_server->usual(u"device"_s);
        device.insert(u"expires_in"_s, 1);
        m_server->answer(u"device"_s, device);
        m_server->answer(u"token"_s, {Answer{.status = 400, .body = R"({"error":"authorization_pending"})"}});
        startApp();
        QElapsedTimer clock;
        clock.start();
        QVERIFY(!signIn());
        QVERIFY(clock.elapsed() >= 1000);
        QCOMPARE(m_app->agent().login().problem, Problem::SignInFailed);
        const int polls = m_server->count(u"token"_s);
        QTest::qWait(200);
        QCOMPARE(m_server->count(u"token"_s), polls);
    }

    void unknownRefusal()
    {
        m_server->answer(u"token"_s, {Answer{.status = 400, .body = "not even JSON"}});
        startApp();
        QVERIFY(!signIn());
        QCOMPARE(m_app->agent().login().problem, Problem::SignInFailed);
    }

    // --- addresses -----------------------------------------------------------------

    void redirect()
    {
        m_server->answer(u"appConfig"_s,
                         {Answer{.status = 302, .header = "Location: " + m_server->root().toLatin1() + "/elsewhere"}});
        startApp();
        QVERIFY(!signIn());
        QCOMPARE(m_app->agent().login().problem, Problem::ServerError);
        QCOMPARE(m_server->requests.size(), 1);
    }

    void insecureAddresses_data()
    {
        QTest::addColumn<QString>("call");
        QTest::addColumn<QString>("field");
        QTest::newRow("API") << u"appConfig"_s << u"apiUrl"_s;
        QTest::newRow("authorization server") << u"appConfig"_s << u"authorizationServerUrl"_s;
        QTest::newRow("approval page") << u"device"_s << u"verification_uri"_s;
        QTest::newRow("complete approval page") << u"device"_s << u"verification_uri_complete"_s;
    }
    void insecureAddresses()
    {
        QFETCH(const QString, call);
        QFETCH(const QString, field);
        for (const QString &address : {u"http://127.0.0.1/"_s, u"file:///etc/passwd"_s, u"javascript:alert(1)"_s,
                                       u"https:"_s, u"nonsense"_s}) {
            m_app.reset();
            QJsonObject body = m_server->usual(call);
            body.insert(field, address);
            m_server->answer(call, body);
            startApp();
            expectWarning(field + u" is a string instead of an https address"_s);
            QVERIFY(!signIn());
            QCOMPARE(m_app->agent().login().problem, Problem::ServerError);
            QVERIFY(m_app->openedUrls.isEmpty());
        }
    }

    void insecureRoot()
    {
        Sandbox::writeSettings(m_server->root().replace(u"https"_s, u"http"_s), {});
        startApp();
        expectWarning(u"not sent, the address is not https"_s);
        QVERIFY(!signIn());
        QCOMPARE(m_app->agent().login().problem, Problem::NoConnection);
    }

    void accessTokenWithoutUsefulClaims_data()
    {
        QTest::addColumn<QByteArray>("accessToken");
        const auto withClaims = [](const char *claims) {
            return "head." + QByteArray(claims).toBase64(QByteArray::Base64UrlEncoding) + ".tail";
        };
        QTest::newRow("not a JWT") << QByteArray("opaque");
        QTest::newRow("no JSON in it") << QByteArray("a.b.c");
        QTest::newRow("no claims") << withClaims("{}");
        QTest::newRow("insecure address") << withClaims("{\"base_uri\":\"http://127.0.0.1/\"}");
        QTest::newRow("wrong types") << withClaims(R"({"base_uri":7,"issued_for":[]})");
    }
    void accessTokenWithoutUsefulClaims()
    {
        QFETCH(const QByteArray, accessToken);
        QJsonObject body = m_server->usual(u"token"_s);
        body.insert(u"access_token"_s, QString::fromLatin1(accessToken));
        body.remove(u"expires_in"_s);
        m_server->answer(u"token"_s, body);
        startApp();
        QVERIFY(signIn()); // it goes on with the address that it has
        QCOMPARE(m_server->last(u"certificates"_s).headers.value("authorization"), "Bearer " + accessToken);
        QVERIFY(!Sandbox::read(Sandbox::config() + u"/vtokenrc"_s).contains("ClientId=t"));
    }

    // --- answers -------------------------------------------------------------------

    void nonsense_data()
    {
        QTest::addColumn<QString>("call");
        QTest::addColumn<QByteArray>("body");
        const std::pair<const char *, QByteArray> bodies[] = {
            {"nothing", ""},
            {"null", "null"},
            {"list", "[1]"},
            {"empty object", "{}"},
            {"null response", R"({"response":null})"},
            {"list as response", R"({"response":[{}]})"},
            {"empty response", R"({"response":{}})"},
            {"half an object", "{\"response\":{\"file"},
            {"binary", QByteArray("\x00\xff\xfe\x00", 4)},
            {"web page", "<html><head><title>Sorry</title></head><body>" + QByteArray(100'000, 'x') + "</body></html>"},
            {"deep", QByteArray(100'000, '[')},
        };
        for (const char *call : {"appConfig", "CheckVersion", "device", "token", "certificates", "CreateSession",
                                 "uploadjson", "sign", "signingParams", "authorize", "download"}) {
            for (const auto &[name, body] : bodies)
                QTest::addRow("%s: %s", call, name) << QString::fromLatin1(call) << body;
        }
    }
    void nonsense()
    {
        QFETCH(const QString, call);
        QFETCH(const QByteArray, body);
        m_server->answer(call, {Answer{.body = body}});
        startApp();
        const QStringList signInCalls = {u"appConfig"_s, u"device"_s, u"token"_s, u"certificates"_s};
        QCOMPARE(signIn(), !signInCalls.contains(call));
        if (signInCalls.contains(call)) {
            QCOMPARE(m_app->agent().login().problem, Problem::ServerError);
            return;
        }
        // The rest is for signing, or does not matter.
        ModuleClient client(pkcs1Request(keyId()));
        QVERIFY(waitFor([&] { return client.isOver() || m_app->asksForCode(); }));
        if (m_app->asksForCode()) {
            QCOMPARE(m_app->prompt().method, call == u"signingParams" ? CodePrompt::Method::Unknown
                                                                      : CodePrompt::Method::Authenticator);
            m_app->enter("123456");
        }
        QTRY_COMPARE(client.status(), int(VTK_ERR_FAILED));
        const QStringList needed = {u"CreateSession"_s, u"uploadjson"_s, u"authorize"_s};
        QCOMPARE(m_app->prompt().problem,
                 needed.contains(call) ? Problem::ServerError : Problem::CertificateMismatch);
    }

    void whatWasWrong_data()
    {
        QTest::addColumn<QByteArray>("body");
        QTest::addColumn<QString>("warning");
        QTest::newRow("renamed") << QByteArray(R"({"response":{"fileID":"x","size":3}})")
                                 << u"fileId is missing, instead there is an object with: fileID, size"_s;
        QTest::newRow("wrong type") << QByteArray(R"({"response":{"fileId":{"value":"x"}}})")
                                    << u"fileId is an object instead of a string"_s;
        QTest::newRow("no JSON") << QByteArray("<title>Maintenance</title>") << u"no JSON but: Maintenance"_s;
    }
    void whatWasWrong()
    {
        QFETCH(const QByteArray, body);
        QFETCH(const QString, warning);
        m_server->answer(u"uploadjson"_s, {Answer{.body = body}});
        startApp();
        QVERIFY(signIn());
        expectWarning(u"^api/file/uploadjson: "_s + warning);
        ModuleClient client(pkcs1Request(keyId()));
        QTRY_COMPARE(client.status(), int(VTK_ERR_FAILED));
    }

    /// Everything that is usually wrapped in "response" is not, and the other way round.
    void otherWrapping()
    {
        for (const QString &call : {u"CheckVersion"_s, u"certificates"_s, u"CreateSession"_s, u"uploadjson"_s,
                                    u"authorize"_s})
            m_server->answer(call, m_server->usual(call)[u"response"].toObject());
        m_server->answer(u"signingParams"_s, QJsonObject{{u"response"_s, m_server->usual(u"signingParams"_s)}});
        startApp();
        QVERIFY(signIn());
        QCOMPARE(m_app->agent().certificates().size(), 1);
        ModuleClient client(pkcs1Request(keyId()));
        QTRY_VERIFY(m_app->asksForCode());
        QCOMPARE(m_app->prompt().method, CodePrompt::Method::Authenticator);
        m_app->enter("123456");
        QTRY_COMPARE(m_server->count(u"download"_s), 1);
    }

    void otherTypes()
    {
        // The original would take them, too.
        QJsonObject device = m_server->usual(u"device"_s);
        device.insert(u"expires_in"_s, u"600"_s);
        m_server->answer(u"device"_s, device);
        m_server->answer(u"CreateSession"_s, QJsonObject{{u"response"_s, QJsonObject{{u"signingSessionId"_s, 17}}}});
        m_server->answer(u"authorize"_s,
                         QJsonObject{{u"response"_s, QJsonObject{{u"authorizationSucceded"_s, u"True"_s}}}});
        startApp();
        QVERIFY(signIn());
        ModuleClient client(pkcs1Request(keyId()));
        QTRY_VERIFY(m_app->asksForCode());
        QVERIFY(m_server->last(u"signingParams"_s).line.contains("/signingParams/17 "));
        m_app->enter("123456");
        QTRY_COMPARE(m_server->count(u"download"_s), 1);
    }

    void hugeNumbers()
    {
        QJsonObject device = m_server->usual(u"device"_s);
        device.insert(u"expires_in"_s, 1e300);
        m_server->answer(u"device"_s, device);
        QJsonObject token = m_server->usual(u"token"_s);
        token.insert(u"expires_in"_s, 1e300);
        m_server->answer(u"token"_s, token);
        startApp();
        QVERIFY(signIn());
        QTest::qWait(50);
        QCOMPARE(m_app->loginPhase(), LoginPhase::SignedIn); // not expired already
    }

    void certificates()
    {
        const QJsonObject good = m_server->usual(u"certificates"_s)["response"_L1]["certificates"_L1][0].toObject();
        const QJsonArray list = {QJsonObject{}, u"text"_s, QJsonObject{{u"value"_s, u"%%%"_s}},
                                 QJsonObject{{u"value"_s, u"MIIB"_s}}, good};
        m_server->answer(u"certificates"_s, QJsonObject{{u"response"_s, QJsonObject{{u"certificates"_s, list}}}});
        startApp();
        QVERIFY(signIn());
        QCOMPARE(m_app->agent().certificates().size(), 1);
        QCOMPARE(m_app->agent().certificates().first().id, keyId());
    }

    void answerCutOff()
    {
        m_server->answer(u"uploadjson"_s, {Answer{.body = QByteArray(1000, 'x'), .cutAfter = 10}});
        startApp();
        QVERIFY(signIn());
        ModuleClient client(pkcs1Request(keyId()));
        QTRY_COMPARE(client.status(), int(VTK_ERR_FAILED));
        QCOMPARE(m_app->prompt().problem, Problem::NoConnection);
    }

    void signatures_data()
    {
        QTest::addColumn<QByteArray>("signature");
        QTest::addColumn<bool>("isGood");
        QTest::addColumn<QString>("warning");
        const QString key = m_pki.filePath(u"user.key"_s);
        const QByteArray good = sign(QCryptographicHash::hash("something", QCryptographicHash::Sha256), key);
        const QByteArray other = sign(QCryptographicHash::hash("something else", QCryptographicHash::Sha256), key);
        QByteArray altered = good;
        altered[100] = char(~altered.at(100));
        const QString byNobody = u"was made with the key of none of the certificates"_s;
        QTest::newRow("good") << good << true << QString();
        QTest::newRow("altered") << altered << false << byNobody;
        QTest::newRow("empty") << QByteArray() << false << byNobody;
        QTest::newRow("too short") << good.first(255) << false << byNobody;
        QTest::newRow("too long") << good + '\0' << false << byNobody;
        QTest::newRow("of something else") << other << false << u"but over something else or with another salt"_s;
    }
    void signatures()
    {
        QFETCH(const QByteArray, signature);
        QFETCH(const bool, isGood);
        QFETCH(const QString, warning);
        m_server->answer(u"download"_s, {Answer{.body = signature}});
        startApp();
        QVERIFY(signIn());
        if (!isGood)
            expectWarning(warning);
        ModuleClient client(pkcs1Request(keyId()));
        QTRY_VERIFY(m_app->asksForCode());
        m_app->enter("123456");
        QTRY_COMPARE(client.status(), int(isGood ? VTK_OK : VTK_ERR_FAILED));
        QCOMPARE(m_app->prompt().problem, isGood ? Problem::None : Problem::CertificateMismatch);
    }
};

int main(int argc, char *argv[])
{
    return runTest<OddServerTest>(argc, argv);
}

#include "test_oddserver.moc"
