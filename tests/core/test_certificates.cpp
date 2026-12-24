// SPDX-License-Identifier: GPL-3.0-or-later
//
// Certificates that no real CA would issue side by side, and what a CA's web
// server might answer instead of its certificate.
#include "issuerfinder.h"
#include "sandbox.h"
#include "token.h"

#include <QHash>
#include <QTcpServer>
#include <QTcpSocket>

#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/rsa.h>
#include <openssl/ui.h>
#include <openssl/x509v3.h>

#include <algorithm>
#include <memory>
#include <utility>
#include <vector>

using namespace vtoken;
using namespace Qt::StringLiterals;

namespace {

/// Has one answer per path, sent as it is, and none for other paths.
class AuthorityServer : public QTcpServer
{
public:
    AuthorityServer()
    {
        if (!listen(QHostAddress::LocalHost))
            qFatal("The server cannot listen");
        connect(this, &QTcpServer::newConnection, this, [this] {
            QTcpSocket *connection = nextPendingConnection();
            connect(connection, &QTcpSocket::disconnected, connection, &QObject::deleteLater);
            connect(connection, &QTcpSocket::readyRead, this, [this, connection] {
                const QByteArray request = connection->peek(10'000);
                if (!request.contains("\r\n\r\n"))
                    return;
                // Only one for each connection. A client may send the next one on it before
                // it notices that the connection ends, and then once more on another.
                connection->disconnect(this);
                const QByteArray path = request.split(' ').at(1);
                requested.append(path);
                if (answers.contains(path)) {
                    connection->write(answers.value(path));
                    connection->disconnectFromHost();
                }
            });
        });
    }

    /// Forgets what was asked, also what has not arrived yet. QNetworkAccessManager (6.12)
    /// now and then asks once more for what it has already got: after a redirect, or if the
    /// answer ended together with the connection. So nothing can depend on how often it asks.
    void startAgain()
    {
        const quint16 port = serverPort();
        close();
        qDeleteAll(findChildren<QTcpSocket *>());
        requested.clear();
        if (!listen(QHostAddress::LocalHost, port))
            qFatal("The server cannot listen again");
    }

    QByteArray address(const QByteArray &path) const
    {
        return "http://127.0.0.1:" + QByteArray::number(serverPort()) + path;
    }
    static QByteArray found(const QByteArray &body) { return "HTTP/1.1 200 OK\r\n\r\n" + body; }
    static QByteArray redirect(const QByteArray &address)
    {
        return "HTTP/1.1 302 Found\r\nLocation: " + address + "\r\nConnection: close\r\nContent-Length: 0\r\n\r\n";
    }

    QHash<QByteArray, QByteArray> answers;
    QByteArrayList requested;
};

/// With a cipher it takes a password to read it.
QByteArray toPem(const X509Certificate &certificate, const EVP_CIPHER *cipher = nullptr)
{
    const std::unique_ptr<BIO, decltype(&BIO_free)> output(BIO_new(BIO_s_mem()), BIO_free);
    const auto encode = [](const void *x509, unsigned char **der) {
        return i2d_X509(static_cast<const X509 *>(x509), der);
    };
    const auto *password = reinterpret_cast<const unsigned char *>("password");
    PEM_ASN1_write_bio(encode, PEM_STRING_X509, output.get(), certificate.x509.get(), cipher, password, 8, nullptr,
                       nullptr);
    char *text = nullptr;
    const long size = BIO_get_mem_data(output.get(), &text);
    return QByteArray(text, size);
}

} // namespace

class CertificatesTest : public QObject
{
    Q_OBJECT

private:
    using Key = std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)>;
    Key m_key{EVP_RSA_gen(2048), EVP_PKEY_free};
    Key m_otherKey{EVP_RSA_gen(2048), EVP_PKEY_free};

    struct Wanted {
        const char *commonName = "Ana Pop";
        quint64 serial = 1;
        const char *notAfter = "20300601000000Z";
        const char *organization = nullptr;
        const char *caIssuers = nullptr;
    };

