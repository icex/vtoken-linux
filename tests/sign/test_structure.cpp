// SPDX-License-Identifier: GPL-3.0-or-later
//
// Reading documents as their bytes are: every kind of value, and documents that
// are damaged or meant to do harm. That real ones are read, and written, is
// tested in test_signatures.py and test_encryption.py.
#include "encryptions.h"
#include "pdfform.h"
#include "pdfstructure.h"

#include <QTest>

#include <functional>
#include <nss.h>
#include <zlib.h>

using namespace vtoken::sign;
using namespace Qt::StringLiterals;
using Kind = PdfValue::Kind;

namespace {

/// A document with these objects, from number 1 on. The first is the catalog.
QByteArray document(const QList<QByteArray> &objects, const QByteArray &trailer = "/Root 1 0 R")
{
    QByteArray pdf = "%PDF-1.7\n";
    QByteArray table = "0000000000 65535 f \n";
    for (int index = 0; index < objects.size(); ++index) {
        table += QByteArray::number(pdf.size()).rightJustified(10, '0') + " 00000 n \n";
        pdf += QByteArray::number(index + 1) + " 0 obj\n" + objects[index] + "\nendobj\n";
    }
    const QByteArray start = QByteArray::number(pdf.size());
    const QByteArray size = QByteArray::number(objects.size() + 1);
    return pdf + "xref\n0 " + size + '\n' + table + "trailer\n<< /Size " + size + ' ' + trailer + " >>\nstartxref\n"
        + start + "\n%%EOF\n";
}

QByteArray trailerOf(const Encryption &encryption)
{
    return "/Root 1 0 R /Encrypt " + encryption.dictionary + " /ID [<" + encryption.id + "> <00>]";
}

PdfValue read(const QByteArray &text)
{
    // The value keeps a view of the text, so the document must live on.
    static std::vector<std::unique_ptr<PdfStructure>> documents;
    documents.push_back(std::make_unique<PdfStructure>(document({text}), QByteArray()));
    return documents.back()->object({1, 0});
}

/// The revision that an update appends, with a stream of its own for the index.
QByteArray withStream(const QByteArray &pdf, const QByteArray &dictionary, const QByteArray &data)
{
    return pdf + "9 0 obj\n<< /Type /XRef " + dictionary + " /Length " + QByteArray::number(data.size())
        + " >>\nstream\n" + data + "\nendstream\nendobj\nstartxref\n" + QByteArray::number(pdf.size()) + "\n%%EOF\n";
}

QByteArray deflated(const QByteArray &data)
{
    uLongf size = compressBound(uLong(data.size()));
    QByteArray result(qsizetype(size), 0);
    compress2(reinterpret_cast<Bytef *>(result.data()), &size, reinterpret_cast<const Bytef *>(data.constData()),
              uLong(data.size()), 9);
    result.resize(qsizetype(size));
    return result;
}

} // namespace

class TestStructure : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase() { QCOMPARE(NSS_NoDB_Init(nullptr), SECSuccess); }
    void values();
    void strings_data();
    void strings();
    void damagedValues_data();
    void damagedValues();
    void damagedDocuments_data();
    void damagedDocuments();
    void everyCutAndEveryFlippedByte_data();
    void everyCutAndEveryFlippedByte();
    void updates();
    void formsInACircle();
    void objectsBehindBlanks();
    void impossibleSize();
    void streamsThatShareTheirData();
    void streamsThatNeedOneAnother();
    void encryptedForms_data();
    void encryptedForms();
    void encryptedStringsFromSeveralObjects();
    void stringsThatCouldBeEncryptedOrNot();
    void encryptedStreamsThatShareTheirData();
};

