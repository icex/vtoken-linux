// SPDX-License-Identifier: GPL-3.0-or-later
//
// The app's side of src/common/vtoken_ipc.h. Nobody is signed in here; the
// certificates are those of an earlier sign-in.
#include "paths.h"
#include "sandbox.h"
#include "socketserver.h"
#include "testapp.h"

#include <QCryptographicHash>
#include <QDataStream>
#include <QDeadlineTimer>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QProcess>
#include <QRandomGenerator>
#include <QScopeGuard>

#include <openssl/x509.h>

#include <memory>
#include <sys/socket.h>
#include <sys/un.h>
#include <thread>
#include <tuple>
#include <unistd.h>
#include <vector>

using namespace vtoken;
using namespace Qt::StringLiterals;

namespace {

/// A header that can have anything in it.
QByteArray header(quint32 magic, quint16 version, quint16 type, quint32 status, quint32 length)
{
    QByteArray bytes;
    QDataStream(&bytes, QIODevice::WriteOnly) << magic << version << type << status << length;
    return bytes;
}

QByteArray digest(int size)
{
    return QByteArray(size, 'h');
}

} // namespace

class SocketTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_pki;
    std::unique_ptr<TestApp> m_app;

    QByteArray der(const char *name) const
    {
        return Sandbox::read(m_pki.filePath(QLatin1StringView(name) + u".der"_s));
    }
    QByteArray id(const char *name) const { return QCryptographicHash::hash(der(name), QCryptographicHash::Sha256); }

    void startApp(const CoreOptions &options = {})
    {
        m_app = std::make_unique<TestApp>(options);
        QString error;
        QVERIFY2(m_app->agent().start(&error), qPrintable(error));
    }

    void rememberCertificates()
    {
        const QJsonArray certificates = {QString::fromLatin1(der("user").toBase64()),
                                         QString::fromLatin1(der("other").toBase64())};
        Sandbox::write(Sandbox::data() + u"/vtoken/certificates.json"_s,
                       QJsonDocument(QJsonObject{{u"certificates"_s, certificates}}).toJson());
        Sandbox::write(Sandbox::cache() + u"/vtoken/issuers/ca.der"_s, der("ca"));
        Sandbox::write(Sandbox::cache() + u"/vtoken/issuers/root.der"_s, der("root"));
    }

    /// Makes a socket that nobody listens to any more, like that of a crashed program.
    static void leaveSocket(const QString &path)
    {
        const QString script = u"import socket, sys; socket.socket(socket.AF_UNIX).bind(sys.argv[1])"_s;
        QCOMPARE(QProcess::execute(QStringLiteral(TEST_PYTHON), {u"-c"_s, script, path}), 0);
        QVERIFY(QFileInfo::exists(path));
    }

