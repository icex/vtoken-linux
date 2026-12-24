// SPDX-License-Identifier: GPL-3.0-or-later
//
// From passwords to the content of encrypted documents, compared with what
// other programs have written, and all that is refused.
#include "encryptions.h"

#include <QTest>

#include <nss.h>

using namespace vtoken::sign;

namespace {

const Encryption All[] = {Rc4With40Bits, Rc4With56Bits, Rc4With128Bits, FilterWithRc4,
                          Aes128,        OldAes256,     Aes256,         LongPasswords};

Encryption changed(Encryption encryption, const QByteArray &before, const QByteArray &after)
{
    if (encryption.dictionary.count(before) != 1)
        qFatal("%lld times: %s", qint64(encryption.dictionary.count(before)), before.constData());
    encryption.dictionary.replace(before, after);
    return encryption;
}

} // namespace

class TestCipher : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase();
    void known_data();
    void known();
    void sizes();
    void clear_data();
    void clear();
    void refused_data();
    void refused();
    void damagedEntries();
    void damagedData();
    void passwordsWithTwoKeys();
};

void TestCipher::initTestCase()
{
    QCOMPARE(NSS_NoDB_Init(nullptr), SECSuccess);
}

void TestCipher::known_data()
{
    QTest::addColumn<int>("index");
    for (int index = 0; index < int(std::size(All)); ++index)
        QTest::newRow(All[index].name) << index;
}

void TestCipher::known()
{
    QFETCH(const int, index);
    const Encryption &encryption = All[index];
    const QByteArray stream = QByteArray::fromHex(encryption.stream);
    for (const QByteArray &password : {encryption.user, encryption.owner}) {
        QCOMPARE(encryption.cipher(password).decrypted(encryption.object, stream), Drawing);
        QVERIFY_THROWS_EXCEPTION(UnreadablePdf, encryption.cipher(password.chopped(1)));
        QVERIFY_THROWS_EXCEPTION(UnreadablePdf, encryption.cipher("x" + password));
    }
    QVERIFY_THROWS_EXCEPTION(UnreadablePdf, encryption.cipher({}));
    if (encryption.user.size() == 127)
        QCOMPARE(encryption.cipher(encryption.user + "more").decrypted(encryption.object, stream), Drawing);
}

void TestCipher::sizes()
{
    for (const Encryption &encryption : All) {
        const PdfCipher cipher = encryption.cipher(encryption.user);
        for (int size = 0; size < 50; ++size) {
            const QByteArray data(size, 'x');
            const QByteArray encrypted = cipher.encrypted({1, 0}, data);
            QCOMPARE(cipher.decrypted({1, 0}, encrypted), data);
            QVERIFY_THROWS_NO_EXCEPTION(cipher.check({1, 0}, encrypted));
            QVERIFY(size < 8 || !encrypted.contains(data));
        }
    }
}

void TestCipher::clear_data()
{
    QTest::addColumn<Encryption>("encryption");
    // What real documents have instead.
    QTest::newRow("40 bits, not said") << changed(Rc4With40Bits, "/Length 40", "");
    QTest::newRow("a positive number") << changed(Rc4With128Bits, "/P -1028", "/P 4294966268");
    QTest::newRow("bits in the filter") << changed(Aes128, "/Length 16", "/Length 128");
    QTest::newRow("only in the filter") << changed(Aes128, "/Length 128", "");
    QTest::newRow("not in the filter") << changed(Aes128, "/Length 16", "");
    QTest::newRow("more bits in the filter") << changed(Aes256, "/Length 32", "/Length 256");
    QTest::newRow("a filter for attachments") << changed(Aes128, "/StrF /StdCF", "/StrF /StdCF /EFF /StdCF");
    QTest::newRow("zeros after an entry") << changed(Aes256, "> /UE", QByteArray(158, '0') + "> /UE");
}

void TestCipher::clear()
{
    QFETCH(const Encryption, encryption);
    for (const QByteArray &password : {encryption.user, encryption.owner})
        QCOMPARE(encryption.cipher(password).decrypted(encryption.object, QByteArray::fromHex(encryption.stream)),
                 Drawing);
}