void TestStructure::values()
{
    const PdfValue value =
        read("<</A 1/B -2.5%comment)>>\n/C[true null(x)/N#41me 3 0 R 4]/D<</E<48>>>/F<<>> >>");
    QCOMPARE(value.kind, Kind::Dictionary);
    QCOMPARE(value["A"].toInteger(), 1);
    QCOMPARE(value["B"].kind, Kind::Number);
    QVERIFY_THROWS_EXCEPTION(UnreadablePdf, value["B"].toInteger());
    const auto &items = value["C"].items;
    QCOMPARE(items.size(), size_t(6));
    QCOMPARE(items[0].kind, Kind::Boolean);
    QVERIFY(items[1].isNull());
    QVERIFY(items[3].isName("NAme"));
    QCOMPARE(items[4].kind, Kind::Reference);
    QCOMPARE(items[4].reference.number, 3);
    QCOMPARE(items[5].toInteger(), 4);
    QCOMPARE(value["D"]["E"].toString(), u"H"_s);
    QCOMPARE(value["D"].text.toByteArray(), "<</E<48>>>");
    QVERIFY(value["None"].isNull() && value["None"].text.isEmpty());
}

void TestStructure::strings_data()
{
    QTest::addColumn<QByteArray>("text");
    QTest::addColumn<QString>("expected");
    QTest::newRow("nested") << "(a(b)c)"_ba << u"a(b)c"_s;
    QTest::newRow("escapes") << "(\\(\\)\\\\\\101\\\nx)"_ba << u"()\\Ax"_s;
    QTest::newRow("hexadecimal") << "<48 65\n6C6c6F2>"_ba << u"Hello "_s;
    QTest::newRow("UTF-16") << "<FEFF0218021A>"_ba << u"ȘȚ"_s;
}

void TestStructure::strings()
{
    QFETCH(const QByteArray, text);
    QTEST(read(text).toString(), "expected");
}