    /// Signed with its own key, although the issuer is somebody else.
    X509Certificate certificate(const Wanted &wanted) { return certificate(wanted, m_key.get(), m_key.get()); }
    X509Certificate certificate(const Wanted &wanted, EVP_PKEY *subjectKey, EVP_PKEY *issuerKey,
                                const char *issuer = "Test CA")
    {
        const std::unique_ptr<X509, decltype(&X509_free)> x509(X509_new(), X509_free);
        X509_set_version(x509.get(), X509_VERSION_3);
        ASN1_INTEGER_set_uint64(X509_get_serialNumber(x509.get()), wanted.serial);
        ASN1_TIME_set_string(X509_getm_notBefore(x509.get()), "20200101000000Z");
        ASN1_TIME_set_string(X509_getm_notAfter(x509.get()), wanted.notAfter);
        X509_set_pubkey(x509.get(), subjectKey);
        const auto setName = [&x509](auto set, const std::vector<std::pair<const char *, const char *>> &parts) {
            const std::unique_ptr<X509_NAME, decltype(&X509_NAME_free)> name(X509_NAME_new(), X509_NAME_free);
            for (const auto &[field, value] : parts) {
                if (value) {
                    X509_NAME_add_entry_by_txt(name.get(), field, MBSTRING_UTF8,
                                               reinterpret_cast<const unsigned char *>(value), -1, -1, 0);
                }
            }
            set(x509.get(), name.get());
        };
        setName(X509_set_subject_name, {{"O", wanted.organization}, {"CN", wanted.commonName}});
        setName(X509_set_issuer_name, {{"CN", issuer}});
        if (wanted.caIssuers) {
            X509_EXTENSION *extension =
                X509V3_EXT_conf_nid(nullptr, nullptr, NID_info_access, wanted.caIssuers);
            X509_add_ext(x509.get(), extension, -1);
            X509_EXTENSION_free(extension);
        }
        X509_sign(x509.get(), issuerKey, EVP_sha256());

        unsigned char *der = nullptr;
        const int size = i2d_X509(x509.get(), &der);
        const QByteArray bytes(reinterpret_cast<const char *>(der), size);
        OPENSSL_free(der);
        const auto parsed = X509Certificate::parse(bytes);
        if (!parsed)
            qFatal("The certificate that was just made cannot be read");
        return *parsed;
    }

    /// Searches as long as it takes, and returns what was found.
    static QList<X509Certificate> issuersOf(const X509Certificate &holder)
    {
        IssuerFinder finder(std::chrono::milliseconds(1000));
        bool isOver = false;
        finder.search({holder}, [&isOver] { isOver = true; });
        if (!waitFor([&isOver] { return isOver; }))
            qFatal("The search does not end");
        return finder.knownIssuers({holder});
    }

