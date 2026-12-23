// SPDX-License-Identifier: GPL-3.0-or-later
//
// Reading documents as their bytes are: every kind of value, and documents that
// are damaged or meant to do harm. That real ones are read, and written, is
// tested in test_signatures.py.
#include "pdfform.h"
#include "pdfstructure.h"

#include <QTest>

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

PdfValue read(const QByteArray &text)
{
    // The value keeps a view of the text, so the document must live on.
    static std::vector<std::unique_ptr<PdfStructure>> documents;
    documents.push_back(std::make_unique<PdfStructure>(document({text})));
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
    void values();
    void strings_data();
    void strings();
    void damagedValues_data();
    void damagedValues();
    void damagedDocuments_data();
    void damagedDocuments();
    void everyCutAndEveryFlippedByte();
    void updates();
    void formsInACircle();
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
    QTest::newRow("a bomb") << stream("/Size 1 /W [1 2 1] /Filter /FlateDecode /Root 1 0 R",
                                      deflated(QByteArray(300 * 1024 * 1024, 0)));
}

void TestStructure::damagedDocuments()
{
    QFETCH(const QByteArray, pdf);
    QVERIFY_THROWS_EXCEPTION(UnreadablePdf, PdfStructure(pdf).object({1, 0}));
    // The rest of the program does not have to care.
    const FormReport report = examineForm(pdf);
    QVERIFY(!report.signatureFields && !report.forbidsChanges && !report.listsLastSignature);
    QCOMPARE(withFormForSigning(pdf, SignedField::New), pdf);
    QCOMPARE(withFormForSigning(pdf, SignedField::Existing), pdf);
}

void TestStructure::everyCutAndEveryFlippedByte()
{
    const QByteArray pdf = document({"<< /AcroForm << /Fields 2 0 R /DA (x) >> >>", "[3 0 R]",
                                     "<< /FT /Sig /T (A) /V << /ByteRange [0 1 2 3] >> /Kids [3 0 R] >>"});
    QCOMPARE(examineForm(pdf).signatureFields, std::optional(QSet<QString>{u"A"_s}));
    QVERIFY(withFormForSigning(pdf, SignedField::New).size() > pdf.size());
    // This is for the sanitizers. Nothing may escape, whatever comes out.
    for (qsizetype at = 0; at < pdf.size(); ++at) {
        QByteArray changed = pdf;
        for (const char byte : {'\0', '\xff', '9', '<', '(', char(pdf[at] ^ 1)}) {
            changed[at] = byte;
            examineForm(changed);
            listsNewField(changed);
            QVERIFY(withFormForSigning(changed, SignedField::New).startsWith(changed));
        }
        examineForm(pdf.first(at));
        listsNewField(pdf.first(at));
    }
}

void TestStructure::updates()
{
    const QByteArray original = document({"<< /AcroForm 2 0 R >>", "<< /Fields 3 0 R /SigFlags 4 >>", "[]"});
    const QByteArray once = PdfStructure(original).withObject({2, 0}, "(new)");
    const QByteArray twice = PdfStructure(once).withObject({3, 0}, "7");
    QVERIFY(once.startsWith(original) && twice.startsWith(once));
    const PdfStructure structure(twice);
    QCOMPARE(structure.object({2, 0}).toString(), u"new"_s);
    QCOMPARE(structure.object({3, 0}).toInteger(), 7);
    QVERIFY(structure.object({4, 0}).isNull());
    const PdfStructure last(twice, PdfStructure::Extent::LastRevision);
    QCOMPARE(last.unpackedObjects(), std::vector<PdfReference>({{3, 0}}));
    QVERIFY(last.object({2, 0}).isNull());

    const QByteArray flagged = withFormForSigning(original, SignedField::Existing);
    QCOMPARE(PdfStructure(flagged).object({2, 0})["SigFlags"].toInteger(), 7);
    QCOMPARE(withFormForSigning(flagged, SignedField::Existing), flagged); // nothing left to do
}

void TestStructure::formsInACircle()
{
    const FormReport report = examineForm(
        document({"<< /AcroForm << /Fields [2 0 R] >> >>", "<< /T (A) /Kids [3 0 R 2 0 R] >>",
                  "<< /T (B) /FT /Sig /Parent 2 0 R /Kids [2 0 R] >>"}));
    QCOMPARE(report.signatureFields, std::optional(QSet<QString>{u"A.B"_s}));
}

QTEST_GUILESS_MAIN(TestStructure)
#include "test_structure.moc"