private Q_SLOTS:
    void initTestCase()
    {
        QCOMPARE(QProcess::execute(QStringLiteral(TEST_PYTHON), {QStringLiteral(TEST_PKI), m_pki.path()}), 0);
    }

    void init()
    {
        m_app.reset();
        Sandbox::clear();
        Sandbox::writeSettings(u"https://127.0.0.1:1"_s, {});
    }

    void withoutCertificates()
    {
        startApp();
        ModuleClient status(ModuleClient::frame(VTK_STATUS));
        ModuleClient list(ModuleClient::frame(VTK_LIST));
        ModuleClient sign(pkcs1Request(id("user")));
        QTRY_COMPARE(status.status(), int(VTK_OK));
        QCOMPARE(status.payload(), QByteArray(8, '\0'));
        QTRY_COMPARE(list.status(), int(VTK_ERR_NO_TOKEN));
        QTRY_COMPARE(sign.status(), int(VTK_ERR_NO_TOKEN));
        QVERIFY(m_app->signInCalls.isEmpty());
    }

    void listing()
    {
        rememberCertificates();
        startApp();
        ModuleClient status(ModuleClient::frame(VTK_STATUS));
        QTRY_COMPARE(status.status(), int(VTK_OK));
        PayloadReader present(status.payload());
        QCOMPARE(present.number(), 1u);
        const quint32 generation = present.number();
        QVERIFY(generation != 0);
        QVERIFY(present.atEnd());

        ModuleClient list(ModuleClient::frame(VTK_LIST));
        QTRY_COMPARE(list.status(), int(VTK_OK));
        PayloadReader reader(list.payload());
        QCOMPARE(reader.number(), generation);
        QCOMPARE(reader.number(), 3u);
        struct {
            const char *file;
            quint32 kind;
            const char *label;
            int modulusSize;
        } const expected[] = {
            {"user", VTK_CERT_USER, "Ștefan Țăranu-Test", 256},
            {"other", VTK_CERT_USER, "Ioana Popescu Test", 384},
            {"ca", VTK_CERT_CA, "vTOKEN Test Qualified CA", 0},
        };
        for (const auto &certificate : expected) {
            const QByteArray encoded = der(certificate.file);
            QCOMPARE(reader.blob(), id(certificate.file));
            QCOMPARE(reader.number(), certificate.kind);
            QCOMPARE(reader.blob(), QByteArray(certificate.label));
            QCOMPARE(reader.blob(), encoded);
            // Issuer, serial and subject are parts of the certificate as it is.
            const QByteArray issuer = reader.blob();
            const QByteArray serial = reader.blob();
            const QByteArray subject = reader.blob();
            QVERIFY(issuer.startsWith('\x30') && encoded.contains(issuer));
            QVERIFY(serial.startsWith('\x02') && encoded.contains(serial));
            QCOMPARE(serial.size(), 2 + serial.at(1));
            QVERIFY(subject.startsWith('\x30') && encoded.contains(subject));
            QVERIFY(encoded.indexOf(serial) < encoded.indexOf(issuer));
            QVERIFY(encoded.indexOf(issuer) < encoded.lastIndexOf(subject));

            const auto *position = reinterpret_cast<const unsigned char *>(encoded.constData());
            const std::unique_ptr<X509, decltype(&X509_free)> x509(d2i_X509(nullptr, &position, long(encoded.size())),
                                                                   X509_free);
            QByteArray dates;
            for (const ASN1_TIME *time : {X509_get0_notBefore(x509.get()), X509_get0_notAfter(x509.get())}) {
                tm parts = {};
                QCOMPARE(ASN1_TIME_to_tm(time, &parts), 1);
                char text[16];
                dates += QByteArray(text, qsizetype(strftime(text, sizeof text, "%Y%m%d", &parts)));
            }
            const QByteArray start = reader.blob();
            const QByteArray end = reader.blob();
            QCOMPARE(start + end, dates);

            const QByteArray modulus = reader.blob();
            QCOMPARE(modulus.size(), certificate.modulusSize);
            QVERIFY(modulus.isEmpty() || (modulus.at(0) != 0 && encoded.contains(modulus)));
            QCOMPARE(reader.blob(), modulus.isEmpty() ? QByteArray() : QByteArray("\x01\x00\x01", 3));
        }
        QVERIFY(reader.atEnd());
    }

    // --- what is not a request ------------------------------------------------

    void malformed_data()
    {
        QTest::addColumn<QByteArray>("bytes");
        QTest::newRow("another protocol") << QByteArray("GET / HTTP/1.1\r\n\r\n");
        QTest::newRow("magic") << header(VTK_MAGIC + 1, VTK_VERSION, VTK_STATUS, 0, 0);
        QTest::newRow("version") << header(VTK_MAGIC, VTK_VERSION + 1, VTK_STATUS, 0, 0);
        QTest::newRow("type 0") << header(VTK_MAGIC, VTK_VERSION, 0, 0, 0);
        QTest::newRow("type 4") << header(VTK_MAGIC, VTK_VERSION, 4, 0, 0);
        QTest::newRow("an answer") << header(VTK_MAGIC, VTK_VERSION, VTK_STATUS | VTK_RESPONSE, 0, 0);
        QTest::newRow("status") << header(VTK_MAGIC, VTK_VERSION, VTK_STATUS, 1, 0);
        QTest::newRow("length") << header(VTK_MAGIC, VTK_VERSION, VTK_SIGN, 0, VTK_MAX_PAYLOAD + 1);
        QTest::newRow("huge length") << header(VTK_MAGIC, VTK_VERSION, VTK_SIGN, 0, 0xffffffff);
        QTest::newRow("STATUS with payload") << ModuleClient::frame(VTK_STATUS, "x");
        QTest::newRow("LIST with payload") << ModuleClient::frame(VTK_LIST, "x");
        QTest::newRow("bytes after the request") << ModuleClient::frame(VTK_STATUS) + "x";
        QTest::newRow("two requests") << ModuleClient::frame(VTK_STATUS) + ModuleClient::frame(VTK_STATUS);
        QTest::newRow("largest nonsense") << ModuleClient::frame(VTK_SIGN, QByteArray(VTK_MAX_PAYLOAD, '\xff'));

        ModuleClient::SignRequest request = pkcs1Request(QByteArray(VTK_KEY_ID_SIZE - 1, 'k'));
        QTest::newRow("short key id") << ModuleClient::frame(request);
        request = pkcs1Request(QByteArray(VTK_KEY_ID_SIZE, 'k'), "\xc3\x28");
        QTest::newRow("document is not UTF-8") << ModuleClient::frame(request);
        const QByteArray payload = ModuleClient::frame(pkcs1Request(QByteArray(VTK_KEY_ID_SIZE, 'k'))).sliced(16);
        QTest::newRow("something after the last field") << ModuleClient::frame(VTK_SIGN, payload + '\0');
    }
    void malformed()
    {
        QFETCH(const QByteArray, bytes);
        rememberCertificates();
        startApp();
        ModuleClient client(bytes);
        QTRY_COMPARE(client.status(), int(VTK_ERR_PROTOCOL));
        QVERIFY(!m_app->agent().prompt());

        ModuleClient next(ModuleClient::frame(VTK_STATUS));
        QTRY_COMPARE(next.status(), int(VTK_OK));
    }

    void everythingThatCanBeMissing()
    {
        rememberCertificates();
        startApp();
        const QByteArray complete = ModuleClient::frame(pkcs1Request(id("user"), "document.pdf")).sliced(16);
        for (qsizetype size = 0; size < complete.size(); ++size) {
            ModuleClient client(ModuleClient::frame(VTK_SIGN, complete.first(size)));
            QVERIFY(waitFor([&] { return client.isOver(); }));
            QCOMPARE(client.status(), int(VTK_ERR_PROTOCOL));
        }
        QVERIFY(m_app->signInCalls.isEmpty());
    }

    void noise()
    {
        rememberCertificates();
        CoreOptions options;
        options.rateLimit = 300;
        startApp(options);
        QRandomGenerator random(20260101);
        const QByteArray good = ModuleClient::frame(pkcs1Request(id("user"), "document.pdf"));
        for (int round = 0; round < 300; ++round) {
            QByteArray bytes = good;
            for (int i = random.bounded(1, 5); i > 0; --i)
                bytes[random.bounded(16, int(bytes.size()))] = char(random.bounded(256));
            ModuleClient client(bytes);
            const auto isWaiting = [this] { return !m_app->agent().login().requester.isEmpty(); };
            QVERIFY(waitFor([&] { return client.isOver() || isWaiting(); }));
            QVERIFY(client.status() != -2);
            client.hangUp();
            QVERIFY(waitFor([&] { return !isWaiting(); }));
        }
    }

    void moreBytesWhileWaiting()
    {
        rememberCertificates();
        startApp();
        ModuleClient client(pkcs1Request(id("user")));
        QTRY_VERIFY(!m_app->agent().login().requester.isEmpty());
        client.send("x");
        QTRY_COMPARE(client.status(), int(VTK_ERR_PROTOCOL));
        QVERIFY(m_app->agent().login().requester.isEmpty());
    }

    void unsignable_data()
    {
        const auto pkcs1 = [](const QByteArray &data) {
            ModuleClient::SignRequest request;
            request.data = data;
            return request;
        };
        const auto pss = [](quint32 hash, quint32 mgfHash, quint32 saltLength, const QByteArray &data) {
            ModuleClient::SignRequest request;
            request.mechanism = VTK_MECH_RSA_PSS;
            request.hash = hash;
            request.mgfHash = mgfHash;
            request.saltLength = saltLength;
            request.data = data;
            return request;
        };
        const auto frame = [this](ModuleClient::SignRequest request) {
            request.keyId = id("user");
            return ModuleClient::frame(request);
        };
        const QByteArray sha256 = QByteArray::fromHex("3031300d060960864801650304020105000420");
        const QByteArray md5 = QByteArray::fromHex("3020300c06082a864886f70d020505000410");

        QTest::addColumn<QByteArray>("bytes");
        QTest::newRow("nothing") << frame(pkcs1({}));
        QTest::newRow("bare hash") << frame(pkcs1(digest(32)));
        QTest::newRow("MD5 and SHA-1, as in TLS 1.1") << frame(pkcs1(digest(36)));
        QTest::newRow("MD5") << frame(pkcs1(md5 + digest(16)));
        QTest::newRow("DigestInfo too short") << frame(pkcs1(sha256 + digest(31)));
        QTest::newRow("DigestInfo too long") << frame(pkcs1(sha256 + digest(33)));
        ModuleClient::SignRequest request = pkcs1(sha256 + digest(32));
        request.hash = VTK_HASH_SHA256;
        QTest::newRow("PKCS#1 with a hash") << frame(request);
        request = pkcs1(sha256 + digest(32));
        request.saltLength = 1;
        QTest::newRow("PKCS#1 with salt") << frame(request);
        request = pkcs1(sha256 + digest(32));
        request.mechanism = 3;
        QTest::newRow("unknown mechanism") << frame(request);
        QTest::newRow("PSS without a hash") << frame(pss(VTK_HASH_NONE, VTK_HASH_NONE, 32, digest(32)));
        QTest::newRow("PSS with an unknown hash") << frame(pss(5, 5, 32, digest(32)));
        QTest::newRow("PSS with another MGF hash") << frame(pss(VTK_HASH_SHA256, VTK_HASH_SHA1, 32, digest(32)));
        QTest::newRow("PSS hash too short") << frame(pss(VTK_HASH_SHA256, VTK_HASH_SHA256, 32, digest(31)));
        QTest::newRow("PSS salt too long") << frame(pss(VTK_HASH_SHA256, VTK_HASH_SHA256, 256 - 32 - 1, digest(32)));
        QTest::newRow("PSS huge salt") << frame(pss(VTK_HASH_SHA256, VTK_HASH_SHA256, 0xffffffff, digest(32)));
    }
    void unsignable()
    {
        QFETCH(const QByteArray, bytes);
        rememberCertificates();
        startApp();
        ModuleClient client(bytes);
        QTRY_COMPARE(client.status(), int(VTK_ERR_BAD_DATA));
        QCoreApplication::processEvents();
        QVERIFY(m_app->signInCalls.isEmpty()); // the user is not bothered with it
    }

    void unknownKey()
    {
        rememberCertificates();
        startApp();
        ModuleClient missing(pkcs1Request(id("renewed")));
        ModuleClient issuer(pkcs1Request(id("ca")));
        QTRY_COMPARE(missing.status(), int(VTK_ERR_UNKNOWN_KEY));
        QTRY_COMPARE(issuer.status(), int(VTK_ERR_UNKNOWN_KEY));
    }

    // --- patience ---------------------------------------------------------------

    void slowRequest()
    {
        startApp();
        ModuleClient client{QByteArray()};
        const QByteArray bytes = ModuleClient::frame(VTK_LIST);
        for (const char byte : bytes) {
            QCOMPARE(client.status(), -1);
            client.send(QByteArray(1, byte));
            QTest::qWait(5);
        }
        QTRY_COMPARE(client.status(), int(VTK_ERR_NO_TOKEN));
    }

    void incompleteRequest_data()
    {
        QTest::addColumn<QByteArray>("bytes");
        QTest::newRow("silence") << QByteArray();
        QTest::newRow("half a header") << ModuleClient::frame(VTK_STATUS).first(8);
        QTest::newRow("no payload") << header(VTK_MAGIC, VTK_VERSION, VTK_SIGN, 0, 100);
        QTest::newRow("half a payload") << header(VTK_MAGIC, VTK_VERSION, VTK_SIGN, 0, 100) + digest(50);
    }
    void incompleteRequest()
    {
        QFETCH(const QByteArray, bytes);
        CoreOptions options;
        options.socketPatience = std::chrono::milliseconds(1000);
        startApp(options);
        ModuleClient client(bytes);
        QTest::qWait(300);
        QCOMPARE(client.status(), -1);
        QTRY_COMPARE(client.status(), int(VTK_ERR_PROTOCOL));
    }

    void waitingForTheUserTakesAsLongAsItTakes()
    {
        CoreOptions options;
        options.socketPatience = std::chrono::milliseconds(500);
        rememberCertificates();
        startApp(options);
        ModuleClient client(pkcs1Request(id("user")));
        QTest::qWait(1000);
        QCOMPARE(client.status(), -1);
    }

    void manySilentClients()
    {
        CoreOptions options;
        options.socketPatience = std::chrono::milliseconds(500);
        startApp(options);
        std::vector<std::unique_ptr<ModuleClient>> silent;
        for (int i = 0; i < 100; ++i)
            silent.push_back(std::make_unique<ModuleClient>(QByteArray()));
        QTest::qWait(50);
        ModuleClient client(ModuleClient::frame(VTK_STATUS));
        QTRY_COMPARE(client.status(), int(VTK_OK));
        for (const auto &other : silent)
            QTRY_VERIFY(other->isOver());
    }

    void answerIsNotFetched()
    {
        CoreOptions options;
        options.socketPatience = std::chrono::milliseconds(1000);
        SocketServer server(options);
        QPointer<Caller> caller;
        connect(&server, &SocketServer::requested, this, [&caller](Caller *from) {
            caller = from;
            from->answer(VTK_OK, QByteArray(VTK_MAX_PAYLOAD, 'x'));
        });
        QString error;
        QVERIFY(server.listen(paths::socketPath(), &error));

        QLocalSocket client;
        client.setReadBufferSize(1);
        client.connectToServer(paths::socketPath());
        client.write(ModuleClient::frame(VTK_LIST));
        QTRY_VERIFY(caller);
        QTRY_VERIFY(!caller);

        // Whoever does fetch it gets all of it.
        ModuleClient other(ModuleClient::frame(VTK_LIST));
        QTRY_COMPARE(other.status(), int(VTK_OK));
        QCOMPARE(other.payload().size(), qsizetype(VTK_MAX_PAYLOAD));
    }

    // --- the socket itself --------------------------------------------------------

    void onlyForTheUser()
    {
        startApp();
        const QFileInfo socket(paths::socketPath());
        QCOMPARE(socket.permissions() & QFileDevice::Permissions(0x7777),
                 QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ReadUser | QFileDevice::WriteUser);
        QCOMPARE(QFileInfo(socket.path()).permissions() & QFileDevice::Permissions(0x0077), QFileDevice::Permissions());
        m_app.reset();
        QVERIFY(!QFileInfo::exists(socket.filePath()));
    }

    /// As the module in there does it: it goes by XDG_RUNTIME_DIR, which is another
    /// one for each snap.
    void browserFromSnap()
    {
        const QByteArray runtime = qgetenv("XDG_RUNTIME_DIR");
        const QString snaps = QDir::homePath() + u"/snap"_s;
        const auto tidyUp = qScopeGuard([&] {
            qputenv("XDG_RUNTIME_DIR", runtime);
            QDir().rmdir(snaps);
        });
        QVERIFY(QDir().mkdir(snaps));
        Sandbox::connectSnap(u"firefox"_s);
        const QString broken = QFile::decodeName(runtime) + u"/snap.brave"_s;
        Sandbox::write(broken, "not a directory");
        startApp();

        qputenv("XDG_RUNTIME_DIR", runtime + "/snap.firefox");
        const QFileInfo socket(paths::socketPath());
        ModuleClient inside(ModuleClient::frame(VTK_STATUS));
        QTRY_COMPARE(inside.status(), int(VTK_OK));
        for (const QString &directory : {socket.path(), QFileInfo(socket.path()).path()})
            QCOMPARE(QFileInfo(directory).permissions() & QFileDevice::Permissions(0x0077), QFileDevice::Permissions());

        qputenv("XDG_RUNTIME_DIR", runtime);
        ModuleClient outside(ModuleClient::frame(VTK_STATUS));
        QTRY_COMPARE(outside.status(), int(VTK_OK));

        m_app.reset();
        QVERIFY(!QFileInfo::exists(socket.filePath()));
        QCOMPARE(Sandbox::read(broken), QByteArray("not a directory"));
    }

    /// There is a socket for each of them, and the app finds out by itself whom the user has
    /// connected in the meantime.
    void onlyConnectedSnaps()
    {
        const QByteArray runtime = qgetenv("XDG_RUNTIME_DIR");
        QDir snaps(QDir::homePath() + u"/snap"_s);
        const auto tidyUp = qScopeGuard([&] {
            qputenv("XDG_RUNTIME_DIR", runtime);
            snaps.removeRecursively();
        });
        QVERIFY(QDir().mkdir(snaps.path()));
        rememberCertificates();
        startApp();
        const auto served = [&] {
            QStringList names;
            for (const QString &name : {u"brave"_s, u"chromium"_s, u"firefox"_s, u"opera"_s}) {
                qputenv("XDG_RUNTIME_DIR", runtime + "/snap." + name.toLatin1());
                const ModuleClient client(ModuleClient::frame(VTK_LIST));
                if (waitFor([&] { return client.isOver(); }) && client.status() == VTK_OK)
                    names.append(name);
            }
            qputenv("XDG_RUNTIME_DIR", runtime);
            return names;
        };

        // This much a browser can do by itself.
        Sandbox::write(snaps.filePath(u"firefox/common/vtoken/libvtoken-pkcs11.so"_s), "the module");
        QCOMPARE(served(), QStringList());
        Sandbox::connectSnap(u"firefox"_s);
        QCOMPARE(served(), {u"firefox"_s});
        Sandbox::connectSnap(u"opera"_s);
        QCOMPARE(served(), QStringList({u"firefox"_s, u"opera"_s}));
        Sandbox::disconnectSnap(u"firefox"_s);
        QCOMPARE(served(), {u"opera"_s});
        Sandbox::disconnectSnap(u"opera"_s);
        QCOMPARE(served(), QStringList());

        ModuleClient outside(ModuleClient::frame(VTK_LIST));
        QTRY_COMPARE(outside.status(), int(VTK_OK));
    }

    /// Whoever is turned away can come again at once. The app has to get to its other work.
    void snapThatKeepsComing()
    {
        QDir snaps(QDir::homePath() + u"/snap"_s);
        const auto tidyUp = qScopeGuard([&] { snaps.removeRecursively(); });
        QVERIFY(QDir().mkdir(snaps.path()));
        startApp();
        sockaddr_un address = {};
        address.sun_family = AF_UNIX;
        qstrncpy(address.sun_path, QFile::encodeName(Sandbox::runtime() + u"/snap.firefox/vtoken/agent.sock"_s),
                 sizeof address.sun_path);
        const QDeadlineTimer end(5000);
        std::vector<std::jthread> visitors;
        for (int i = 0; i < 4; ++i) {
            visitors.emplace_back([&] {
                while (!end.hasExpired()) {
                    // Without waiting: nobody accepts anything while this thread is joined.
                    const int visitor = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
                    std::ignore = ::connect(visitor, reinterpret_cast<const sockaddr *>(&address), sizeof address);
                    close(visitor);
                }
            });
        }
        QTest::qWait(500);
        ModuleClient outside(ModuleClient::frame(VTK_STATUS));
        QTRY_COMPARE(outside.status(), int(VTK_OK));
        QVERIFY(!end.hasExpired());
    }

    void withoutSnaps()
    {
        if (QFileInfo::exists(u"/var/lib/snapd"_s))
            QSKIP("This computer has snaps");
        startApp();
        QCOMPARE(QDir(Sandbox::runtime()).entryList(QDir::AllEntries | QDir::NoDotAndDotDot), {u"vtoken"_s});
    }

    void leftoverOfACrash()
    {
        leaveSocket(paths::socketPath());
        startApp();
        ModuleClient client(ModuleClient::frame(VTK_STATUS));
        QTRY_COMPARE(client.status(), int(VTK_OK));
    }

    /// A browser from Snap may do that with the directory that it shares with the app, and
    /// the app may change what that browser may not.
    void directoryBecomesALink_data()
    {
        QTest::addColumn<bool>("isListening");
        QTest::newRow("before the app listens") << false;
        QTest::newRow("while the app runs") << true;
    }
    void directoryBecomesALink()
    {
        QFETCH(const bool, isListening);
        QDir runtime(Sandbox::runtime());
        const QString path = paths::socketPath();
        const QString ofAnotherProgram = runtime.filePath(u"another/agent.sock"_s);
        QVERIFY(runtime.mkdir(u"another"_s));
        leaveSocket(ofAnotherProgram);

        auto server = std::make_unique<SocketServer>(CoreOptions());
        QString error;
        if (isListening)
            QVERIFY2(server->listen(path, &error), qPrintable(error));
        QVERIFY(runtime.rename(u"vtoken"_s, u"moved"_s));
        QVERIFY(QFile::link(u"another"_s, runtime.filePath(u"vtoken"_s)));
        if (!isListening) {
            QVERIFY(!server->listen(path, &error));
            QVERIFY(!error.isEmpty());
        }

        server.reset();
        QVERIFY(QFileInfo::exists(ofAnotherProgram));
        QVERIFY(!QFileInfo::exists(runtime.filePath(u"moved/agent.sock"_s)));
    }

    void anotherInstance()
    {
        startApp();
        {
            TestApp second;
            QString error;
            QVERIFY(!second.agent().start(&error));
            QVERIFY2(error.contains(u"another vTOKEN"_s), qPrintable(error));
        }
        // Which does no harm to the first one.
        ModuleClient client(ModuleClient::frame(VTK_STATUS));
        QTRY_COMPARE(client.status(), int(VTK_OK));
    }

    void somethingElseInItsPlace()
    {
        const QString path = paths::socketPath();
        Sandbox::write(path, "important");
        TestApp app;
        QString error;
        QVERIFY(!app.agent().start(&error));
        QVERIFY(!error.isEmpty());
        QCOMPARE(Sandbox::read(path), QByteArray("important"));
    }

    void impossiblePath_data()
    {
        QTest::addColumn<QString>("path");
        QTest::newRow("too long") << u"/tmp/"_s + QString(200, u'x');
        QTest::newRow("no such directory") << u"/nonexistent/agent.sock"_s;
    }
    void impossiblePath()
    {
        QFETCH(const QString, path);
        qputenv(VTK_SOCKET_ENV, path.toLocal8Bit());
        TestApp app;
        QString error;
        const bool started = app.agent().start(&error);
        qunsetenv(VTK_SOCKET_ENV);
        QVERIFY(!started);
        QVERIFY(!error.isEmpty());
    }
};

int main(int argc, char *argv[])
{
    return runTest<SocketTest>(argc, argv);
}

#include "test_socket.moc"