    static QStringList labels(const Token &token)
    {
        QStringList labels;
        for (const Token::Entry &entry : token.entries())
            labels.append(entry.label);
        return labels;
    }

private Q_SLOTS:
    void labelsAreUnique()
    {
        const X509Certificate alone = certificate({.commonName = "Ion Pop"});
        const X509Certificate early = certificate({.serial = 0x0a000001, .notAfter = "20280601000000Z"});
        const X509Certificate late = certificate({.serial = 0x0a000001});
        const X509Certificate lateToo = certificate({.serial = 0x0b000002});
        const X509Certificate twin = certificate({.serial = 0x100000005, .notAfter = "20290601000000Z"});
        const X509Certificate otherTwin = certificate({.serial = 0x200000005, .notAfter = "20290601000000Z"});
        const QMap<QByteArray, QString> expected = {
            {alone.id, u"Ion Pop"_s},
            {early.id, u"Ana Pop (2028)"_s},
            {late.id, u"Ana Pop (2030, 0a000001)"_s},
            {lateToo.id, u"Ana Pop (2030, 0b000002)"_s},
            {twin.id, u"Ana Pop (%1)"_s.arg(QString::fromLatin1(twin.id.toHex()))},
            {otherTwin.id, u"Ana Pop (%1)"_s.arg(QString::fromLatin1(otherTwin.id.toHex()))},
        };

        // Programs remember labels, so the order in which webSIGN lists the
        // certificates must not matter. Nor for the generation.
        QList<X509Certificate> certificates = {alone, early, late, lateToo, twin, otherTwin};
        const quint32 generation = Token(certificates, {}).generation();
        QVERIFY(generation != 0);
        for (qsizetype i = 0; i < certificates.size(); ++i) {
            std::rotate(certificates.begin(), certificates.begin() + 1, certificates.end());
            const Token token(certificates, {});
            QCOMPARE(token.generation(), generation);
            QCOMPARE(token.entries().size(), expected.size());
            for (const Token::Entry &entry : token.entries())
                QCOMPARE(entry.label, expected.value(entry.certificate.id));
        }
        certificates.removeLast();
        QVERIFY(Token(certificates, {}).generation() != generation);
    }

    void labelOfAnIssuerCountsToo()
    {
        // Both end up in the same list in the browser.
        const X509Certificate holder = certificate({.commonName = "Same name", .serial = 1});
        const X509Certificate issuer = certificate({.commonName = "Same name", .serial = 2});
        const Token token({holder}, {issuer});
        const QStringList expected = {u"Same name (2030, 01)"_s, u"Same name (2030, 02)"_s};
        QCOMPARE(labels(token), expected);
        QVERIFY(token.findKey(holder.id));
        QVERIFY(!token.findKey(issuer.id));
    }

    void names_data()
    {
        QTest::addColumn<QString>("commonName");
        QTest::addColumn<QString>("organization");
        QTest::addColumn<QString>("label");
        QTest::newRow("both") << u"Ana Pop"_s << u"SC Exemplu SRL"_s << u"Ana Pop"_s;
        QTest::newRow("only an organization") << QString() << u"SC Exemplu SRL"_s << u"SC Exemplu SRL"_s;
        QTest::newRow("colons") << u"Pop: Ana:"_s << QString() << u"Pop Ana"_s;
        QTest::newRow("reversed") << u"Ana \u202EpoP"_s << QString() << u"Ana poP"_s;
        QTest::newRow("line break") << u"Ana\nPop"_s << QString() << u"Ana Pop"_s;
    }
    void names()
    {
        QFETCH(const QString, commonName);
        QFETCH(const QString, organization);
        QFETCH(const QString, label);
        const QByteArray name = commonName.toUtf8();
        const QByteArray company = organization.toUtf8();
        const X509Certificate holder = certificate({.commonName = name.isEmpty() ? nullptr : name.constData(),
                                                    .organization = company.isEmpty() ? nullptr : company.constData()});
        QCOMPARE(labels(Token({holder}, {})), QStringList{label});
    }

    void withoutAName()
    {
        const X509Certificate holder = certificate({.commonName = nullptr});
        QCOMPARE(labels(Token({holder}, {})), QStringList{QString::fromLatin1(holder.shortId())});
    }

    void fullToken()
    {
        QList<X509Certificate> certificates;
        for (quint64 serial = 1; serial <= VTK_MAX_CERTS + 1; ++serial)
            certificates.append(certificate({.serial = serial}));
        QTest::ignoreMessage(QtWarningMsg, "Only 64 of 65 certificates fit on the token");
        const Token token(certificates, {});
        QCOMPARE(token.entries().size(), qsizetype(VTK_MAX_CERTS));
        QVERIFY(token.listing().size() <= VTK_MAX_PAYLOAD);
    }

