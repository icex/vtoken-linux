// SPDX-License-Identifier: GPL-3.0-or-later
//
// Whether documents that look different are told apart, and those that do not
// are not. Also when something is missing on a page.
#include "looks.h"
#include "pdfbuilder.h"

#include <QElapsedTimer>
#include <QTest>

#include <thread>

using namespace vtoken::sign;
using namespace Qt::StringLiterals;
using namespace std::chrono_literals;

namespace {

struct TestPage {
    QByteArray contents;
    QByteArray more = {}; ///< in the page's dictionary
    QByteArray size = "/MediaBox [0 0 200 100]";
};

/// A signature that can be seen.
struct TestField {
    QByteArray rect;
    QByteArray name = "Signature1";
    QByteArray color = "1 0 0 rg";
};

const QByteArray Square = "20 20 60 60 re f";

// Objects of the first two fields, for the pages that have them.
const QByteArray HasField = "/Annots [300 0 R]";
const QByteArray HasBothFields = "/Annots [300 0 R 302 0 R]";

struct Extras {
    QByteArray comment = {};
    QList<TestField> fields = {};
    QByteArray catalog = {};
    QByteArray object = {}; ///< with the number 299
};

QByteArray document(const QList<TestPage> &pages, const Extras &extras = {})
{
    const QList<TestField> &fields = extras.fields;
    Builder builder;
    builder.pdf += extras.comment;
    QByteArray kids;
    for (qsizetype index = 0; index < pages.size(); ++index)
        kids += number(10 + 2 * index) + " 0 R ";
    QByteArray listed;
    for (qsizetype index = 0; index < fields.size(); ++index)
        listed += number(300 + 2 * index) + " 0 R ";
    builder.add(1, "<< /Type /Catalog /Pages 2 0 R /AcroForm << /Fields [" + listed + "] /SigFlags 3 >> "
                       + extras.catalog + " >>");
    builder.add(299, extras.object.isEmpty() ? "null" : extras.object);
    builder.add(2, "<< /Type /Pages /Kids [" + kids + "] /Count " + number(pages.size()) + " >>");
    for (qsizetype index = 0; index < pages.size(); ++index) {
        const int id = 10 + 2 * int(index);
        builder.add(id, "<< /Type /Page /Parent 2 0 R /Contents " + number(id + 1) + " 0 R " + pages[index].size + ' '
                            + pages[index].more + " >>");
        builder.add(id + 1, streamOf(pages[index].contents));
    }
    for (qsizetype index = 0; index < fields.size(); ++index) {
        const int id = 300 + 2 * int(index);
        builder.add(id, "<< /Type /Annot /Subtype /Widget /FT /Sig /F 4 /T (" + fields[index].name + ") /Rect ["
                            + fields[index].rect + "] /AP << /N " + number(id + 1) + " 0 R >> >>");
        builder.add(id + 1, streamOf(fields[index].color + " 0 0 9 9 re f",
                                     "/Type /XObject /Subtype /Form /BBox [0 0 9 9]"));
    }
    builder.addTable(300 + 2 * int(fields.size()), {});
    return builder.pdf;
}

/// Something that lies on the page and is not a signature.
QByteArray annotation(const QByteArray &rect)
{
    return "/Annots [<< /Type /Annot /Subtype /Square /Rect [" + rect + "] /C [1 0 0] /IC [1 0 0] /F 4 >>]";
}

// The right half of the page: x from 100, y from 50 to 100 as PDF counts it.
const SignaturePlace Corner{0, {0.5, 0, 0.5, 0.5}, u"Signature1"_s};

std::optional<Looks> look(const QByteArray &pdf, const std::optional<SignaturePlace> &signature = {})
{
    return drawPages(pdf, {}, signature, 1min, {});
}

} // namespace

class TestLooks : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase() { initialisePoppler(); }
    void different_data();
    void different();
    void alike_data();
    void alike();
    void missing_data();
    void missing();
    void manyPages();
    void stopped();
    void tooSlow();
};