void TestCipher::refused_data()
{
    QTest::addColumn<Encryption>("encryption");
    const auto row = [](const char *name, const Encryption &encryption, const QByteArray &before,
                        const QByteArray &after) { QTest::newRow(name) << changed(encryption, before, after); };
    row("another handler", Aes128, "/Standard", "/Adobe.PubSec");
    row("version 3", Rc4With128Bits, "/V 2", "/V 3");
    row("no version", Rc4With128Bits, "/V 2", "");
    row("two versions", Rc4With128Bits, "/V 2", "/V 2 /V 1");
    row("an old version of a new revision", Rc4With128Bits, "/V 2", "/V 1");
    row("a new version of an old revision", Rc4With40Bits, "/V 1", "/V 2");
    row("a revision without filters", Rc4With128Bits, "/R 3", "/R 4");
    row("an unknown revision", Aes256, "/R 6", "/R 7");
    row("more bits than there are", Rc4With40Bits, "/Length 40", "/Length 128");
    row("too few bits", Rc4With128Bits, "/Length 128", "/Length 32");
    row("too many bits", Rc4With128Bits, "/Length 128", "/Length 256");
    row("half a byte", Rc4With128Bits, "/Length 128", "/Length 124");
    row("bytes instead of bits", Rc4With128Bits, "/Length 128", "/Length 16");
    row("no bits", Rc4With128Bits, "/Length 128", "/Length 0");
    row("a small key with filters", FilterWithRc4, "/Length 128", "/Length 40");
    row("a small key in the filter", FilterWithRc4, "/Length 16", "/Length 5");
    row("no key in the filter", Aes256, "/Length 32", "/Length 0");
    row("half a key", Aes256, "/Length 256", "/Length 128");
    row("half a key in the filter", Aes256, "/Length 32", "/Length 16");
    row("a new method in an old version", Aes128, "/AESV2", "/AESV3");
    row("an old method in a new version", Aes256, "/AESV3", "/AESV2");
    row("a filter without a method", Aes128, "/CFM /AESV2", "");
    row("a filter that does nothing", Aes128, "/AESV2", "/None");
    row("no filters", Aes128, "/CF ", "/XX ");
    row("a filter that is not there", Aes128, "/CF << /StdCF", "/CF << /Other");
    row("plain streams", Aes128, "/StmF /StdCF", "/StmF /Identity");
    row("plain strings", Aes128, "/StrF /StdCF", "/StrF /Identity");
    row("plain strings by default", Aes128, "/StrF /StdCF", "");
    row("plain attachments", Aes128, "/StrF /StdCF", "/StrF /StdCF /EFF /Identity");
    row("nothing encrypted", Aes128, "/StmF /StdCF /StrF /StdCF", "/StmF /Identity /StrF /Identity");
    row("nothing encrypted by default", Aes128, "/StmF /StdCF /StrF /StdCF", "");
    row("metadata that change the key", FilterWithRc4, "/EncryptMetadata false", "");
    row("other permissions", Rc4With128Bits, "/P -1028", "/P -1024");
    row("impossible permissions", Rc4With128Bits, "/P -1028", "/P 9223372036854775807");
    row("a number instead of an entry", Rc4With128Bits, "/O <", "/O 1 /X <");
    row("a short entry", Rc4With128Bits, "71> >>", "> >>");
    row("a long entry", Rc4With128Bits, "71> >>", "7100> >>");
    QTest::newRow("a filter with a name that means nothing is encrypted") << [] {
        Encryption encryption = Aes128;
        encryption.dictionary.replace("/StdCF", "/Identity");
        return encryption;
    }();
    QTest::newRow("another document") << [] {
        Encryption encryption = Rc4With128Bits;
        encryption.id = "00";
        return encryption;
    }();
}

void TestCipher::refused()
{
    QFETCH(const Encryption, encryption);
    QVERIFY_THROWS_EXCEPTION(UnreadablePdf, encryption.cipher("user"));
    QVERIFY_THROWS_EXCEPTION(UnreadablePdf, encryption.cipher("owner"));
}

/// This is for the sanitizers. Nothing but UnreadablePdf may come out.
void TestCipher::damagedEntries()
{
    for (const Encryption &encryption : All) {
        for (const char *key : {"/O <", "/U <", "/OE <", "/UE <"}) {
            const qsizetype start = encryption.dictionary.indexOf(key);
            if (start < 0)
                continue;
            const qsizetype digits = start + qsizetype(strlen(key));
            const qsizetype size = encryption.dictionary.indexOf('>', digits) - digits;
            for (qsizetype left = 0; left < size; left += 2) {
                Encryption cut = encryption;
                cut.dictionary.remove(digits + left, size - left);
                QVERIFY_THROWS_EXCEPTION(UnreadablePdf, cut.cipher(encryption.user));
            }
        }
        for (const QByteArray &text : {QByteArray("<< >>"), QByteArray("7"), QByteArray("[1 2]"), QByteArray("null")}) {
            Encryption other = encryption;
            other.dictionary = text;
            QVERIFY_THROWS_EXCEPTION(UnreadablePdf, other.cipher(encryption.user));
        }
    }
}

void TestCipher::damagedData()
{
    for (const Encryption &encryption : {Aes128, Aes256}) {
        const PdfCipher cipher = encryption.cipher("user");
        const PdfReference object{4, 0};
        const QByteArray good = cipher.encrypted(object, QByteArray(40, 'x'));
        for (const QByteArray &data : {good.chopped(1), good + 'x', good.chopped(16), good.first(1), good.first(17)}) {
            QVERIFY_THROWS_EXCEPTION(UnreadablePdf, cipher.decrypted(object, data));
            QVERIFY_THROWS_EXCEPTION(UnreadablePdf, cipher.check(object, data));
        }
        // Flipping a bit in a block flips the same one in the next, where 8
        // bytes are added to fill it.
        for (const auto &[place, bits] : {std::pair(1, 8), std::pair(1, 8 ^ 17), std::pair(1, 0x80), std::pair(8, 1)}) {
            QByteArray data = good;
            data[data.size() - 16 - place] = char(data[data.size() - 16 - place] ^ bits);
            QVERIFY_THROWS_EXCEPTION(UnreadablePdf, cipher.decrypted(object, data));
            QVERIFY_THROWS_EXCEPTION(UnreadablePdf, cipher.check(object, data));
        }
        QCOMPARE(cipher.decrypted(object, good.first(16)), QByteArray());
    }
}

/// Some programs would take the password for the user's, others for the owner's.
void TestCipher::passwordsWithTwoKeys()
{
    QVERIFY_THROWS_EXCEPTION(UnreadablePdf, TwoKeys.cipher("same"));
    const PdfCipher cipher = changed(TwoKeys, OwnersKey, UsersKey).cipher("same");
    QCOMPARE(cipher.decrypted({1, 0}, cipher.encrypted({2, 0}, Drawing)), Drawing);
}

QTEST_GUILESS_MAIN(TestCipher)
#include "test_cipher.moc"