    void damaged()
    {
        const QByteArray der = certificate({}).der;
        for (qsizetype size = 0; size < der.size(); ++size)
            QVERIFY(!X509Certificate::parse(der.first(size)));
        QVERIFY(!X509Certificate::parse(der + '\0'));
        // Whatever is changed, it must not crash. Most of it still parses.
        for (qsizetype i = 0; i < der.size(); ++i) {
            QByteArray changed = der;
            changed[i] = char(~changed.at(i));
            if (const auto parsed = X509Certificate::parse(changed)) {
                const Token token({*parsed}, {});
                QCOMPARE(token.entries().size(), 1);
                QVERIFY(!labels(token).first().isEmpty());
            }
        }
    }

    void issuerAddresses()
    {
        const X509Certificate holder = certificate(
            {.caIssuers = "caIssuers;URI:ldap://ca.example/cn=CA,caIssuers;URI:file:///etc/passwd,"
                          "OCSP;URI:http://ocsp.example/,caIssuers;URI:http://ca.example/ca.der,"
                          "caIssuers;DNS:ca.example,caIssuers;URI:https://ca.example/ca.cer"});
        const QList<QUrl> expected = {QUrl(u"http://ca.example/ca.der"_s), QUrl(u"https://ca.example/ca.cer"_s)};
        QCOMPARE(holder.issuerUrls, expected);
    }

    void issuedBy()
    {
        const auto issuedBy = [this](EVP_PKEY *key) { return certificate({}, m_key.get(), key, "Test CA"); };
        const auto authority = [this](const char *name) {
            return certificate({.commonName = name}, m_otherKey.get(), m_otherKey.get(), name);
        };
        QVERIFY(issuedBy(m_otherKey.get()).isIssuedBy(authority("Test CA")));
        QVERIFY(!issuedBy(m_key.get()).isIssuedBy(authority("Test CA"))); // the right name with the wrong key
        QVERIFY(!issuedBy(m_otherKey.get()).isIssuedBy(authority("Another CA")));
        QVERIFY(authority("Test CA").isSelfIssued());
    }

    /// OpenSSL would ask for the password on the terminal, and the app would stand still until
    /// somebody answers. Here something else takes the place of the terminal.
    void encryptedPem()
    {
        static bool isAsked = false;
        const std::unique_ptr<UI_METHOD, decltype(&UI_destroy_method)> terminal(UI_create_method("terminal"),
                                                                               UI_destroy_method);
        UI_method_set_opener(terminal.get(), [](UI *) {
            isAsked = true;
            return 0;
        });
        const UI_METHOD *usual = UI_get_default_method();
        UI_set_default_method(terminal.get());
        const X509Certificate x509 = certificate({});
        QVERIFY(X509Certificate::parse(toPem(x509)));
        QVERIFY(!X509Certificate::parse(toPem(x509, EVP_aes_128_cbc())));
        UI_set_default_method(usual);
        QVERIFY(!isAsked);
    }

    // --- asking the CA ---------------------------------------------------------

