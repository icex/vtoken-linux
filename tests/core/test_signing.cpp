// SPDX-License-Identifier: GPL-3.0-or-later
//
// One signature: the popup, the code, webSIGN's answers.
#include "otherprogram.h"
#include "sandbox.h"
#include "testapp.h"

#include <QElapsedTimer>
#include <QRegularExpression>

#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/rsa.h>

#include <memory>

using namespace vtoken;
using namespace Qt::StringLiterals;
using Phase = CodePrompt::Phase;

namespace {

/// Checks a signature the way whoever receives it does: from the message.
bool isSignatureOf(const QByteArray &message, const QByteArray &signature, const QString &certificateFile,
                   const char *hash, int saltLength = -1)
{
    const QByteArray pem = Sandbox::read(certificateFile);
    const std::unique_ptr<BIO, decltype(&BIO_free)> input(BIO_new_mem_buf(pem.constData(), int(pem.size())), BIO_free);
    const std::unique_ptr<X509, decltype(&X509_free)> certificate(
        PEM_read_bio_X509(input.get(), nullptr, nullptr, nullptr), X509_free);
    const std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> context(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    EVP_PKEY_CTX *parameters = nullptr;
    if (EVP_DigestVerifyInit_ex(context.get(), &parameters, hash, nullptr, nullptr,
                                X509_get0_pubkey(certificate.get()), nullptr)
        != 1)
        return false;
    if (saltLength >= 0) {
        EVP_PKEY_CTX_set_rsa_padding(parameters, RSA_PKCS1_PSS_PADDING);
        EVP_PKEY_CTX_set_rsa_pss_saltlen(parameters, saltLength);
    }
    const auto bytes = [](const QByteArray &array) { return reinterpret_cast<const unsigned char *>(array.constData()); };
    return EVP_DigestVerify(context.get(), bytes(signature), size_t(signature.size()), bytes(message),
                            size_t(message.size()))
        == 1;
}

QByteArray signatureIn(const ModuleClient &client)
{
    PayloadReader reader(client.payload());
    const QByteArray signature = reader.blob();
    return reader.atEnd() ? signature : QByteArray();
}

} // namespace

class SigningTest : public QObject
{
    Q_OBJECT

private:
    MockServer m_server;
    std::unique_ptr<TestApp> m_app;
    QByteArray m_key;

    void startApp(const CoreOptions &options = TestApp::quickOptions())
    {
        m_app = std::make_unique<TestApp>(options);
        QString error;
        QVERIFY2(m_app->agent().start(&error), qPrintable(error));
        QVERIFY(m_app->signIn(m_server));
    }

    void configure(const QString &name, const QJsonValue &value) { m_server.configure({{name, value}}); }

private Q_SLOTS:
    void init()
    {
        Sandbox::clear();
        Sandbox::writeSettings(m_server.root(), m_server.caFile());
        m_server.command("reset");
        m_key = m_server.keyId("user");
    }

    void cleanup()
    {
        m_app.reset();
        QCOMPARE(m_server.violations(), QStringList());
    }