void TestLooks::different_data()
{
    QTest::addColumn<QByteArray>("one");
    QTest::addColumn<QByteArray>("other");
    QTest::addColumn<bool>("isSigned");
    const auto row = [](const char *name, const QList<TestPage> &one, const QList<TestPage> &other) {
        QTest::newRow(name) << document(one) << document(other) << false;
    };
    row("contents", {{Square}}, {{"20 20 60 59 re f"}});
    row("contents of the last page", {{Square}, {Square}}, {{Square}, {"f"}});
    row("a dot", {{Square}}, {{Square + " 150 50 0.4 0.4 re f"}});
    row("a dot on a page as small as a stamp", {{"1 1 2 2 re f", {}, "/MediaBox [0 0 5 5]"}},
        {{"1 1 2 2 re f 4 4 0.02 0.02 re f", {}, "/MediaBox [0 0 5 5]"}});
    row("a dot on a page as large as a wall", {{Square, {}, "/MediaBox [0 0 9000 9000]"}},
        {{Square + " 4000 4000 1 1 re f", {}, "/MediaBox [0 0 9000 9000]"}});
    row("a color", {{"0.5 g " + Square}}, {{"0.49 g " + Square}});
    row("the order of the pages", {{Square}, {"f"}}, {{"f"}, {Square}});
    row("the number of the pages", {{Square}}, {{Square}, {Square}});
    row("the size", {{"f"}}, {{"f", {}, "/MediaBox [0 0 201 100]"}});
    row("the visible part", {{"f"}}, {{"f", "/CropBox [0 0 100 100]"}});
    row("a turned page", {{Square}}, {{Square, "/Rotate 180"}});
    row("an annotation", {{Square}}, {{Square, annotation("120 60 180 90")}});

    // Only the signature may differ where it is.
    const auto signedRow = [](const char *name, const QList<TestPage> &one, const QList<TestPage> &other,
                              const QList<TestField> &fields) {
        QTest::newRow(name) << document(one) << document(other, {.fields = fields}) << true;
    };
    const TestField signature{"120 60 180 90"};
    signedRow("a signature that is too large", {{Square}}, {{Square, HasField}}, {{"90 60 180 90"}});
    signedRow("a signature elsewhere", {{Square}}, {{Square, HasField}}, {{"10 10 60 40"}});
    signedRow("a signature on another page", {{Square}, {Square}}, {{Square}, {Square, HasField}}, {signature});
    signedRow("a signature on another page, too", {{Square}, {Square}}, {{Square, HasField}, {Square, HasField}},
              {signature});
    signedRow("contents below the signature", {{Square}}, {{Square + " 150 80 5 5 re f", HasField}}, {signature});
    signedRow("an annotation below the signature", {{Square}},
              {{Square, "/Annots [<< /Type /Annot /Subtype /Square /Rect [130 70 170 80] /C [1 0 0] /F 4 >> 300 0 R]"}},
              {signature});
    signedRow("another signature below the signature", {{Square}}, {{Square, HasBothFields}},
              {signature, {"130 70 170 80", "Signature2"}});
    signedRow("not the signature but something in its place", {{Square}}, {{Square, annotation("120 60 180 90")}}, {});
}

void TestLooks::different()
{
    QFETCH(const QByteArray, one);
    QFETCH(const QByteArray, other);
    QFETCH(const bool, isSigned);
    const std::optional<SignaturePlace> signature = isSigned ? std::optional(Corner) : std::nullopt;
    const std::optional<Looks> first = look(one, signature);
    const std::optional<Looks> second = look(other, signature);
    QVERIFY(first && second);
    QVERIFY(first->pages != second->pages);
}

void TestLooks::alike_data()
{
    QTest::addColumn<QByteArray>("one");
    QTest::addColumn<QByteArray>("other");
    const QByteArray plain = document({{Square}, {"f"}});
    QTest::newRow("the same") << plain << plain;
    QTest::newRow("another file") << plain << document({{Square}, {"f"}}, {.comment = "% something else\n"});
    QTest::newRow("a size that was rounded when it was written")
        << document({{Square, {}, "/MediaBox [0 0 200.0000003 100]"}, {"f"}}) << plain;
    const auto row = [](const char *name, const TestPage &page, const QList<TestField> &before,
                        const QList<TestField> &after) {
        const auto pages = [&](const QList<TestField> &fields) -> QList<TestPage> {
            return {{page.contents, fields.isEmpty() ? page.more : HasField + page.more, page.size}, {"f"}};
        };
        QTest::newRow(name) << document(pages(before), {.fields = before})
                            << document(pages(after), {.fields = after});
    };
    row("a signature", {Square}, {}, {{"120 60 180 90"}});
    row("a signature that fills its place", {Square}, {}, {{"100 50 200 100"}});
    row("a field that had a picture", {Square}, {{"120 60 180 90", "Signature1", "0 0 1 rg"}}, {{"120 60 180 90"}});
    row("a signature on a turned page", {Square, "/Rotate 180"}, {}, {{"20 10 80 40"}});
}

void TestLooks::alike()
{
    QFETCH(const QByteArray, one);
    QFETCH(const QByteArray, other);
    const std::optional<Looks> first = look(one, Corner);
    const std::optional<Looks> second = look(other, Corner);
    QVERIFY(first && second);
    QCOMPARE(first->pages, second->pages);
}

