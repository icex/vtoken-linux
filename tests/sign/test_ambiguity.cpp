// SPDX-License-Identifier: GPL-3.0-or-later
//
// Which documents every program reads in the same way, and which ones could
// show one thing here and another thing elsewhere, or after signing.
#include "ambiguity.h"
#include "pdfstructure.h"

#include <QTest>

#include <array>
#include <map>
#include <set>

using namespace vtoken::sign;
using namespace Qt::StringLiterals;

namespace {

QByteArray number(qsizetype value, int digits = 0)
{
    return QByteArray::number(value).rightJustified(digits, '0');
}

QByteArray entry(qsizetype position)
{
    return number(position, 10) + " 00000 n \n";
}

QByteArray streamOf(const QByteArray &data, const QByteArray &more = {})
{
    return "<< /Length " + number(data.size()) + ' ' + more + " >>\nstream\n" + data + "\nendstream";
}

/// Puts a document together, and remembers where everything is.
struct Builder {
    QByteArray pdf = "%PDF-1.7\n";
    std::map<int, qsizetype> positions;

    void add(int id, const QByteArray &body)
    {
        positions[id] = pdf.size();
        pdf += number(id) + " 0 obj\n" + body + "\nendobj\n";
    }

    /// A table with these objects from number 0 on, and the end of the file.
    void addTable(int count, const QByteArray &trailer)
    {
        const qsizetype start = pdf.size();
        pdf += "xref\n0 " + number(count) + "\n0000000000 65535 f \n";
        for (int id = 1; id < count; ++id)
            pdf += positions.contains(id) ? entry(positions[id]) : "0000000000 00000 f \n"_ba;
        addEnd("trailer\n<< /Size " + number(count) + " /Root 1 0 R " + trailer + " >>\n", start);
    }

    /// A stream instead of a table. The entries are kind, second and third field.
    void addTableStream(int first, const QList<std::array<qsizetype, 3>> &entries, const QByteArray &more = {})
    {
        const qsizetype start = pdf.size();
        addEnd("20 0 obj\n" + tableStream(first, entries, "/Root 1 0 R " + more) + "\nendobj\n", start);
    }

    static QByteArray tableStream(int first, const QList<std::array<qsizetype, 3>> &entries, const QByteArray &more)
    {
        QByteArray data;
        for (const auto &[kind, second, third] : entries) {
            const char row[] = {char(kind), char(second >> 8), char(second), char(third)};
            data.append(row, sizeof row);
        }
        return streamOf(data, "/Type /XRef /Size 21 /W [1 2 1] /Index [" + number(first) + ' ' + number(entries.size())
                                  + "] " + more);
    }

private:
    void addEnd(const QByteArray &index, qsizetype start)
    {
        pdf += index + "startxref\n" + number(start) + "\n%%EOF\n";
    }
};

const QByteArray Catalog = "<< /Type /Catalog /Pages 2 0 R /Outlines 6 0 R >>";
const QByteArray Pages = "<< /Type /Pages /Kids [3 0 R] /Count 1 >>";
const QByteArray FirstPage = "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 99 99] /Contents 4 0 R /Rotate 0 >>";

/// One page, another one that is not used, and outlines that lead nowhere.
Builder parts(const QByteArray &before = {})
{
    Builder builder;
    builder.pdf.prepend(before);
    builder.add(1, Catalog);
    builder.add(2, Pages);
    builder.add(3, FirstPage);
    builder.add(4, streamOf("0 0 9 9 re f"));
    builder.add(5, "<< /Type /Page /Parent 2 0 R /Contents 4 0 R >>");
    builder.add(6, "<< /Type /Outlines /First 9 0 R /First 5 0 R >>");
    return builder;
}

QByteArray document()
{
    Builder builder = parts();
    builder.addTable(7, {});
    return builder.pdf;
}

/// The document with another text instead of this one, which it has only once.
/// Everything else stays where it is.
QByteArray changed(const QByteArray &before, const QByteArray &after, QByteArray pdf = document())
{
    if (pdf.count(before) != 1)
        qFatal("%lld times in the document: %s", qint64(pdf.count(before)), before.constData());
    const qsizetype index = std::max(pdf.lastIndexOf("\nxref\n"), pdf.lastIndexOf("\n20 0 obj\n"));
    if (before.size() != after.size() && pdf.indexOf(before) < index)
        qFatal("This would move other objects: %s", before.constData());
    return pdf.replace(before, after);
}

/// The document with another revision, in which the object is this one.
QByteArray updated(int id, const QByteArray &body, const QByteArray &pdf = document())
{
    return PdfStructure(pdf).withObject({id, 0}, body);
}

/// The document with the page and its parent in object 7, a stream that begins
/// with this list of objects and their positions. The index says at which
/// places of the list they are.
QByteArray packed(const QByteArray &list, const QByteArray &objects = Pages + ' ' + FirstPage, int placeOfPages = 0,
                  int placeOfPage = 1)
{
    Builder builder;
    builder.add(1, Catalog);
    builder.add(4, streamOf("0 0 9 9 re f"));
    builder.add(7, streamOf(list + objects, "/Type /ObjStm /N " + number(list.trimmed().split(' ').size() / 2)
                                                + " /First " + number(list.size())));
    builder.addTableStream(1, {{1, builder.positions[1], 0}, {2, 7, placeOfPages}, {2, 7, placeOfPage},
                               {1, builder.positions[4], 0}, {0, 0, 0}, {0, 0, 0}, {1, builder.positions[7], 0}});
    return builder.pdf;
}

/// A document for old and new programs: a table, and a stream that only the
/// new ones know. The table calls these objects deleted.
QByteArray hybrid(std::set<int> hidden)
{
    Builder builder = parts();
    const qsizetype stream = builder.pdf.size();
    QList<std::array<qsizetype, 3>> entries;
    for (int id = 1; id < 7; ++id)
        entries.append(hidden.contains(id) ? std::array<qsizetype, 3>{1, builder.positions[id], 0}
                                           : std::array<qsizetype, 3>{0, 0, 0});
    builder.pdf += "20 0 obj\n" + Builder::tableStream(1, entries, {}) + "\nendobj\n";
    for (const int id : hidden)
        builder.positions.erase(id);
    builder.addTable(7, "/XRefStm " + number(stream));
    return builder.pdf;
}

} // namespace