void TestStructure::damagedValues_data()
{
    QTest::addColumn<QByteArray>("text");
    QTest::newRow("no end of a string") << "(abc"_ba;
    QTest::newRow("no end of an array") << "[1 2"_ba;
    QTest::newRow("no end of a dictionary") << "<</A 1"_ba;
    QTest::newRow("no key") << "<<1 2>>"_ba;
    QTest::newRow("not hexadecimal") << "<4X>"_ba;
    QTest::newRow("nothing known") << "abc"_ba;
    QTest::newRow("nothing") << ""_ba;
    QTest::newRow("nested very deeply") << QByteArray(100'000, '[');
    QTest::newRow("nested dictionaries") << "<</A"_ba.repeated(100'000);
}

void TestStructure::damagedValues()
{
    QFETCH(const QByteArray, text);
    QVERIFY_THROWS_EXCEPTION(UnreadablePdf, read(text));
}

void TestStructure::damagedDocuments_data()
{
    QTest::addColumn<QByteArray>("pdf");
    const QByteArray good = document({"<< >>"});
    const auto end = [](const QByteArray &position) { return "startxref\n" + position + "\n%%EOF\n"; };
    const auto stream = [&](const QByteArray &dictionary, const QByteArray &data) {
        return withStream(good, dictionary, data);
    };
    QTest::newRow("empty") << QByteArray();
    QTest::newRow("no index") << "%PDF-1.7\n"_ba;
    QTest::newRow("index outside") << good + end("999999");
    QTest::newRow("index below zero") << good + end("-5");
    QTest::newRow("huge position") << good + end("99999999999999999999999999");
    QTest::newRow("index of itself") << document({"<< >>"}, "/Root 1 0 R /Prev " + QByteArray::number(good.indexOf("xref\n")));
    QTest::newRow("no widths") << stream("/Size 1 /Root 1 0 R", "abc");
    QTest::newRow("impossible widths") << stream("/Size 1 /W [9 9 9] /Root 1 0 R", "abc");
    QTest::newRow("negative widths") << stream("/Size 1 /W [1 -4 1] /Root 1 0 R", "abc");
    QTest::newRow("too short") << stream("/Size 1000000 /W [1 2 1] /Root 1 0 R", "abcd");
    QTest::newRow("huge numbers") << stream("/Size 1 /W [1 2 1] /Index [9223372036854775807 9223372036854775807] /Root 1 0 R",
                                            "abcdabcd");
    QTest::newRow("unknown filter") << stream("/Size 1 /W [1 2 1] /Filter /LZWDecode /Root 1 0 R", "abcd");
    QTest::newRow("damaged data") << stream("/Size 1 /W [1 2 1] /Filter /FlateDecode /Root 1 0 R", "abcd");
    QTest::newRow("rows of nothing") << stream(
        "/Size 0 /W [1 2 1] /Filter /FlateDecode /DecodeParms << /Predictor 12 /Columns 4000000000000000000 >> /Root 1 0 R",
        deflated({}));
    QTest::newRow("the longest rows") << stream(
        "/Size 1 /W [1 2 1] /Filter /FlateDecode /DecodeParms << /Predictor 12 /Columns 9223372036854775807 >> /Root 1 0 R",
        deflated("abcd"));
    QTest::newRow("a bomb") << stream("/Size 1 /W [1 2 1] /Filter /FlateDecode /Root 1 0 R",
                                      deflated(QByteArray(300 * 1024 * 1024, 0)));
}

void TestStructure::damagedDocuments()
{
    QFETCH(const QByteArray, pdf);
    QVERIFY_THROWS_EXCEPTION(UnreadablePdf, PdfStructure(pdf, {}).object({1, 0}));
    // The rest of the program does not have to care.
    const FormReport report = examineForm(pdf, {});
    QVERIFY(!report.signatureFields && !report.forbidsChanges && !report.listsLastSignature);
    QCOMPARE(withFormForSigning(pdf, {}, SignedField::New), pdf);
    QCOMPARE(withFormForSigning(pdf, {}, SignedField::Existing), pdf);
}

void TestStructure::everyCutAndEveryFlippedByte_data()
{
    QTest::addColumn<QByteArray>("name");
    QTest::addColumn<QByteArray>("trailer");
    const QByteArray encrypted = Aes128.cipher("user").encrypted({3, 0}, "A").toHex();
    QTest::newRow("ordinary") << "(A)"_ba << "/Root 1 0 R"_ba;
    QTest::newRow("encrypted") << '<' + encrypted + '>' << trailerOf(Aes128);
}

void TestStructure::everyCutAndEveryFlippedByte()
{
    QFETCH(const QByteArray, name);
    QFETCH(const QByteArray, trailer);
    const QByteArray pdf = document({"<< /AcroForm << /Fields 2 0 R /DA () >> >>", "[3 0 R]",
                                     "<< /FT /Sig /T " + name + " /V << /ByteRange [0 1 2 3] >> /Kids [3 0 R] >>"},
                                    trailer);
    QCOMPARE(examineForm(pdf, "user").signatureFields, std::optional(QSet<QString>{u"A"_s}));
    QVERIFY(withFormForSigning(pdf, "user", SignedField::New).size() > pdf.size());
    // This is for the sanitizers. Nothing may escape, whatever comes out.
    for (qsizetype at = 0; at < pdf.size(); ++at) {
        QByteArray changed = pdf;
        for (const char byte : {'\0', '\xff', '9', '<', '(', char(pdf[at] ^ 1)}) {
            changed[at] = byte;
            examineForm(changed, "user");
            listsNewField(changed);
            QVERIFY(withFormForSigning(changed, "user", SignedField::New).startsWith(changed));
        }
        examineForm(pdf.first(at), "user");
        listsNewField(pdf.first(at));
    }
}

void TestStructure::updates()
{
    const QByteArray original = document({"<< /AcroForm 2 0 R >>", "<< /Fields 3 0 R /SigFlags 4 >>", "[]"});
    const QByteArray once = PdfStructure(original, {}).withObject({2, 0}, "(new)");
    const QByteArray twice = PdfStructure(once, {}).withObject({3, 0}, "7");
    QVERIFY(once.startsWith(original) && twice.startsWith(once));
    const PdfStructure structure(twice, {});
    QCOMPARE(structure.object({2, 0}).toString(), u"new"_s);
    QCOMPARE(structure.object({3, 0}).toInteger(), 7);
    QVERIFY(structure.object({4, 0}).isNull());
    const PdfStructure last(twice, {}, PdfStructure::Extent::LastRevision);
    QCOMPARE(last.unpackedObjects(), std::vector<PdfReference>({{3, 0}}));
    QVERIFY(last.object({2, 0}).isNull());

    const QByteArray flagged = withFormForSigning(original, {}, SignedField::Existing);
    QCOMPARE(PdfStructure(flagged, {}).object({2, 0})["SigFlags"].toInteger(), 7);
    QCOMPARE(withFormForSigning(flagged, {}, SignedField::Existing), flagged); // nothing left to do
}

void TestStructure::formsInACircle()
{
    const FormReport report = examineForm(
        document({"<< /AcroForm << /Fields [2 0 R] >> >>", "<< /T (A) /Kids [3 0 R 2 0 R] >>",
                  "<< /T (B) /FT /Sig /Parent 2 0 R /Kids [2 0 R] >>"}),
        {});
    QCOMPARE(report.signatureFields, std::optional(QSet<QString>{u"A.B"_s}));
}

/// Each time that something refers to the object, the blanks are read again.
/// Real documents do not have millions of either.
void TestStructure::objectsBehindBlanks()
{
    constexpr int blanks = 20'000'000;
    QByteArray pdf = document({"<< >>", QByteArray(blanks, ' ') + "7"});
    const qsizetype start = pdf.indexOf("2 0 obj");
    pdf.replace(start, 7 + 1 + blanks, QByteArray(blanks, ' ') + "2 0 obj\n");
    const PdfStructure structure(pdf, {});
    QCOMPARE(structure.object({2, 0}).toInteger(), 7);
    const auto readOften = [&structure] {
        for (int times = 0; times < 100; ++times)
            structure.object({2, 0});
    };
    QVERIFY_THROWS_EXCEPTION(UnreadablePdf, readOften());
}

/// The new index would be the next object after the last one.
void TestStructure::impossibleSize()
{
    const auto withSize = [](const QByteArray &size) {
        const QByteArray pdf = document({"<< /AcroForm << /Fields 2 0 R >> >>", "[]"});
        return withStream(pdf, "/Size " + size + " /W [1 1 1] /Index [0 1] /Root 1 0 R /Prev "
                          + QByteArray::number(pdf.indexOf("xref\n0 3")), QByteArray(3, 0));
    };
    const QByteArray possible = withSize("10");
    QVERIFY(withFormForSigning(possible, {}, SignedField::New).size() > possible.size());
    for (const char *size : {"9223372036854775807", "9223372036854775806", "2147483647", "4294967296"}) {
        const QByteArray pdf = withSize(size);
        QCOMPARE(withFormForSigning(pdf, {}, SignedField::New), pdf);
    }
}

namespace {

/// A document in which object 1 + count + i is packed into object 1 + i, for
/// every i below the count.
QByteArray withPackedObjects(int count, const std::function<QByteArray(int)> &stream, const QByteArray &trailer = {})
{
    QByteArray pdf = "%PDF-1.7\n";
    QByteArray entries;
    const auto add = [&entries](char kind, qsizetype second) {
        entries += kind;
        for (int shift = 24; shift >= 0; shift -= 8)
            entries += char(second >> shift);
        entries += '\0';
    };
    for (int index = 0; index < count; ++index) {
        add(1, pdf.size());
        pdf += QByteArray::number(1 + index) + " 0 obj\n" + stream(index);
    }
    for (int index = 0; index < count; ++index)
        add(2, 1 + index);
    const QByteArray position = QByteArray::number(pdf.size());
    return pdf + "\n1000000 0 obj\n<< /Type /XRef /Size 1000001 /W [1 4 1] /Index [1 " + QByteArray::number(2 * count)
        + "] " + trailer + " /Length " + QByteArray::number(entries.size()) + " >>\nstream\n" + entries
        + "\nendstream\nendobj\nstartxref\n" + position
        + "\n%%EOF\n";
}

} // namespace

/// Each stream reaches to the end of the last one. Together they would take
/// hundreds of times the memory of the document.
void TestStructure::streamsThatShareTheirData()
{
    constexpr int count = 300;
    QByteArray pdf = withPackedObjects(count, [](int index) {
        const QByteArray stream = "<< /Type /ObjStm /N 1 /First 8 /Length 000000000 >>\nstream\n"
            + QByteArray::number(1 + count + index).rightJustified(5, '0') + " 0 7 ";
        return index + 1 < count ? stream : stream + QByteArray(4'000'000, ' ') + "\nendstream\nendobj\n";
    });
    const qsizetype end = pdf.indexOf("\nendstream");
    for (qsizetype at = 0; (at = pdf.indexOf("000000000", at)) >= 0 && at < end; ++at) {
        const qsizetype data = pdf.indexOf("stream\n", at) + 7;
        pdf.replace(at, 9, QByteArray::number(end - data).rightJustified(9, '0'));
    }

    const PdfStructure structure(pdf, {});
    int read = 0;
    try {
        for (; read < count; ++read)
            QCOMPARE(structure.object({1 + count + read, 0}).toInteger(), 7);
    } catch (const UnreadablePdf &) {
    }
    QCOMPARE_GT(read, 10);
    QCOMPARE_LT(read, 100);
}

/// The length of each stream is in the next one.
void TestStructure::streamsThatNeedOneAnother()
{
    const auto chain = [](int count) {
        return withPackedObjects(count, [count](int index) {
            // All have the same length, which is what is packed into them.
            const QByteArray data = QByteArray::number(1 + count + index).rightJustified(7, '0') + " 0 12";
            const QByteArray length = index + 1 < count ? QByteArray::number(1 + count + index + 1) + " 0 R" : "12";
            return "<< /Type /ObjStm /N 1 /First 10 /Length " + length + " >>\nstream\n" + data + "\nendstream\nendobj\n";
        });
    };
    QCOMPARE(PdfStructure(chain(1), {}).object({2, 0}).toInteger(), 12);
    QVERIFY_THROWS_EXCEPTION(UnreadablePdf, PdfStructure(chain(100'000), {}).object({100'001, 0}));
}

void TestStructure::encryptedForms_data()
{
    QTest::addColumn<Encryption>("encryption");
    QTest::addColumn<bool>("isPacked");
    QTest::addColumn<bool>("isInCatalog");
    for (const Encryption &encryption : {Rc4With40Bits, Rc4With128Bits, FilterWithRc4, Aes128, OldAes256, Aes256}) {
        for (const bool isPacked : {false, true}) {
            for (const bool isInCatalog : {false, true})
                QTest::addRow("%s%s%s", encryption.name, isPacked ? ", packed" : "",
                              isInCatalog ? ", in the catalog" : "")
                    << encryption << isPacked << isInCatalog;
        }
    }
}

/// In an object stream strings are not encrypted, but where they are written
/// they have to be.
void TestStructure::encryptedForms()
{
    QFETCH(const Encryption, encryption);
    QFETCH(const bool, isPacked);
    QFETCH(const bool, isInCatalog);
    const PdfCipher cipher = encryption.cipher("user");
    const auto text = [&](int object, const QByteArray &plain) {
        return isPacked ? '(' + QByteArray(plain).replace(")", "\\)") + ')'
                        : '<' + cipher.encrypted({object, 0}, plain).toHex() + '>';
    };
    const auto form = [&](int object) {
        return "<< /Fields 3 0 R /DA " + text(object, "/Helv 9 Tf") + " /DR << /Names [" + text(object, "A)")
            + "] >> >>";
    };
    const QList<QByteArray> objects{
        "<< /Lang " + text(1, "ro") + " /AcroForm " + (isInCatalog ? form(1) : "2 0 R") + " >>", form(2), "[4 0 R]",
        "<< /FT /Sig /T " + text(4, "Signature") + " >>"};
    QByteArray pdf;
    if (isPacked) {
        QByteArray list;
        QByteArray bodies;
        for (int index = 0; index < objects.size(); ++index) {
            list += QByteArray::number(index + 1) + ' ' + QByteArray::number(bodies.size()) + ' ';
            bodies += objects[index] + ' ';
        }
        const QByteArray data = cipher.encrypted({5, 0}, list + bodies);
        pdf = "%PDF-1.7\n5 0 obj\n<< /Type /ObjStm /N 4 /First " + QByteArray::number(list.size()) + " /Length "
            + QByteArray::number(data.size()) + " >>\nstream\n" + data + "\nendstream\nendobj\n";
        const QByteArray entries("\2\5\0\2\5\1\2\5\2\2\5\3\1\11\0", 15);
        pdf = withStream(pdf, "/Size 10 /W [1 1 1] /Index [1 5] " + trailerOf(encryption), entries);
    } else {
        pdf = document(objects, trailerOf(encryption));
    }

    for (const QByteArray &password : {encryption.user, encryption.owner}) {
        QCOMPARE(examineForm(pdf, password).signatureFields, std::optional(QSet<QString>{u"Signature"_s}));
        for (const SignedField field : {SignedField::New, SignedField::Existing}) {
            const QByteArray changed = withFormForSigning(pdf, password, field);
            QVERIFY(changed.startsWith(pdf) && changed.size() > pdf.size());
            QVERIFY(!changed.sliced(pdf.size()).contains("Helv"));
            QCOMPARE(examineForm(changed, password).signatureFields, std::optional(QSet<QString>{u"Signature"_s}));

            const PdfStructure structure(changed, password);
            const PdfValue catalog = structure.object({1, 0});
            const PdfValue form = structure.resolve(catalog["AcroForm"]);
            QCOMPARE(structure.toString(catalog["Lang"]), u"ro"_s);
            QCOMPARE(structure.toString(form["DA"]), u"/Helv 9 Tf"_s);
            QCOMPARE(structure.toString(form["DR"]["Names"].items.at(0)), u"A)"_s);
            QCOMPARE(form["Fields"].kind, field == SignedField::New ? Kind::Array : Kind::Reference);
        }
    }
    QVERIFY(!examineForm(pdf, "other").signatureFields);
    QCOMPARE(withFormForSigning(pdf, "other", SignedField::New), pdf);
}

/// The list moves into the form, and what was encrypted for object 3 has to be
/// encrypted for object 2.
void TestStructure::encryptedStringsFromSeveralObjects()
{
    for (const Encryption &encryption : {Rc4With128Bits, Aes128, Aes256}) {
        const PdfCipher cipher = encryption.cipher("user");
        const QByteArray name = cipher.encrypted({3, 0}, "A").toHex();
        const QByteArray pdf = document(
            {"<< /AcroForm 2 0 R >>", "<< /Fields 3 0 R >>", "[<< /FT /Sig /T <" + name + "> >>]"},
            trailerOf(encryption));
        const QByteArray changed = withFormForSigning(pdf, "user", SignedField::New);
        QVERIFY(changed != pdf);
        const PdfStructure structure(changed, "user");
        const PdfValue field = structure.object({2, 0})["Fields"].items.at(0);
        QCOMPARE(field["T"].reference, PdfReference(2, 0));
        QCOMPARE(structure.toString(field["T"]), u"A"_s);
        QCOMPARE(examineForm(changed, "user").signatureFields, std::optional(QSet<QString>{u"A"_s}));
    }
}

void TestStructure::stringsThatCouldBeEncryptedOrNot()
{
    const QList<QByteArray> objects{"<< /AcroForm 2 0 R >>", "<< /Fields 3 0 R /X << /Contents <00> >> >>", "[]"};
    const QByteArray plain = document(objects);
    QVERIFY(withFormForSigning(plain, {}, SignedField::New) != plain);
    const QByteArray encrypted = document(objects, trailerOf(Rc4With128Bits));
    QCOMPARE(withFormForSigning(encrypted, "user", SignedField::New), encrypted);
}

/// What is decrypted takes memory and time, too, even if it is of no use.
void TestStructure::encryptedStreamsThatShareTheirData()
{
    constexpr int count = 300;
    const QByteArray start = " /Type /ObjStm /N 1 /First 8 /Filter /FlateDecode >>\nstream\n";
    QByteArray pdf = withPackedObjects(count, [&](int index) {
        const QByteArray stream = "<< /Length 000000000" + start;
        return index + 1 < count ? stream : stream + QByteArray(4'000'000, ' ') + "\nendstream\nendobj\n";
    }, trailerOf(Rc4With128Bits));
    const qsizetype end = pdf.lastIndexOf("\nendstream", pdf.lastIndexOf("/XRef"));
    for (qsizetype at = 0; (at = pdf.indexOf("000000000", at)) >= 0 && at < end; ++at)
        pdf.replace(at, 9, QByteArray::number(end - at - 9 - start.size()).rightJustified(9, '0'));

    const PdfStructure structure(pdf, "user");
    int read = 0;
    for (std::string problem; problem != "too much to unpack"; ++read) {
        QCOMPARE_LT(read, 100);
        try {
            structure.object({1 + count + read, 0});
        } catch (const UnreadablePdf &unreadable) {
            problem = unreadable.what();
        }
    }
    QCOMPARE_GT(read, 10);
}

QTEST_GUILESS_MAIN(TestStructure)
#include "test_structure.moc"