    void authorityServer_data()
    {
        QTest::addColumn<QByteArray>("path");
        QTest::addColumn<bool>("isFound");
        QTest::newRow("DER") << QByteArray("/der") << true;
        QTest::newRow("PEM") << QByteArray("/pem") << true;
        QTest::newRow("three redirects") << QByteArray("/3") << true;
        QTest::newRow("four redirects") << QByteArray("/4") << false;
        QTest::newRow("redirect to itself") << QByteArray("/loop") << false;
        QTest::newRow("redirect to a file") << QByteArray("/file") << false;
        QTest::newRow("forged") << QByteArray("/forged") << false;
        QTest::newRow("web page") << QByteArray("/page") << false;
        QTest::newRow("error") << QByteArray("/error") << false;
        QTest::newRow("cut off") << QByteArray("/cut") << false;
        QTest::newRow("too large") << QByteArray("/large") << false;
        QTest::newRow("silence") << QByteArray("/silence") << false;
    }
    void authorityServer()
    {
        QFETCH(const QByteArray, path);
        QFETCH(const bool, isFound);
        Sandbox::clear();
        const X509Certificate ca =
            certificate({.commonName = "Test CA"}, m_otherKey.get(), m_otherKey.get(), "Test Root");
        // The same in everything but the key, so only the signature tells.
        const X509Certificate forged = certificate({.commonName = "Test CA"}, m_key.get(), m_key.get(), "Test Root");
        const QString file = Sandbox::data() + u"/ca.der"_s;
        Sandbox::write(file, ca.der);
        AuthorityServer server;
        server.answers = {
            {"/der", AuthorityServer::found(ca.der)},
            {"/pem", AuthorityServer::found(toPem(ca))},
            {"/1", AuthorityServer::redirect(server.address("/der"))},
            {"/2", AuthorityServer::redirect(server.address("/1"))},
            {"/3", AuthorityServer::redirect(server.address("/2"))},
            {"/4", AuthorityServer::redirect(server.address("/3"))},
            {"/loop", AuthorityServer::redirect(server.address("/loop"))},
            {"/file", AuthorityServer::redirect("file://" + QFile::encodeName(file))},
            {"/forged", AuthorityServer::found(forged.der)},
            {"/page", AuthorityServer::found("<html><body>We have moved.</body></html>")},
            {"/error", "HTTP/1.1 500 Oops\r\n\r\n" + ca.der},
            {"/cut", "HTTP/1.1 200 OK\r\nContent-Length: 5000\r\n\r\n" + ca.der},
            {"/large", AuthorityServer::found(toPem(ca) + QByteArray(200'000, '\n'))},
        };
        const QByteArray caIssuers = "caIssuers;URI:" + server.address(path);
        const X509Certificate holder =
            certificate({.caIssuers = caIssuers.constData()}, m_key.get(), m_otherKey.get(), "Test CA");
        const int expected = isFound ? 1 : 0;
        QCOMPARE(issuersOf(holder).size(), expected);
        QVERIFY(server.requested.startsWith(path));

        // Next time nobody has to be asked, unless it was in vain.
        server.startAgain();
        QCOMPARE(issuersOf(holder).size(), expected);
        QCOMPARE(server.requested.isEmpty(), isFound);
    }

    void secondAddress()
    {
        Sandbox::clear();
        const X509Certificate ca =
            certificate({.commonName = "Test CA"}, m_otherKey.get(), m_otherKey.get(), "Test Root");
        AuthorityServer server;
        server.answers = {{"/old", "HTTP/1.1 404 Not Found\r\n\r\n"}, {"/new", AuthorityServer::found(ca.der)}};
        const QByteArray caIssuers =
            "caIssuers;URI:" + server.address("/old") + ",caIssuers;URI:" + server.address("/new");
        const X509Certificate holder =
            certificate({.caIssuers = caIssuers.constData()}, m_key.get(), m_otherKey.get(), "Test CA");
        QCOMPARE(issuersOf(holder).size(), 1);
    }

    void longChain()
    {
        Sandbox::clear();
        AuthorityServer server;
        // Every certificate, "0" being the holder's, is issued by the next one.
        const auto link = [&](int level) {
            const QByteArray name = QByteArray::number(level);
            const QByteArray issuer = QByteArray::number(level + 1);
            const QByteArray caIssuers = "caIssuers;URI:" + server.address('/' + issuer);
            return certificate({.commonName = name.constData(), .caIssuers = caIssuers.constData()}, m_key.get(),
                               m_key.get(), issuer.constData());
        };
        for (int level = 1; level < 10; ++level)
            server.answers.insert('/' + QByteArray::number(level), AuthorityServer::found(link(level).der));
        QCOMPARE(issuersOf(link(0)).size(), 4);
        QVERIFY(!server.requested.contains("/5"));
    }
};

int main(int argc, char *argv[])
{
    return runTest<CertificatesTest>(argc, argv);
}

#include "test_certificates.moc"
