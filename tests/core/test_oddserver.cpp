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

Q_DECLARE_METATYPE(Answer)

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

    /// Of what pkcs1Request() asks for.
    QByteArray goodSignature() const
    {
        return sign(QCryptographicHash::hash("something", QCryptographicHash::Sha256), m_pki.filePath(u"user.key"_s));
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

    static Answer answerWith(const QJsonObject &body, int status = 200)
    {
        return {.status = status, .body = QJsonDocument(body).toJson(QJsonDocument::Compact)};
    }

    Answer usual(const QString &call) const
    {
        return call == u"download" ? Answer{.body = QByteArray(256, '\0')} : answerWith(m_server->usual(call));
    }

    /// webSIGN does not accept a code.
    static Answer refusal(const QString &errorCode)
    {
        return answerWith({{u"response"_s, QJsonObject{{u"authorizationSucceded"_s, false}, {u"errorCode"_s, errorCode}}}});
    }

    /// What webSIGN's web app would show to its user. It can come with any answer.
    static Answer notification(const char *kind, const QString &text)
    {
        return answerWith({{u"notifications"_s, QJsonObject{{QLatin1StringView(kind), QJsonArray{text}}}},
                           {u"response"_s, QJsonValue::Null}});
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

    void rememberedAccountIsRefused_data()
    {
        QTest::addColumn<int>("status");
        QTest::newRow("as OAuth does it") << 400;
        QTest::newRow("by falling over it") << 500;
    }
    void rememberedAccountIsRefused()
    {
        QFETCH(const int, status);
        Sandbox::writeSettings(m_server->root(), m_pki.filePath(u"tls-ca.pem"_s), u"deleted-account"_s);
        m_server->answer(u"device"_s, {Answer{.status = status, .body = R"({"error":"invalid_client"})"},
                                       usual(u"device"_s)});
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

    /// While the user does something else a connection can die without anybody
    /// noticing, and the next request would go nowhere.
    void noConnectionWaitsForTheUser()
    {
        QJsonObject byEmail = m_server->usual(u"signingParams"_s);
        byEmail.insert(u"authorizationMechanism"_s, u"OTP over email"_s);
        m_server->answer(u"signingParams"_s, byEmail);
        m_server->answer(u"authorize"_s, {refusal(u"authorization_failed"_s), usual(u"authorize"_s)});
        startApp();
        QVERIFY(signIn());
        const ModuleClient client(pkcs1Request(keyId()));
        QTRY_VERIFY(m_app->asksForCode());
        m_app->agent().resendCode(m_app->prompt().id);
        QTRY_COMPARE(m_server->count(u"resendAuthorizationCode"_s), 1);
        QTRY_VERIFY(m_app->prompt().canResend);
        m_app->enter("000000");
        QTRY_VERIFY(m_app->prompt().problem == Problem::WrongCode);
        m_app->enter("123456");
        QTRY_COMPARE(m_server->count(u"download"_s), 1);

        const QStringList thenTheUser = {u"certificates"_s, u"signingParams"_s, u"resendAuthorizationCode"_s,
                                         u"authorize"_s, u"download"_s};
        for (qsizetype i = 0; i + 1 < m_server->requests.size(); ++i) {
            const OddServer::Request &request = m_server->requests.at(i);
            const bool isKept = request.connection == m_server->requests.at(i + 1).connection;
            QVERIFY2(isKept != thenTheUser.contains(request.call), qPrintable(request.call));
        }
    }

    /// webSIGN may have to send an SMS or to wait for others, so it gets more
    /// time than during the sign-in.
    void patience()
    {
        CoreOptions options = TestApp::quickOptions();
        QCOMPARE(options.apiTransfer, std::chrono::seconds(100)); // like the original
        options.transfer = std::chrono::milliseconds(300);
        options.apiTransfer = std::chrono::milliseconds(1500);
        for (const QString &call : {u"certificates"_s, u"sign"_s, u"authorize"_s, u"download"_s}) {
            Answer slow = usual(call);
            slow.delay = 700;
            m_server->answer(call, {slow});
        }
        startApp(options);
        QVERIFY(signIn());
        const ModuleClient client(pkcs1Request(keyId()));
        QTRY_VERIFY(m_app->asksForCode());
        m_app->enter("123456");
        QTRY_COMPARE(m_app->prompt().phase, PromptPhase::Failed);
        QCOMPARE(m_app->prompt().problem, Problem::ServerError); // zeros are no signature, but they have arrived

        m_app->agent().signOut();
        Answer silent = usual(u"appConfig"_s);
        silent.delay = 700;
        m_server->answer(u"appConfig"_s, {silent});
        QVERIFY(!signIn());
        QCOMPARE(m_app->agent().login().problem, Problem::NoConnection);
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
        QCOMPARE(m_app->prompt().problem, Problem::ServerError);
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
        startApp();
        QVERIFY(signIn());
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
        QTest::addColumn<QString>("warning"); // unless it is good
        const QByteArray good = goodSignature();
        const QByteArray other = sign(QCryptographicHash::hash("something else", QCryptographicHash::Sha256),
                                      m_pki.filePath(u"user.key"_s));
        QByteArray altered = good;
        altered[100] = char(~altered.at(100));
        QTest::newRow("good") << good << QString();
        QTest::newRow("altered") << altered << u"was made with the key of none of the certificates"_s;
        QTest::newRow("empty") << QByteArray() << u"no signature but 0 bytes"_s;
        QTest::newRow("too short") << good.first(255) << u"no signature but 255 bytes"_s;
        QTest::newRow("too long") << good + '\0' << u"no signature but 257 bytes"_s;
        QTest::newRow("a text") << QByteArray("Try again later.") << u"no signature but 16 bytes: Try again later."_s;
        QTest::newRow("of something else") << other << u"but over something else or with another salt"_s;
    }
    void signatures()
    {
        QFETCH(const QByteArray, signature);
        QFETCH(const QString, warning);
        const bool isGood = warning.isEmpty();
        m_server->answer(u"download"_s, {Answer{.body = signature}});
        startApp();
        QVERIFY(signIn());
        if (!isGood)
            expectWarning(warning);
        ModuleClient client(pkcs1Request(keyId()));
        QTRY_VERIFY(m_app->asksForCode());
        m_app->enter("123456");
        QTRY_COMPARE(client.status(), int(isGood ? VTK_OK : VTK_ERR_FAILED));
        QCOMPARE(m_app->prompt().problem, isGood ? Problem::None : Problem::ServerError);
    }

    // --- errors --------------------------------------------------------------------

    void codeMeetsAnError_data()
    {
        QTest::addColumn<int>("status");
        QTest::addColumn<bool>("isFirstTry");
        QTest::addColumn<Problem>("problem");
        QTest::addColumn<int>("sessions"); // one more than before if there is another try in a new one, or 0 if it is over
        QTest::newRow("400, perhaps a wrong code") << 400 << true << Problem::WrongCode << 2;
        QTest::newRow("403, forbidden") << 403 << true << Problem::ServerError << 0;
        QTest::newRow("403, forbidden, later") << 403 << false << Problem::ServerError << 0;
        QTest::newRow("404, the session is gone") << 404 << true << Problem::ServerError << 2;
        QTest::newRow("424, others have failed") << 424 << true << Problem::ServerError << 1;
        QTest::newRow("429, too many requests") << 429 << true << Problem::ServerError << 1;
        QTest::newRow("500") << 500 << true << Problem::ServerError << 0;
        QTest::newRow("500, no second try in a session") << 500 << false << Problem::ServerError << 2;
    }
    void codeMeetsAnError()
    {
        QFETCH(const int, status);
        QFETCH(const bool, isFirstTry);
        QFETCH(const Problem, problem);
        QFETCH(const int, sessions);
        QList<Answer> answers = {Answer{.status = status, .body = R"({"error":"whatever"})"}, usual(u"authorize"_s)};
        if (!isFirstTry)
            answers.prepend(refusal(u"authorization_failed"_s));
        m_server->answer(u"authorize"_s, answers);
        m_server->answer(u"download"_s, {Answer{.body = goodSignature()}});
        startApp();
        QVERIFY(signIn());
        ModuleClient client(pkcs1Request(keyId()));
        QTRY_VERIFY(m_app->asksForCode());
        if (!isFirstTry) {
            m_app->enter("000000");
            QTRY_COMPARE(m_app->prompt().problem, Problem::WrongCode);
        }
        const int left = m_app->prompt().attemptsLeft;
        m_app->enter("123456");
        if (sessions == 0) {
            QTRY_COMPARE(client.status(), int(VTK_ERR_FAILED));
            QCOMPARE(m_app->prompt().problem, problem);
            return;
        }
        QTRY_VERIFY(m_app->prompt().attemptsLeft < left && m_app->asksForCode());
        QCOMPARE(m_app->prompt().problem, problem);
        QCOMPARE(m_server->count(u"CreateSession"_s), sessions);
        m_app->enter("123456"); // it was not wrong
        QTRY_COMPARE(client.status(), int(VTK_OK));
    }

    /// webSIGN has a reason, and says so in words.
    void explanations_data()
    {
        QTest::addColumn<QString>("call");
        QTest::addColumn<Answer>("answer");
        QTest::addColumn<QString>("explanation");
        const QString text = u"Your subscription has no signatures left."_s;
        for (const char *call : {"CreateSession", "uploadjson", "sign", "authorize", "download"})
            QTest::addRow("%s", call) << QString::fromLatin1(call) << notification("errorNotifications", text) << text;
        QTest::newRow("forbidden") << u"CreateSession"_s << answerWith({{u"error"_s, text}}, 403) << text;
        QTest::newRow("forbidden code") << u"authorize"_s << answerWith({{u"error"_s, text}}, 403) << text;
        QTest::newRow("only a warning") << u"uploadjson"_s << notification("warningNotifications", text) << QString();
        QTest::newRow("a key for a text of the web app")
            << u"sign"_s << notification("errorNotifications", u"notification.process"_s) << QString();
        QTest::newRow("another error") << u"CreateSession"_s << answerWith({{u"error"_s, text}}, 500) << QString();
        QTest::newRow("tricky") << u"sign"_s << notification("errorNotifications", u"No\n more \u202E"_s + QString(500, u'x'))
                                << QString(u"No more "_s + QString(92, u'x') + u'…' + QString(99, u'x'));
        QTest::newRow("strange") << u"sign"_s
                                 << answerWith({{u"notifications"_s, QJsonObject{{u"errorNotifications"_s, QJsonArray{7}}}}})
                                 << QString();
    }
    void explanations()
    {
        QFETCH(const QString, call);
        QFETCH(const Answer, answer);
        QFETCH(const QString, explanation);
        m_server->answer(call, {answer});
        startApp();
        QVERIFY(signIn());
        ModuleClient client(pkcs1Request(keyId()));
        QVERIFY(waitFor([&] { return client.isOver() || m_app->asksForCode(); }));
        if (m_app->asksForCode()) // not if webSIGN has refused already
            m_app->enter("123456");
        QTRY_COMPARE(client.status(), int(VTK_ERR_FAILED));
        QCOMPARE(m_app->prompt().problem, Problem::ServerError);
        QCOMPARE(m_app->prompt().explanation, explanation);
    }

    void explanationsAreLogged()
    {
        m_server->answer(u"sign"_s, {notification("warningNotifications", u"notification.rekeyMessage 123456"_s)});
        startApp();
        QVERIFY(signIn());
        expectWarning(u"^webSIGN says, warningNotifications: notification.rekeyMessage <6 characters>$"_s);
        const ModuleClient client(pkcs1Request(keyId()));
        QTRY_VERIFY(m_app->asksForCode()); // it was only a warning
        QCOMPARE(m_app->prompt().explanation, QString());
    }

    void explanationWhileSigningIn()
    {
        const QString text = u"This account is closed."_s;
        m_server->answer(u"certificates"_s, {answerWith({{u"error"_s, text}}, 403)});
        startApp();
        QVERIFY(!signIn());
        QCOMPARE(m_app->agent().login().problem, Problem::ServerError);
        QCOMPARE(m_app->agent().login().explanation, text);
        m_server->answerAsUsual();
        QVERIFY(signIn());
        QCOMPARE(m_app->agent().login().explanation, QString());
    }

    void explanationOfAFailedResend()
    {
        QJsonObject byEmail = m_server->usual(u"signingParams"_s);
        byEmail.insert(u"authorizationMechanism"_s, u"OTP over email"_s);
        m_server->answer(u"signingParams"_s, byEmail);
        const QString text = u"Please wait a minute."_s;
        m_server->answer(u"resendAuthorizationCode"_s, {notification("errorNotifications", text), Answer{}});
        startApp();
        QVERIFY(signIn());
        const ModuleClient client(pkcs1Request(keyId()));
        QTRY_VERIFY(m_app->asksForCode());
        m_app->agent().resendCode(m_app->prompt().id);
        QTRY_COMPARE(m_app->prompt().problem, Problem::ResendFailed);
        QCOMPARE(m_app->prompt().explanation, text);
        m_app->agent().resendCode(m_app->prompt().id);
        QTRY_COMPARE(m_app->prompt().problem, Problem::None);
        QCOMPARE(m_app->prompt().explanation, QString());
    }

    // --- the refresh token --------------------------------------------------------------

    /// Nobody has seen one from webSIGN yet. This is how OAuth wants it.
    void refreshToken()
    {
        QJsonObject tokens = m_server->usual(u"token"_s);
        tokens.insert(u"refresh_token"_s, u"it's/a+token&more"_s);
        m_server->answer(u"token"_s, tokens);
        m_server->answer(u"CreateSession"_s,
                         {Answer{.status = 401}, answerWith(m_server->usual(u"CreateSession"_s))});
        startApp();
        QVERIFY(signIn());
        tokens = {{u"access_token"_s, u"another-one"_s}};
        m_server->answer(u"token"_s, tokens);
        const ModuleClient client(pkcs1Request(keyId()));
        QTRY_VERIFY(m_app->asksForCode());

        const OddServer::Request request = m_server->last(u"token"_s);
        QCOMPARE(request.line, "POST /auth-server/oauth2/token HTTP/1.1");
        QCOMPARE(request.headers.value("content-type"), "application/x-www-form-urlencoded");
        QCOMPARE(request.body,
                 "grant_type=refresh_token&refresh_token=it%27s%2Fa%2Btoken%26more&client_id=the-account");
        QVERIFY(!request.headers.contains("authorization"));
        QCOMPARE(m_server->last(u"CreateSession"_s).headers.value("authorization"), "Bearer another-one");
    }

    void refreshTokenThatDoesNotHelp_data()
    {
        QTest::addColumn<QList<Answer>>("tokens");
        QTest::newRow("no access token") << QList<Answer>{answerWith({{u"token_type"_s, u"Bearer"_s}})};
        QTest::newRow("nonsense") << QList<Answer>{Answer{.body = "<html>"}};
        QTest::newRow("the same again") << QList<Answer>{answerWith(m_server->usual(u"token"_s))};
    }
    void refreshTokenThatDoesNotHelp()
    {
        QFETCH(const QList<Answer>, tokens);
        QJsonObject first = m_server->usual(u"token"_s);
        first.insert(u"refresh_token"_s, u"refresh"_s);
        m_server->answer(u"token"_s, first);
        m_server->answer(u"CreateSession"_s, {Answer{.status = 401}});
        startApp();
        QVERIFY(signIn());
        m_server->answer(u"token"_s, tokens);
        const ModuleClient client(pkcs1Request(keyId()));
        QTRY_COMPARE(m_app->loginPhase(), LoginPhase::Idle);
        QCOMPARE(m_app->agent().login().requester, QCoreApplication::applicationName());
        QCOMPARE(m_server->count(u"token"_s), 2);
    }
};

int main(int argc, char *argv[])
{
    return runTest<OddServerTest>(argc, argv);
}

#include "test_oddserver.moc"