    void signatures_data()
    {
        QTest::addColumn<QString>("signer");
        QTest::addColumn<QByteArray>("hashName");
        QTest::addColumn<QByteArray>("digestInfo"); // empty for PSS
        QTest::addColumn<int>("hash");
        QTest::addColumn<int>("salt");
        struct {
            const char *name;
            const char *digestInfo;
            int hash;
            int size;
        } const hashes[] = {
            {"sha1", "3021300906052b0e03021a05000414", VTK_HASH_SHA1, 20},
            {"sha256", "3031300d060960864801650304020105000420", VTK_HASH_SHA256, 32},
            {"sha384", "3041300d060960864801650304020205000430", VTK_HASH_SHA384, 48},
            {"sha512", "3051300d060960864801650304020305000440", VTK_HASH_SHA512, 64},
        };
        for (const auto &hash : hashes) {
            for (const char *signer : {"user", "other"}) { // RSA 2048 and 3072
                QTest::addRow("%s PKCS#1 %s", signer, hash.name)
                    << QString::fromLatin1(signer) << QByteArray(hash.name) << QByteArray::fromHex(hash.digestInfo)
                    << int(VTK_HASH_NONE) << -1;
                QTest::addRow("%s PSS %s", signer, hash.name)
                    << QString::fromLatin1(signer) << QByteArray(hash.name) << QByteArray() << hash.hash << hash.size;
            }
        }
        QTest::newRow("PSS without salt") << u"user"_s << QByteArray("sha256") << QByteArray() << int(VTK_HASH_SHA256)
                                          << 0;
        QTest::newRow("PSS with all the salt that fits")
            << u"user"_s << QByteArray("sha512") << QByteArray() << int(VTK_HASH_SHA512) << 256 - 64 - 2;
    }
    void signatures()
    {
        QFETCH(const QString, signer);
        QFETCH(const QByteArray, hashName);
        QFETCH(const QByteArray, digestInfo);
        QFETCH(const int, hash);
        QFETCH(const int, salt);
        m_server.configure({{u"certificates"_s, QJsonArray{u"user"_s, u"other"_s}}, {u"sign_with"_s, signer}});
        startApp();

        const QByteArray message = "a TLS handshake or a document";
        unsigned char digest[EVP_MAX_MD_SIZE];
        size_t size = 0;
        QCOMPARE(EVP_Q_digest(nullptr, hashName, nullptr, message.constData(), size_t(message.size()), digest, &size), 1);
        ModuleClient::SignRequest request;
        request.keyId = m_server.keyId(qPrintable(signer));
        request.data = digestInfo + QByteArray(reinterpret_cast<const char *>(digest), qsizetype(size));
        if (digestInfo.isEmpty()) {
            request.mechanism = VTK_MECH_RSA_PSS;
            request.hash = quint32(hash);
            request.mgfHash = quint32(hash);
            request.saltLength = quint32(salt);
        }
        ModuleClient client(request);
        QTRY_VERIFY(m_app->asksForCode());
        m_app->enter("123456");
        QTRY_COMPARE(client.status(), int(VTK_OK));
        const QString certificate = m_server.pki(qPrintable(signer + u".pem"_s));
        QVERIFY(isSignatureOf(message, signatureIn(client), certificate, hashName.constData(), salt));
    }

    void popup()
    {
        startApp();
        configure(u"delay_ms"_s, QJsonObject{{u"CreateSession"_s, 100}, {u"authorize"_s, 100}});
        ModuleClient client(pkcs1Request(m_key, "contract.pdf"));

        // It is there before webSIGN has answered.
        QTRY_VERIFY(m_app->agent().prompt());
        CodePrompt prompt = m_app->prompt();
        QVERIFY(prompt.id != 0);
        QCOMPARE(prompt.phase, Phase::Preparing);
        QCOMPARE(prompt.requester, QCoreApplication::applicationName());
        QCOMPARE(prompt.requesterIsBrowser, false);
        QCOMPARE(prompt.document, QString()); // only the signing page has the document
        QCOMPARE(prompt.certificate, u"Ștefan Țăranu-Test"_s);
        QCOMPARE(prompt.waiting, 0);
        QVERIFY(qAbs(prompt.startedAt.msecsTo(QDateTime::currentDateTimeUtc())) < 5000);

        QTRY_VERIFY(m_app->asksForCode());
        prompt = m_app->prompt();
        QCOMPARE(prompt.problem, Problem::None);
        QCOMPARE(prompt.method, CodePrompt::Method::Authenticator);
        QCOMPARE(prompt.attemptsLeft, 3);
        QCOMPARE(prompt.canResend, false);
        QVERIFY(!prompt.codeExpiresAt.isValid());

        m_app->enter("123 456"); // as authenticators show it
        QCOMPARE(m_app->prompt().phase, Phase::Checking);
        QTRY_COMPARE(client.status(), int(VTK_OK));
        QVERIFY(!m_app->agent().prompt());
        const QList<std::pair<QString, QString>> delivery = {{QCoreApplication::applicationName(), QString()}};
        QTRY_COMPARE(m_app->deliveries, delivery);
        for (const CodePrompt &shown : std::as_const(m_app->prompts))
            QCOMPARE(shown.id, prompt.id);
    }

    void documentName()
    {
        startApp();
        // It would read "invoice fdp.exe" and hide what comes before.
        const QString tricky = u"\n invoice \u202Efdp.exe\u0007 "_s + QString(500, u'x') + u".pdf"_s;
        Program signingPage(u"vtoken-sign"_s, ModuleClient::frame(pkcs1Request(m_key, tricky.toUtf8())));
        QTRY_VERIFY(m_app->asksForCode());
        const QString shown = m_app->prompt().document;
        QVERIFY(shown.startsWith(u"invoice fdp.exe xxx"_s));
        QVERIFY(shown.endsWith(u"xxx.pdf"_s));
        QVERIFY(shown.size() <= 80);

        m_app->enter("123456");
        QTRY_COMPARE(signingPage.status(), int(VTK_OK));
        const QList<std::pair<QString, QString>> delivery = {{u"vTOKEN"_s, shown}};
        QTRY_COMPARE(m_app->deliveries, delivery);
    }

