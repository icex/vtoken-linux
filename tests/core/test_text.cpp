// SPDX-License-Identifier: GPL-3.0-or-later
//
// Text from outside: what the user sees of it, what the log tells, and what we
// read from webSIGN's JSON.
#include "displaytext.h"
#include "jsonfields.h"
#include "log.h"
#include "sandbox.h"

using namespace vtoken;
using namespace Qt::StringLiterals;

class TextTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void shown_data()
    {
        QTest::addColumn<QString>("raw");
        QTest::addColumn<QString>("shown");
        QTest::newRow("ordinary") << u"Ștefan Ț"_s << u"Ștefan Ț"_s;
        QTest::newRow("line breaks and tabs") << u" a\r\nb\t c "_s << u"a b c"_s;
        QTest::newRow("control characters") << u"a\u0000b\u001b[31mc\u007f"_s << u"ab[31mc"_s;
        QTest::newRow("direction") << u"\u202Etxt.\u2066exe\u200F"_s << u"txt.exe"_s;
        QTest::newRow("invisible") << u"pay\u200Bpal\uFEFF"_s << u"paypal"_s;
        QTest::newRow("half a surrogate pair") << u"a"_s + QChar(0xd83d) + u"b"_s << u"a\uFFFDb"_s;
        QTest::newRow("exactly fitting") << u"0123456789"_s << u"0123456789"_s;
        QTest::newRow("too long") << u"0123456789!"_s << u"01234…789!"_s;
        QTest::newRow("too long, of surrogate pairs") << u"𝒜"_s.repeated(11)
                                                      << u"𝒜"_s.repeated(5) + u"…"_s + u"𝒜"_s.repeated(4);
    }
    void shown()
    {
        QFETCH(const QString, raw);
        QFETCH(const QString, shown);
        QCOMPARE(displayText(raw, 10), shown);
    }

    void secretsInTheLog_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("logged");
        QTest::newRow("GUID") << u"user 1b4e28ba-2fa1-11d2-883f-0016d3cca427 is locked"_s
                              << u"user <36 characters> is locked"_s;
        QTest::newRow("access token") << u"bad token eyJhbGciOiJSUzI1NiJ9.eyJzdWIiOiIxMjM0NTY3ODkwIn0.c2ln_c2ln-c2lnMQ"_s
                                      << u"bad token <20 characters>.<27 characters>.<16 characters>"_s;
        QTest::newRow("certificate") << u"MIIDXTCCAkWgAwIBAgIJ/JC+HpjZMAoGCCqGSM/BAMCMEUxCzAJBgNVBAYTAlJP"_s
                                     << u"<63 characters>"_s;
        QTest::newRow("base64 without a digit") << u"QUJDREVGR0hJSktMTU5PUFFSU1RVVldYWVphYmNk"_s << u"<40 characters>"_s;
        QTest::newRow("2FA code") << u"code 123456 is wrong"_s << u"code <6 characters> is wrong"_s;
        QTest::newRow("user code") << u"1234-5678-9012"_s << u"<14 characters>"_s;
        QTest::newRow("e-mail") << u"sent to ana.pop+x@example.com"_s << u"sent to <21 characters>"_s;
        QTest::newRow("phone") << u"+40 722 123456"_s << u"+40 722 <6 characters>"_s;
        QTest::newRow("message") << u"Session expired. (code 42, HTTP 401)"_s << u"Session expired. (code 42, HTTP 401)"_s;
        QTest::newRow("names of fields") << u"signingSessionId, authorizationSucceded"_s
                                         << u"signingSessionId, authorizationSucceded"_s;
    }
    void secretsInTheLog()
    {
        QFETCH(const QString, text);
        QFETCH(const QString, logged);
        QCOMPARE(masked(text), logged);
        QCOMPARE(loggable(text.toUtf8()), logged);
    }

    void serverTextInTheLog()
    {
        QCOMPARE(loggable("<html><HEAD><Title>\n 404 - File not found\n</title></head><body>long</body></html>"),
                 u"404 - File not found"_s);
        QCOMPARE(loggable("one\ntwo"), u"one two"_s); // or somebody could make up a line
        QCOMPARE(loggable("\xff\xfe"), u"\uFFFD\uFFFD"_s);
        QVERIFY(loggable(QByteArray("word ").repeated(100'000)).size() <= 300);
        // Even if the limit cuts through it.
        const QByteArray token = "eyJ0" + QByteArray(1000, 'x');
        QVERIFY(!loggable(QByteArray("word ").repeated(50) + token).contains(u"eyJ"_s));
    }

    void addressesInTheLog()
    {
        QCOMPARE(loggableAddress(QUrl(u"https://user:secret@websign.ro:8443/WSN.ApiService_01/"
                                      "1b4e28ba-2fa1-11d2-883f-0016d3cca427/api?token=abc#part"_s)),
                 u"https://websign.ro:8443/WSN.ApiService_01/…/api"_s);
        QCOMPARE(loggableAddress(QUrl()), QString());
    }

    void jsonFields()
    {
        JsonFields fields(R"({"response":{"text":"x","number":7,"yes":true,"no":"False","list":[1],
                              "count":"12","empty":"","url":"https:\/\/websign.ro\/a"}})");
        QCOMPARE(fields.text("text"_L1), u"x"_s);
        QCOMPARE(fields.text("number"_L1), u"7"_s);
        QCOMPARE(fields.number("number"_L1), 7);
        QCOMPARE(fields.number("count"_L1), 12);
        QCOMPARE(fields.flag("yes"_L1), true);
        QCOMPARE(fields.flag("no"_L1), false);
        QCOMPARE(fields.list("list"_L1).size(), 1);
        QCOMPARE(fields.httpsUrl("url"_L1), QUrl(u"https://websign.ro/a"_s));
        QVERIFY(fields.optional("nothing"_L1).isNull());
        QCOMPARE(fields.error(), QString());
        QCOMPARE(JsonFields(R"({"text":"x"})").text("text"_L1), u"x"_s);
    }

    void jsonErrors_data()
    {
        QTest::addColumn<QByteArray>("json");
        QTest::addColumn<QString>("error");
        QTest::newRow("missing") << QByteArray(R"({"response":{"b":1,"c":2}})")
                                 << u"a is missing, instead there is an object with: b, c"_s;
        QTest::newRow("nothing around it") << QByteArray(R"({"b":1,"c":2})")
                                           << u"a is missing, instead there is an object with: b, c"_s;
        QTest::newRow("something else around it") << QByteArray(R"({"data":{"a":"x"}})")
                                                  << u"a is missing, instead there is an object with: data"_s;
        QTest::newRow("not an object around it") << QByteArray(R"({"response":"x"})")
                                                 << u"a is missing, instead there is an object with: response"_s;
        QTest::newRow("empty") << QByteArray(R"({"response":{"a":""}})")
                               << u"a is a string instead of a string with something in it"_s;
        QTest::newRow("list") << QByteArray(R"({"response":{"a":[1]}})")
                              << u"a is a list instead of a string with something in it"_s;
    }
    void jsonErrors()
    {
        QFETCH(const QByteArray, json);
        QFETCH(const QString, error);
        JsonFields fields(json);
        QCOMPARE(fields.text("a"_L1), QString());
        QCOMPARE(fields.error(), error);
        fields.number("other"_L1); // the first problem is the one to look at
        QCOMPARE(fields.error(), error);
    }

    void jsonWithNames_data()
    {
        // Certificates come with the names of their holders, which masked()
        // cannot recognize. What the fields are called is all that may be said.
        QTest::addColumn<QByteArray>("json");
        QTest::addColumn<QString>("error");
        const QString list = u"a is missing, instead there is a list with: subject, value"_s;
        QTest::newRow("list") << QByteArray(R"([{"value":"MII","subject":"CN=Holder"}])") << list;
        QTest::newRow("wrapped list") << QByteArray(R"({"response":[{"value":"MII","subject":"CN=Holder"}]})") << list;
        QTest::newRow("empty list") << QByteArray("[]") << u"a is missing, instead there is a list with: "_s;
        QTest::newRow("broken") << QByteArray(" [{\"subject\":\"CN=Holder\"},") << u"26 bytes of broken JSON"_s;
        QTest::newRow("cut off") << QByteArray("{\"subject\":\"CN=Holder") << u"21 bytes of broken JSON"_s;
        QTest::newRow("a text") << QByteArray("Down for maintenance") << u"no JSON but: Down for maintenance"_s;
        QTest::newRow("nothing") << QByteArray() << u"no JSON but: "_s;
    }
    void jsonWithNames()
    {
        QFETCH(const QByteArray, json);
        QFETCH(const QString, error);
        JsonFields fields(json);
        fields.text("a"_L1);
        QVERIFY2(!fields.error().contains(u"Holder"_s), qPrintable(fields.error()));
        QCOMPARE(fields.error(), error);
    }

    void jsonKeysInTheLog()
    {
        JsonFields fields(R"({"1b4e28ba-2fa1-11d2-883f-0016d3cca427":{},"known":1})");
        fields.text("a"_L1);
        QCOMPARE(fields.error(), u"a is missing, instead there is an object with: <36 characters>, known"_s);
    }
};

int main(int argc, char *argv[])
{
    return runTest<TextTest>(argc, argv);
}

#include "test_text.moc"