class TestAmbiguity : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void ambiguous_data();
    void ambiguous();
    void clear_data();
    void clear();
    void encrypted();
};

void TestAmbiguity::ambiguous_data()
{
    QTest::addColumn<QByteArray>("pdf");
    const auto row = [](const char *name) -> QTestData & { return QTest::newRow(name); };
    const QByteArray good = document();
    const QByteArray start = number(good.indexOf("xref\n0 7"));

    // Some programs count from the beginning of the file, others from "%PDF".
    row("something in front") << "\n" + good;
    {
        Builder builder = parts("\n");
        builder.addTable(7, {});
        row("something in front that is counted") << builder.pdf;
    }

    // Where the index is.
    row("nothing") << "%PDF-1.7\n"_ba;
    row("no position") << changed("startxref\n" + start, "startxref\n");
    row("a comment before the position") << changed("startxref\n", "startxref\n%\n");
    row("a sign before the position") << changed("startxref\n", "startxref\n+");
    row("the index begins later") << changed("\n" + start + "\n", "\n" + number(start.toInt() + 1) + "\n");
    row("the index is a page") << changed("\n" + start + "\n", "\n" + number(good.indexOf("3 0 obj")) + "\n");

    // Tables.
    row("a comment in the table") << changed("xref\n0 7\n", "xref\n%\n0 7\n");
    row("short entries") << changed(entry(good.indexOf("3 0 obj")), entry(good.indexOf("3 0 obj")).replace(" \n", "\n"));
    row("long entries") << changed(entry(good.indexOf("3 0 obj")), entry(good.indexOf("3 0 obj")).replace(" \n", "  \n"));
    row("a line too many") << changed("xref\n0 7\n", "xref\n0 7\n\n");
    row("too many entries") << changed("0 7\n", "0 8\n");
    row("an object twice in a table") << changed("trailer", "4 1\n" + entry(good.indexOf("5 0 obj")) + "trailer");
    row("numbers that begin with 1") << changed("xref\n0 7\n", "xref\n1 7\n");
    row("a circle") << changed("/Root 1 0 R", "/Root 1 0 R /Prev " + start);
    row("an older index at 0") << changed("/Root 1 0 R", "/Root 1 0 R /Prev 0");
    row("an older index that is an object") << changed("/Root 1 0 R", "/Root 1 0 R /Prev 5 0 R");
    row("an older index with a sign") << changed("/Prev ", "/Prev +", updated(5, "null"));
    row("two catalogs") << changed("/Root 1 0 R", "/Root 1 0 R /Root 5 0 R");

    // Streams instead of tables.
    const QByteArray stream = packed("2 0 3 42 ");
    row("four widths") << changed("/W [1 2 1]", "/W [1 2 1 0]", stream);
    row("three rows too few") << changed("/Index [1 7]", "/Index [1 9]", stream);
    row("half a range") << changed("/Index [1 7]", "/Index [1 7 9]", stream);
    {
        Builder builder = parts();
        builder.addTableStream(1, {{1, builder.positions[1], 0}, {1, builder.positions[2], 0}, {1, builder.positions[3], 0},
                                   {1, builder.positions[4], 0}, {3, 0, 0}});
        row("an unknown kind of entry") << builder.pdf;
    }

    // Where the objects are.
    const auto moved = [&](const char *object, qsizetype by) {
        return changed(entry(good.indexOf(object)), entry(good.indexOf(object) + by));
    };
    row("an object later") << moved("3 0 obj", 1);
    row("an object that is not used later") << moved("5 0 obj", 1);
    row("another object") << changed(entry(good.indexOf("3 0 obj")), entry(good.indexOf("5 0 obj")));
    row("another generation") << changed("3 0 obj", "3 1 obj");
    row("outside of the file") << moved("6 0 obj", 100'000);
    {
        Builder builder = parts();
        builder.positions[7] = builder.pdf.size();
        builder.pdf += "%\n7 0 obj\nnull\nendobj\n";
        builder.addTable(8, {});
        row("a comment in front of an object") << builder.pdf;
    }

    // Objects in streams.
    row("not in the stream") << packed("2 0 8 42 ");
    row("elsewhere in the stream") << packed("2 0 3 42 ", Pages + ' ' + FirstPage, 0, 0);
    row("twice in a stream") << packed("2 0 3 42 3 122 ", Pages + ' ' + FirstPage + " null");
    row("one in another") << packed("2 0 3 42 8 51 ");
    row("the wrong way round") << packed("3 42 2 0 ", Pages + ' ' + FirstPage, 1, 0);
    row("an object in the list") << changed("/First 14", "/First 0 ", packed("8 0 2 14 3 56 ", Pages + ' ' + FirstPage, 1, 2));
    row("a damaged object in a stream") << packed("2 0 3 42 8 122 ", Pages + ' ' + FirstPage + " (");

    // Older objects that nobody finds as long as the newest index says that
    // there are fewer. Signing makes it say that there are more.
    row("an older object that comes back")
        << changed("/Size 7 /Prev", "/Size 4 /Prev", updated(3, FirstPage + ' ' + QByteArray(9, ' ')));

    // What the page consists of.
    row("contents that do not exist") << changed("/Contents 4 0 R /Rotate", "/Contents 9 0 R /Rotate");
    row("contents that were deleted") << changed(entry(good.indexOf("4 0 obj")), "0000000000 00001 f \n");
    row("contents without a position") << changed(entry(good.indexOf("4 0 obj")), entry(0));
    row("contents with another generation") << changed("/Contents 4 0 R /Rotate", "/Contents 4 1 R /Rotate");
    row("contents for new programs only") << hybrid({4});
    row("two different contents") << changed("/MediaBox [0 0 99 99]", "/Contents 5 0 R      ");
    row("a font with two names") << changed("/MediaBox [0 0 99 99]", "/X << /B 1 /#42 2 >> ");
    row("contents that are too short") << changed("/Length 12", "/Length 11");
    row("contents that are too long") << changed("/Length 12", "/Length 14");
    row("contents in another file") << updated(4, streamOf("f", "/F (other.txt)"));
    row("contents without a line of their own") << changed("stream\n0 0 9 9 re f\n", "stream 0 0 9 9 re f\n");
    row("a page without end") << changed("/Rotate 0 >>\nendobj", "/Rotate 0 >>\n%ndobj");

    // The pages.
    row("a catalog that is none") << changed(Catalog, "7" + QByteArray(Catalog.size() - 1, ' '));
    row("a catalog that is not an object") << changed("/Root 1 0 R", "/Root << /Pages 2 0 R >>");
    row("more pages than there are") << changed("/Count 1", "/Count 2");
    row("fewer pages than there are") << changed("/Count 1", "/Count 0");
    row("no number of pages") << changed("/Count 1", "/Kount 1");
    row("a page that is nothing") << changed(FirstPage, "null" + QByteArray(FirstPage.size() - 4, ' '));
    row("a page that is not an object") << changed("[3 0 R]", "[<<>> ]");
    row("a page that belongs to another") << changed("/Parent 2 0 R /MediaBox", "/Parent 5 0 R /MediaBox");
    row("a page that belongs to nobody") << changed("/Parent 2 0 R /MediaBox", "/Barent 2 0 R /MediaBox");
    row("a page that is there twice") << updated(2, "<< /Type /Pages /Kids [3 0 R 3 0 R] /Count 2 >>");
    row("pages in a circle") << updated(3, "<< /Type /Pages /Parent 2 0 R /Kids [2 0 R] /Count 1 >>");
    row("pages that are a page") << changed("<< /Type /Pages", "<< /Type /Page ");
    row("a page that is pages") << changed("<< /Type /Page /Parent 2 0 R /MediaBox", "<</Type /Pages /Parent 2 0 R /MediaBox");
    row("pages below others") << updated(2, "<< /Type /Pages /Kids [3 0 R] /Count 1 /Parent 5 0 R >>");
}

void TestAmbiguity::ambiguous()
{
    QFETCH(const QByteArray, pdf);
    const std::optional<std::string> reason = findAmbiguity(pdf);
    QVERIFY(reason);
    QVERIFY(!reason->empty());
}

void TestAmbiguity::clear_data()
{
    QTest::addColumn<QByteArray>("pdf");
    const auto row = [](const char *name) -> QTestData & { return QTest::newRow(name); };
    const QByteArray good = document();

    row("a table") << good;
    row("a stream") << packed("2 0 3 42 ");
    row("an update") << updated(3, FirstPage);
    row("several updates") << updated(3, FirstPage, updated(4, streamOf("f"), updated(8, "<< >>")));
    row("an update of streams") << updated(3, FirstPage, packed("2 0 3 42 "));

    // What programs write, although they should not.
    row("something behind the end") << good + QByteArray(5000, '\0') + "<html>";
    row("spaces before the index") << changed("startxref\n", "startxref\n\r\n ");
    row("no last line") << changed("\n%%EOF\n", "");
    row("space in front of the index") << changed("\n" + number(good.indexOf("xref\n0 7")) + "\n",
                                                  "\n" + number(good.indexOf("xref\n0 7") - 1) + "\n");
    row("space in front of an object") << changed(entry(good.indexOf("3 0 obj")), entry(good.indexOf("3 0 obj") - 1));
    row("a last entry that is too short") << changed(" n \ntrailer", " n\ntrailer");
    row("other line ends in the table") << changed(" n \ntrailer", " n\r\ntrailer");
    row("a size that is too small") << changed("/Size 7", "/Size 5");
    row("objects that were never written") << changed(entry(good.indexOf("6 0 obj")), entry(0));
    row("the same entry twice") << changed("/Outlines 6 0 R", "/Pages 2 0 R   ");
    row("a comment in an object") << changed("/Rotate 0 >>\nendobj", "%otate 0 \n>> endobj");
    row("an old line end after stream") << changed("stream\n0 0", "stream\r0 0");
    row("no line end before endstream") << changed("/Length 12", "/Length 13").replace("re f\n", "re f ");
    row("something behind an object in a stream") << packed("2 0 3 49 ", Pages + " endobj " + FirstPage);
    row("a catalog without a type") << changed("<< /Type /Catalog", "<< /Tipe /Catalog");

    // What is wrong where nobody sees it.
    row("something old for new programs only") << hybrid({6});
    row("outlines that are damaged") << changed("<< /Type /Outlines /First 9 0 R", "<< /Type /Outlines (First 9 0 R");
}

void TestAmbiguity::clear()
{
    QFETCH(const QByteArray, pdf);
    const std::optional<std::string> reason = findAmbiguity(pdf);
    QVERIFY2(!reason, reason.value_or("").c_str());
}

/// What is in encrypted streams cannot be examined, but the rest can.
void TestAmbiguity::encrypted()
{
    const QByteArray unreadable = changed("/Index [1 7]", "/Encrypt << >> /Index [1 7]", packed("7 7 7 7 7 7 "));
    QVERIFY(!findAmbiguity(unreadable));
    QVERIFY(findAmbiguity(changed("startxref\n", "startxref\n%\n", unreadable)));

    const QByteArray readable = changed("/Root 1 0 R", "/Root 1 0 R /Encrypt << >>");
    QVERIFY(!findAmbiguity(readable));
    QVERIFY(findAmbiguity(changed("/Count 1", "/Count 2", readable)));
}

QTEST_GUILESS_MAIN(TestAmbiguity)
#include "test_ambiguity.moc"