    /// Nobody else has a reason to send one, and it could say anything.
    void documentNameFromAnotherProgram_data()
    {
        QTest::addColumn<QString>("file");
        for (const char *file : {"okular", "soffice.bin", "brave", "firefox", "some-signer"})
            QTest::newRow(file) << QString::fromLatin1(file);
    }
    void documentNameFromAnotherProgram()
    {
        QFETCH(const QString, file);
        startApp();
        Program program(file, ModuleClient::frame(pkcs1Request(m_key, "contract.pdf")));
        QTRY_VERIFY(m_app->agent().prompt());
        QCOMPARE(m_app->prompt().document, QString());
    }

    void methods_data()
    {
        QTest::addColumn<QString>("mechanism");
        QTest::addColumn<CodePrompt::Method>("method");
        QTest::addColumn<bool>("canResend");
        QTest::addColumn<QString>("destination");
        using Method = CodePrompt::Method;
        QTest::newRow("authenticator") << u"TOTP"_s << Method::Authenticator << false << QString();
        QTest::newRow("e-mail") << u"OTP over email"_s << Method::Email << true << QString();
        QTest::newRow("SMS") << u"OTP over SMS"_s << Method::Sms << true << u"07xx xxx x12"_s;
        QTest::newRow("none") << u"No OTP"_s << Method::None << false << QString();
        QTest::newRow("something new") << u"Carrier pigeon"_s << Method::Unknown << false << QString();
    }
    void methods()
    {
        QFETCH(const QString, mechanism);
        QFETCH(const CodePrompt::Method, method);
        QFETCH(const bool, canResend);
        QFETCH(const QString, destination);
        configure(u"mechanism"_s, mechanism);
        startApp();
        ModuleClient client(pkcs1Request(m_key));
        QTRY_VERIFY(m_app->asksForCode());
        const CodePrompt prompt = m_app->prompt();
        QCOMPARE(prompt.method, method);
        QCOMPARE(prompt.canResend, canResend);
        QCOMPARE(prompt.destination, destination);
        QCOMPARE(prompt.codeExpiresAt.isValid(), canResend);
        if (canResend)
            QVERIFY(qAbs(QDateTime::currentDateTimeUtc().secsTo(prompt.codeExpiresAt) - 300) <= 2);
        m_app->enter("123456");
        QTRY_COMPARE(client.status(), int(VTK_OK));
    }

    // --- codes -------------------------------------------------------------

    void wrongCode()
    {
        startApp();
        ModuleClient client(pkcs1Request(m_key));
        QTRY_VERIFY(m_app->asksForCode());
        const quint64 id = m_app->prompt().id;
        m_app->enter("000000");
        QTRY_COMPARE(m_app->prompt().problem, Problem::WrongCode);
        QCOMPARE(m_app->prompt().phase, Phase::EnterCode);
        QCOMPARE(m_app->prompt().attemptsLeft, 2);
        QCOMPARE(m_app->prompt().id, id);
        QCOMPARE(client.status(), -1);

        m_app->enter("123456");
        QTRY_COMPARE(client.status(), int(VTK_OK));
        QCOMPARE(m_server.count("CreateSession"), 1);
    }

    void threeWrongCodes()
    {
        startApp();
        ModuleClient client(pkcs1Request(m_key));
        for (int left = 2; left >= 0; --left) {
            QTRY_VERIFY(m_app->asksForCode());
            m_app->enter("000000");
            QTRY_COMPARE(m_app->prompt().attemptsLeft, left);
        }
        // The program knows at once, the user after a look at the popup.
        QTRY_COMPARE(client.status(), int(VTK_ERR_FAILED));
        QCOMPARE(m_app->prompt().phase, Phase::Failed);
        QCOMPARE(m_app->prompt().problem, Problem::WrongCode);
        QTest::qWait(100);
        m_app->enter("123456"); // too late
        QCOMPARE(m_app->prompt().phase, Phase::Failed);
        m_app->agent().cancelPrompt(m_app->prompt().id);
        QVERIFY(!m_app->agent().prompt());
        QCOMPARE(m_server.count("authorize"), 3);
    }