void TestLooks::missing_data()
{
    QTest::addColumn<QByteArray>("pdf");
    QTest::addColumn<int>("page");
    const auto fonts = [](const QByteArray &descriptor) {
        return "/Resources << /Font << /F << /Type /Font /Subtype /TrueType /BaseFont /Helvetica /FontDescriptor << "
               "/Type /FontDescriptor /FontName /Helvetica /Flags 32 "
            + descriptor + " >> >> >> >>";
    };
    const QByteArray text = "BT /F 9 Tf 20 20 Td (Text) Tj ET";

    QTest::newRow("nothing") << document({{Square}, {text, fonts({})}}) << -1;
    QTest::newRow("a picture") << document({{Square}, {Square + " /Nope Do"}, {"/Nope Do"}}) << 1;
    QTest::newRow("a picture with a harmless name") << document({{"/Invalid#20Font#20Weight Do"}}) << 0;
    QTest::newRow("a font") << document({{text}}) << 0;
    // The contents of the page are not something that an annotation can show.
    QTest::newRow("an annotation")
        << document({{Square, "/Annots [<< /Type /Annot /Subtype /Stamp /Rect [0 0 9 9] /AP << /N 11 0 R >> >>]"}}) << 0;
    // Nothing but the beginning, which says that this is another kind of font.
    const Extras otherFont{.object = streamOf(QByteArray::fromHex("01000401 0000 0001 01 01 06 8b8b8b0c1e"),
                                              "/Subtype /CIDFontType0C")};
    const QByteArray usesOtherFont = "/FontFile3 299 0 R";
    QTest::newRow("a font of another kind") << document({{Square}, {text, fonts(usesOtherFont)}}, otherFont) << 1;

    // Poppler complains, but everything is there.
    QTest::newRow("nothing but a proper weight") << document({{text, fonts("/FontWeight 450")}}) << -1;
    QTest::newRow("a font of another kind that is not used")
        << document({{"BT /G 9 Tf 20 20 Td (Text) Tj ET",
                      fonts(usesOtherFont).replace("/F <<", "/G << /Type /Font /Subtype /Type1 /BaseFont /Helvetica >> /F <<")}},
                    otherFont)
        << -1;
    const TestPage layered{"/OC /L BDC " + Square + " EMC", "/Resources << /Properties << /L << /Type /OCG >> >> >>"};
    QTest::newRow("a list of layers") << document({layered}, {.catalog = "/OCProperties << >>"}) << -1;
}

void TestLooks::missing()
{
    QFETCH(const QByteArray, pdf);
    QFETCH(const int, page);
    for (const std::optional<SignaturePlace> &signature : {std::optional<SignaturePlace>(), std::optional(Corner)}) {
        const std::optional<Looks> looks = look(pdf, signature);
        QVERIFY(looks);
        QCOMPARE(looks->incompletePage.value_or(-1), page);
    }
}

/// Every page has its place in the result, whichever thread has drawn it.
void TestLooks::manyPages()
{
    QList<TestPage> pages;
    for (int width = 1; width <= 100; ++width)
        pages.append({"0 0 " + number(width) + " 50 re f"});
    const std::optional<Looks> looks = look(document(pages));
    QVERIFY(looks);
    QCOMPARE(looks->pages.size(), pages.size());
    QCOMPARE(looks->pages, look(document(pages))->pages);
    for (qsizetype index = 1; index < looks->pages.size(); ++index)
        QVERIFY(looks->pages[index] != looks->pages[index - 1]);
    std::swap(pages[98], pages[99]);
    const std::optional<Looks> swapped = look(document(pages));
    QVERIFY(looks->pages[97] == swapped->pages[97]);
    QVERIFY(looks->pages[98] == swapped->pages[99]);
}

/// Each of its two pages would take minutes.
QByteArray slowDocument()
{
    const QByteArray slow = QByteArray("0 0 200 100 re f ").repeated(500'000);
    return document({{slow}, {slow}});
}

void TestLooks::stopped()
{
    const QByteArray pdf = slowDocument();
    std::stop_source source;
    const std::jthread user([&source] {
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        source.request_stop();
    });
    QElapsedTimer timer;
    timer.start();
    QVERIFY(!drawPages(pdf, {}, {}, 1min, source.get_token()));
    QCOMPARE_LT(timer.elapsed(), 5000);
}

void TestLooks::tooSlow()
{
    const QByteArray pdf = slowDocument();
    QElapsedTimer timer;
    timer.start();
    QVERIFY(!drawPages(pdf, {}, {}, 300ms, {}));
    QCOMPARE_LT(timer.elapsed(), 5000);
}

QTEST_GUILESS_MAIN(TestLooks)
#include "test_looks.moc"