    void notACode_data()
    {
        QTest::addColumn<QString>("code");
        QTest::newRow("empty") << QString();
        QTest::newRow("too short") << u"123"_s;
        QTest::newRow("letters") << u"12345a"_s;
        QTest::newRow("other digits") << u"١٢٣٤٥٦"_s;
    }
    void notACode()
    {
        QFETCH(const QString, code);
        startApp();
        ModuleClient client(pkcs1Request(m_key));
        QTRY_VERIFY(m_app->asksForCode());
        m_app->agent().submitCode(m_app->prompt().id, code);
        QCOMPARE(m_app->prompt().phase, Phase::EnterCode);
        QCOMPARE(m_app->prompt().problem, Problem::WrongCode);
        QCOMPARE(m_app->prompt().attemptsLeft, 3); // webSIGN was not asked
        QCOMPARE(m_server.count("authorize"), 0);
    }

    void codeForAnotherPrompt()
    {
        startApp();
        ModuleClient client(pkcs1Request(m_key));
        QTRY_VERIFY(m_app->asksForCode());
        const quint64 id = m_app->prompt().id;
        m_app->agent().submitCode(id + 1, u"123456"_s);
        m_app->agent().resendCode(id - 1);
        m_app->agent().cancelPrompt(0);
        QCOMPARE(m_app->prompt().id, id);
        QCOMPARE(m_app->prompt().phase, Phase::EnterCode);
    }

    void usedCode()
    {
        startApp();
        for (const char *code : {"123456", "654321"}) {
            configure(u"code"_s, QLatin1StringView(code));
            ModuleClient client(pkcs1Request(m_key));
            QTRY_VERIFY(m_app->asksForCode());
            m_app->enter(code);
            QTRY_COMPARE(client.status(), int(VTK_OK));
        }
        ModuleClient client(pkcs1Request(m_key));
        QTRY_VERIFY(m_app->asksForCode());
        m_app->enter("654 321");
        QCOMPARE(m_app->prompt().phase, Phase::EnterCode);
        QCOMPARE(m_app->prompt().problem, Problem::CodeAlreadyUsed);
        QCOMPARE(m_app->prompt().attemptsLeft, 3);
        QCOMPARE(m_server.count("authorize"), 2);
        configure(u"code"_s, u"111222"_s);
        m_app->enter("111222");
        QTRY_COMPARE(client.status(), int(VTK_OK));
    }

    /// If there are no one-time passwords, the user may have only one answer.
    void sameCodeAgainWithoutOtp()
    {
        m_server.configure({{u"mechanism"_s, u"No OTP"_s}, {u"reuse_code"_s, true}});
        startApp();
        for (int i = 0; i < 2; ++i) {
            ModuleClient client(pkcs1Request(m_key));
            QTRY_VERIFY(m_app->asksForCode());
            m_app->enter("123456");
            QTRY_COMPARE(client.status(), int(VTK_OK));
        }
    }

    void secondTryNeedsANewSession_data()
    {
        QTest::addColumn<QJsonObject>("behaviour");
        QTest::newRow("no more tries in the session") << QJsonObject{{u"max_tries"_s, 1}};
        QTest::newRow("wrong codes get status 400") << QJsonObject{{u"wrong_code_status"_s, 400}};
    }
    void secondTryNeedsANewSession()
    {
        QFETCH(const QJsonObject, behaviour);
        m_server.configure(behaviour);
        startApp();
        ModuleClient client(pkcs1Request(m_key));
        QTRY_VERIFY(m_app->asksForCode());
        const quint64 id = m_app->prompt().id;
        while (m_server.count("CreateSession") == 1 && m_app->prompt().attemptsLeft > 1) {
            const int left = m_app->prompt().attemptsLeft;
            m_app->enter("000000");
            QTRY_VERIFY(m_app->prompt().attemptsLeft == left - 1 && m_app->asksForCode());
        }
        QCOMPARE(m_server.count("CreateSession"), 2);
        QCOMPARE(m_app->prompt().id, id);
        QCOMPARE(m_app->prompt().problem, Problem::WrongCode);
        m_app->enter("123456");
        QTRY_COMPARE(client.status(), int(VTK_OK));
    }

    /// webSIGN refuses a code without having looked at it.
    void codeNotChecked_data()
    {
        QTest::addColumn<QString>("errorCode");
        QTest::newRow("service") << u"service_unavailable"_s;
        QTest::newRow("generic") << u"generic_error"_s;
    }
    void codeNotChecked()
    {
        QFETCH(const QString, errorCode);
        configure(u"refusals"_s, QJsonArray{errorCode});
        startApp();
        ModuleClient client(pkcs1Request(m_key));
        QTRY_VERIFY(m_app->asksForCode());
        m_app->enter("123456");
        QTRY_COMPARE(m_app->prompt().problem, Problem::ServerError);
        QCOMPARE(m_app->prompt().phase, Phase::EnterCode);
        QCOMPARE(client.status(), -1);

        m_app->enter("123456"); // it has not been used
        QTRY_COMPARE(client.status(), int(VTK_OK));
        QCOMPARE(m_server.count("CreateSession"), 1);
    }

    void codeNeverChecked()
    {
        const QString errorCode = u"service_unavailable"_s;
        configure(u"refusals"_s, QJsonArray{errorCode, errorCode, errorCode});
        startApp();
        ModuleClient client(pkcs1Request(m_key));
        for (int left = 2; left >= 0; --left) {
            QTRY_VERIFY(m_app->asksForCode());
            m_app->enter("123456");
            QTRY_COMPARE(m_app->prompt().attemptsLeft, left);
        }
        QTRY_COMPARE(client.status(), int(VTK_ERR_FAILED));
        QCOMPARE(m_app->prompt().phase, Phase::Failed);
        QCOMPARE(m_app->prompt().problem, Problem::ServerError);
    }

    /// Another code would not help.
    void refusedForAnotherReason()
    {
        configure(u"refusals"_s, QJsonArray{u"invalid_files"_s});
        startApp();
        ModuleClient client(pkcs1Request(m_key));
        QTRY_VERIFY(m_app->asksForCode());
        m_app->enter("123456");
        QTRY_COMPARE(client.status(), int(VTK_ERR_FAILED));
        QCOMPARE(m_app->prompt().phase, Phase::Failed);
        QCOMPARE(m_app->prompt().problem, Problem::ServerError);
        QCOMPARE(m_server.count("authorize"), 1);
    }

    void unknownRefusal()
    {
        configure(u"refusals"_s, QJsonArray{u"wrong_moon_phase"_s});
        startApp();
        ModuleClient client(pkcs1Request(m_key));
        QTRY_VERIFY(m_app->asksForCode());
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(u"wrong_moon_phase"_s));
        m_app->enter("123456");
        QTRY_COMPARE(m_app->prompt().problem, Problem::WrongCode);
        m_app->enter("123456");
        QTRY_COMPARE(client.status(), int(VTK_OK));
    }

    void resend()
    {
        configure(u"mechanism"_s, u"OTP over SMS"_s);
        startApp();
        ModuleClient client(pkcs1Request(m_key));
        QTRY_VERIFY(m_app->asksForCode());
        const QDateTime before = m_app->prompt().codeExpiresAt;
        QTest::qWait(50);
        m_app->agent().resendCode(m_app->prompt().id);
        QCOMPARE(m_app->prompt().canResend, false); // one at a time
        QTRY_COMPARE(m_app->prompt().canResend, true);
        QVERIFY(m_app->prompt().codeExpiresAt > before);
        QCOMPARE(m_app->prompt().problem, Problem::None);
        QCOMPARE(m_server.count("resendAuthorizationCode"), 1);

        configure(u"fail_once"_s, QJsonObject{{u"resendAuthorizationCode"_s, 500}});
        m_app->agent().resendCode(m_app->prompt().id);
        QTRY_COMPARE(m_app->prompt().problem, Problem::ResendFailed);
        QCOMPARE(m_app->prompt().phase, Phase::EnterCode);
        QCOMPARE(m_app->prompt().canResend, true);

        // A code can be entered while another one is on its way.
        configure(u"delay_ms"_s, QJsonObject{{u"resendAuthorizationCode"_s, 100}, {u"authorize"_s, 300}});
        m_app->agent().resendCode(m_app->prompt().id);
        m_app->enter("123456");
        QTRY_COMPARE(m_app->prompt().canResend, true);
        QCOMPARE(m_app->prompt().phase, Phase::Checking);
        QTRY_COMPARE(client.status(), int(VTK_OK));
    }

    void nothingToResend()
    {
        startApp();
        ModuleClient client(pkcs1Request(m_key));
        QTRY_VERIFY(m_app->asksForCode());
        m_app->agent().resendCode(m_app->prompt().id);
        QTest::qWait(100);
        QCOMPARE(m_server.count("resendAuthorizationCode"), 0);
    }

    void timeOut()
    {
        configure(u"mechanism"_s, u"OTP over email"_s);
        CoreOptions options = TestApp::quickOptions();
        options.codeEntry = std::chrono::milliseconds(2000);
        startApp(options);
        ModuleClient client(pkcs1Request(m_key));
        QTRY_VERIFY(m_app->asksForCode());
        QTest::qWait(1200);
        m_app->agent().resendCode(m_app->prompt().id);
        QTest::qWait(1000);
        QVERIFY(m_app->asksForCode()); // because the time started again
        QTRY_COMPARE(client.status(), int(VTK_ERR_FAILED));
        QCOMPARE(m_app->prompt().phase, Phase::Failed);
        QCOMPARE(m_app->prompt().problem, Problem::TimedOut);
    }

    void wrongCodeDoesNotGiveMoreTime()
    {
        CoreOptions options = TestApp::quickOptions();
        options.codeEntry = std::chrono::milliseconds(2000);
        startApp(options);
        ModuleClient client(pkcs1Request(m_key));
        QTRY_VERIFY(m_app->asksForCode());
        QElapsedTimer clock;
        clock.start();
        QTest::qWait(1500);
        m_app->enter("000000");
        QTRY_COMPARE(client.status(), int(VTK_ERR_FAILED));
        QVERIFY(clock.elapsed() < 3500);
        QCOMPARE(m_app->prompt().problem, Problem::TimedOut);
    }

    // --- trouble with the server ----------------------------------------------

    void steps_data()
    {
        QTest::addColumn<QString>("step");
        for (const char *step : {"CreateSession", "uploadjson", "sign", "signingParams", "authorize", "download"})
            QTest::newRow(step) << QString::fromLatin1(step);
    }

    void serverError_data() { steps_data(); }
    void serverError()
    {
        QFETCH(const QString, step);
        startApp();
        configure(u"fail"_s, QJsonObject{{step, 500}});
        ModuleClient client(pkcs1Request(m_key));
        QTRY_VERIFY(m_app->asksForCode() || client.isOver());
        m_app->enter("123456");
        QTRY_COMPARE(client.status(), int(VTK_ERR_FAILED));
        QCOMPARE(m_app->prompt().phase, Phase::Failed);
        QCOMPARE(m_app->prompt().problem, Problem::ServerError);
        QCOMPARE(m_app->loginPhase(), LoginState::Phase::SignedIn);
    }

    void updateRequired_data() { steps_data(); }
    void updateRequired()
    {
        QFETCH(const QString, step);
        startApp();
        configure(u"fail"_s, QJsonObject{{step, 427}});
        ModuleClient client(pkcs1Request(m_key));
        QTRY_VERIFY(m_app->asksForCode() || client.isOver());
        m_app->enter("123456");
        QTRY_COMPARE(client.status(), int(VTK_ERR_FAILED));
        QCOMPARE(m_app->prompt().problem, Problem::UpdateRequired);
        QCOMPARE(m_app->agent().login().update.need, UpdateNotice::Need::Required);
    }

    void silentServer()
    {
        CoreOptions options = TestApp::quickOptions();
        options.apiTransfer = std::chrono::milliseconds(1000);
        startApp(options);
        configure(u"delay_ms"_s, QJsonObject{{u"uploadjson"_s, 4000}});
        ModuleClient client(pkcs1Request(m_key));
        QTRY_COMPARE_WITH_TIMEOUT(client.status(), int(VTK_ERR_FAILED), 3500);
        QCOMPARE(m_app->prompt().problem, Problem::NoConnection);
    }

    void unauthorized_data()
    {
        QTest::addColumn<QString>("step");
        QTest::addColumn<int>("status");
        for (const char *step : {"CreateSession", "uploadjson", "sign", "signingParams", "authorize", "download"})
            QTest::newRow(step) << QString::fromLatin1(step) << 401;
        QTest::newRow("signed in elsewhere before") << u"CreateSession"_s << 409;
        QTest::newRow("signed in elsewhere meanwhile") << u"authorize"_s << 409;
    }
    void unauthorized()
    {
        QFETCH(const QString, step);
        QFETCH(const int, status);
        startApp();
        configure(u"fail_once"_s, QJsonObject{{step, status}});
        Program client(u"vtoken-sign"_s, ModuleClient::frame(pkcs1Request(m_key, "contract.pdf")));
        QTRY_VERIFY(m_app->asksForCode() || m_app->loginPhase() == LoginState::Phase::Idle);
        const quint64 firstPrompt = m_app->prompts.last().id;
        m_app->enter("123456");

        // The popup makes room for the sign-in window; the program keeps waiting.
        QTRY_COMPARE(m_app->loginPhase(), LoginState::Phase::Idle);
        QVERIFY(!m_app->agent().prompt());
        QCOMPARE(client.status(), -1);
        QCOMPARE(m_app->agent().login().requester, u"vTOKEN"_s);
        const QList<std::pair<QString, bool>> expected = {{u"vTOKEN"_s, false}};
        QTRY_COMPARE(m_app->signInCalls, expected);

        configure(u"code"_s, u"222333"_s);
        QVERIFY(m_app->signIn(m_server));
        QVERIFY(m_app->agent().login().requester.isEmpty());
        QTRY_VERIFY(m_app->asksForCode());
        QVERIFY(m_app->prompt().id != firstPrompt);
        QCOMPARE(m_app->prompt().document, u"contract.pdf"_s);
        m_app->enter("222333");
        QTRY_COMPARE(client.status(), int(VTK_OK));
    }

    void unauthorizedAgain()
    {
        startApp();
        configure(u"fail"_s, QJsonObject{{u"uploadjson"_s, 401}});
        ModuleClient client(pkcs1Request(m_key));
        QTRY_COMPARE(m_app->loginPhase(), LoginState::Phase::Idle);
        QCOMPARE(client.status(), -1);
        QVERIFY(m_app->signIn(m_server));
        QTRY_COMPARE(client.status(), int(VTK_ERR_FAILED));
        QCOMPARE(m_app->prompt().problem, Problem::ServerError);
        QCOMPARE(m_app->loginPhase(), LoginState::Phase::Idle);
    }

    void unauthorizedResend()
    {
        configure(u"mechanism"_s, u"OTP over email"_s);
        startApp();
        ModuleClient client(pkcs1Request(m_key));
        QTRY_VERIFY(m_app->asksForCode());
        m_server.command("expire");
        m_app->agent().resendCode(m_app->prompt().id);
        QTRY_COMPARE(m_app->loginPhase(), LoginState::Phase::Idle);
        QVERIFY(!m_app->agent().prompt());
        QCOMPARE(client.status(), -1);
    }

    void otherAccountAfterTheSignIn()
    {
        startApp();
        m_server.command("expire");
        ModuleClient client(pkcs1Request(m_key));
        QTRY_COMPARE(m_app->loginPhase(), LoginState::Phase::Idle);
        configure(u"certificates"_s, QJsonArray{u"other"_s});
        QVERIFY(m_app->signIn(m_server));
        QTRY_COMPARE(client.status(), int(VTK_ERR_UNKNOWN_KEY));
        QVERIFY(!m_app->agent().prompt());
    }

    void signatureByAnotherKey_data()
    {
        QTest::addColumn<bool>("pss");
        QTest::newRow("PKCS#1") << false;
        QTest::newRow("PSS") << true;
    }
    void signatureByAnotherKey()
    {
        QFETCH(const bool, pss);
        m_server.configure({{u"certificates"_s, QJsonArray{u"user"_s, u"renewed"_s}}, {u"sign_with"_s, u"renewed"_s}});
        startApp();
        const QString shortId = QString::fromLatin1(m_server.keyId("renewed").first(4).toHex());
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(u"was made with that of "_s + shortId + u'$'));
        ModuleClient client(pss ? pssRequest(m_key) : pkcs1Request(m_key));
        QTRY_VERIFY(m_app->asksForCode());
        m_app->enter("123456");
        QTRY_COMPARE(client.status(), int(VTK_ERR_FAILED));
        QCOMPARE(m_app->prompt().phase, Phase::Failed);
        QCOMPARE(m_app->prompt().problem, Problem::CertificateMismatch);
        QVERIFY(m_app->deliveries.isEmpty());
    }
};

int main(int argc, char *argv[])
{
    return runTest<SigningTest>(argc, argv);
}

#include "test_signing.moc"
