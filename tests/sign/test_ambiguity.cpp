// SPDX-License-Identifier: GPL-3.0-or-later
//
// Which documents every program reads in the same way, and which ones could
// show one thing here and another thing elsewhere, or after signing.
#include "ambiguity.h"
#include "encryptions.h"
#include "pdfbuilder.h"
#include "pdfstructure.h"

#include <QTest>

#include <array>
#include <map>
#include <nss.h>
#include <set>

using namespace vtoken::sign;
using namespace Qt::StringLiterals;

namespace {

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
    return PdfStructure(pdf, {}).withObject({id, 0}, body);
}

/// The document with a layer, which is object 7.
QByteArray withLayer(const QByteArray &about, const QByteArray &layer = "<< /Type /OCG /Name (Layer) >>",
                     const QByteArray &catalog = {})
{
    return updated(1, "<< /Type /Catalog /Pages 2 0 R /OCProperties << " + about + " >> " + catalog + " >>",
                   updated(7, layer));
}

/// The document with a visible layer, object 7, and a page with something that
/// belongs to object 8.
QByteArray withLayeredPage(const QByteArray &layer, const QByteArray &part = "/Resources << /Properties << /L 8 0 R >> >>")
{
    return updated(3, FirstPage.chopped(2) + part + " >>", updated(8, layer, withLayer("/OCGs [7 0 R] /D << >>")));
}

/// The document with the page and its parent in object 7, a stream that begins
/// with this list of objects and their positions. The index says at which
/// places of the list they are.
QByteArray packed(const QByteArray &list, const QByteArray &objects = Pages + ' ' + FirstPage, int placeOfPages = 0,
                  int placeOfPage = 1, const QByteArray &keys = {})
{
    Builder builder;
    builder.add(1, Catalog);
    builder.add(4, streamOf("0 0 9 9 re f"));
    builder.add(7, streamOf(list + objects, "/Type /ObjStm /N " + number(list.trimmed().split(' ').size() / 2)
                                                + " /First " + number(list.size()) + ' ' + keys));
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

/// A document for the web, with an index at the beginning, too, so that the
/// first page can be shown before the rest is there.
QByteArray linearized()
{
    std::map<int, qsizetype> positions;
    qsizetype front = 0;
    qsizetype main = 0;
    qsizetype size = 0;
    const auto build = [&] {
        Builder builder;
        const auto addTable = [&](const QByteArray &trailer) {
            builder.pdf += "xref\n0 9\n0000000000 65535 f \n";
            for (int id = 1; id < 9; ++id)
                builder.pdf += entry(positions[id]);
            builder.pdf += "trailer\n<< /Size 9 /Root 1 0 R " + trailer + " >>\nstartxref\n" + number(front, 6)
                + "\n%%EOF\n";
        };
        builder.pdf += "%\xe2\xe3\n";
        builder.add(8, "<< /Linearized 1 /L " + number(size, 6) + " /H [0 0] /O 3 /E 0 /N 1 /T " + number(main + 8, 6) + " >>");
        front = builder.pdf.size();
        addTable("/Prev " + number(main, 6));
        builder.add(1, Catalog);
        builder.add(2, Pages);
        builder.add(3, FirstPage);
        builder.add(4, streamOf("0 0 9 9 re f"));
        builder.add(5, "<< /Type /Page /Parent 2 0 R /Contents 4 0 R >>");
        builder.add(6, "<< >>");
        builder.add(7, "<< >>");
        main = builder.pdf.size();
        addTable({});
        positions = builder.positions;
        size = builder.pdf.size();
        return builder.pdf;
    };
    build(); // The first time only shows where everything will be.
    return build();
}

/// An update for new programs: the older index stays as it is, and only a
/// stream says that these objects are here.
QByteArray updatedForNewPrograms(const std::map<int, QByteArray> &objects, const QByteArray &pdf = document())
{
    Builder builder;
    const qsizetype before = pdf.lastIndexOf("\nxref\n") + 1;
    builder.pdf = pdf;
    for (const auto &[id, body] : objects)
        builder.add(id, body);
    const qsizetype stream = builder.pdf.size();
    QList<std::array<qsizetype, 3>> entries;
    for (int id = 1; id < 7; ++id) {
        const qsizetype old = pdf.indexOf('\n' + number(id) + " 0 obj\n") + 1;
        entries.append({1, objects.contains(id) ? builder.positions[id] : old, 0});
    }
    builder.pdf += "20 0 obj\n" + Builder::tableStream(1, entries, {}) + "\nendobj\n";
    const qsizetype start = builder.pdf.size();
    builder.pdf += "xref\n0 0\ntrailer\n<< /Size 21 /Root 1 0 R /Prev " + number(before) + " /XRefStm " + number(stream)
        + " >>\nstartxref\n" + number(start) + "\n%%EOF\n";
    return builder.pdf;
}

/// An encrypted document, as odd as a test needs it.
struct Protected {
    Encryption encryption = Rc4With128Bits;
    bool isPacked = false;         ///< the pages, in object 7
    QByteArray catalog = Catalog;
    QByteArray pages = Pages;
    QByteArray page = FirstPage;
    QByteArray contents = {};      ///< encrypted, if there is another than usual
    QByteArray contentsKeys = {};
    QByteArray place = "8 0 R";    ///< of what is said about the encryption
    QByteArray description = {};   ///< object 8, if it is something else than that
    QByteArray id = {};            ///< the whole array
    QByteArray more = "null";      ///< object 5, as it is
    bool isForNewPrograms = false; ///< object 8: only they find it

    QByteArray build() const
    {
        const PdfCipher cipher = encryption.cipher("user");
        Builder builder;
        builder.add(1, catalog);
        builder.add(4, streamOf(contents.isEmpty() ? cipher.encrypted({4, 0}, Drawing) : contents, contentsKeys));
        builder.add(5, more);
        builder.add(8, description.isEmpty() ? encryption.dictionary : description);
        QByteArray trailer =
            "/Encrypt " + place + " /ID " + (id.isEmpty() ? "[<" + encryption.id + "> <00>]" : id);
        if (!isPacked) {
            builder.add(2, pages);
            builder.add(3, page);
            if (isForNewPrograms) {
                trailer += " /XRefStm " + number(builder.pdf.size());
                builder.pdf +=
                    "20 0 obj\n" + Builder::tableStream(8, {{1, builder.positions[8], 0}}, {}) + "\nendobj\n";
                builder.positions.erase(8);
            }
            builder.addTable(9, trailer);
            return builder.pdf;
        }
        const QByteArray list = "2 0 3 " + number(pages.size() + 1) + ' ';
        builder.add(7, streamOf(cipher.encrypted({7, 0}, list + pages + ' ' + page),
                                "/Type /ObjStm /N 2 /First " + number(list.size())));
        builder.addTableStream(1, {{1, builder.positions[1], 0}, {2, 7, 0}, {2, 7, 1}, {1, builder.positions[4], 0},
                                   {1, builder.positions[5], 0}, {0, 0, 0}, {1, builder.positions[7], 0},
                                   {1, builder.positions[8], 0}},
                               trailer);
        return builder.pdf;
    }
};

/// An encrypted document with one more revision. In the trailer of this one of
/// the two the text is another one, which has the same size.
QByteArray withTrailers(int revision, const QByteArray &before, const QByteArray &after)
{
    const QByteArray original = Protected().build();
    QByteArray pdf = PdfStructure(original, "user").withObject({5, 0}, "7");
    const qsizetype trailer = pdf.indexOf("trailer", revision == 0 ? 0 : original.size());
    const qsizetype place = pdf.indexOf(before, trailer);
    if (place < 0 || before.size() != after.size())
        qFatal("This is not in the trailer: %s", before.constData());
    return pdf.replace(place, before.size(), after);
}

/// The page with something more in it.
QByteArray withPart(const QByteArray &part)
{
    return updated(3, FirstPage.chopped(2) + part + " >>");
}

/// The page, with these keys in the dictionary of its contents.
QByteArray withContents(const QByteArray &more)
{
    return updated(4, streamOf("0 0 9 9 re f", more));
}

} // namespace

class TestAmbiguity : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase() { QCOMPARE(NSS_NoDB_Init(nullptr), SECSuccess); }
    void ambiguous_data();
    void ambiguous();
    void clear_data();
    void clear();
    void protectedClear_data();
    void protectedClear();
    void protectedAmbiguous_data();
    void protectedAmbiguous();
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
    row("a packet with a short key")
        << packed("2 0 3 42 ", Pages + ' ' + FirstPage, 0, 1, "/DP << /Predictor 12 /Columns 4 >>");
    row("a packet in another file") << packed("2 0 3 42 ", Pages + ' ' + FirstPage, 0, 1, "/F (packet)");
    row("an index with a short key")
        << changed("/Index [1 7]", "/DP << /Predictor 12 /Columns 4 >> /Index [1 7]", stream);
    row("a damaged object in a stream") << packed("2 0 3 42 8 122 ", Pages + ' ' + FirstPage + " (");

    // Older objects that nobody finds as long as the newest index says that
    // there are fewer. Signing makes it say that there are more.
    row("an older object that comes back")
        << changed("/Size 7 /Prev", "/Size 4 /Prev", updated(3, FirstPage + ' ' + QByteArray(9, ' ')));

    // Another index at the beginning, which some programs go by.
    const QByteArray web = linearized();
    const qsizetype front = web.indexOf("xref\n0 9");
    const qsizetype rest = web.lastIndexOf("xref\n0 9");
    const QByteArray split = web.chopped(QByteArrayView("000000\n%%EOF\n").size()) + number(rest, 6) + "\n%%EOF\n";
    row("an index at the beginning that the end does not know") << split;
    row("the same, announced on the first line") << changed("%PDF-1.7\n%\xe2\xe3\n", "%PDF-1.7     ", split);
    row("the same behind a letter") << changed("%PDF-1.7\n%\xe2\xe3\n", "%PDF-1.7xxxxx", split);
    row("the same, which continues on the next line")
        << changed("%PDF-1.7\n%\xe2\xe3\n8 0 obj\n", "%PDF-1.7xxxxx8 0\nobj\n", split);
    row("the same, which continues earlier")
        << changed("%PDF-1.7\n%\xe2\xe3\n8 0 obj\n", "%PDF-1.7xxxxx8\n0 obj\n", split);
    row("the same after a version that is too short") << changed("%PDF-1.7\n%\xe2\xe3\n", "%PDF-1.\n%\xe2\xe3\xe2\n", split);
    row("the same in another comment") << changed("%PDF-1.7\n%\xe2\xe3\n", "%PDF-1.7%%%%%", split);
    row("the rest of the index is elsewhere") << changed("/T " + number(rest + 8, 6), "/T " + number(front + 8, 6), web);
    row("another first page at the beginning") << changed("/O 3", "/O 5", web);
    row("another number of pages at the beginning") << changed("/N 1", "/N 2", web);

    // What the page consists of.
    row("contents that do not exist") << changed("/Contents 4 0 R /Rotate", "/Contents 9 0 R /Rotate");
    row("contents that were deleted") << changed(entry(good.indexOf("4 0 obj")), "0000000000 00001 f \n");
    row("contents without a position") << changed(entry(good.indexOf("4 0 obj")), entry(0));
    row("contents with another generation") << changed("/Contents 4 0 R /Rotate", "/Contents 4 1 R /Rotate");
    row("contents for new programs only") << hybrid({4});
    row("other contents for new programs") << updatedForNewPrograms({{4, streamOf("0 0 1 1 re f")}});
    row("two different contents") << changed("/MediaBox [0 0 99 99]", "/Contents 5 0 R      ");
    row("a font with two names") << changed("/MediaBox [0 0 99 99]", "/X << /B 1 /#42 2 >> ");
    row("contents that are too short") << changed("/Length 12", "/Length 11");
    row("contents that are too long") << changed("/Length 12", "/Length 14");
    row("contents in another file") << withContents("/F (other.txt)");
    row("contents that few programs can unpack") << withContents("/Filter /BrotliDecode");
    row("contents that few programs can unpack twice") << withContents("/Filter [/FlateDecode /BrotliDecode]");
    row("contents with a filter that is none") << withContents("/Filter (FlateDecode)");
    row("contents that are explained twice") << withContents("/Filter /FlateDecode /DP << /Predictor 2 >>");
    row("contents with two depths") << withContents(
        "/Filter /FlateDecode /DecodeParms << /Predictor 2 /BitsPerComponent 8 /BPC 4 >>");
    row("contents with two depths in a list") << withContents(
        "/Filter [/FlateDecode] /DecodeParms [<< /Predictor 2 /BitsPerComponent 8 /BPC 4 >>]");
    row("a picture that some programs invert") << withContents("/Subtype /Image /Decode [0 1] /D [1 0]");
    row("a picture that some programs invert back") << withContents("/Subtype /Image /Decode [1 0] /D null");
    row("a picture that is a mask for some programs") << withContents("/Subtype /Image /IM true");
    row("a picture with two widths") << withContents("/Subtype /Image /Width 9 /W 1");
    row("contents without a line of their own") << changed("stream\n0 0 9 9 re f\n", "stream 0 0 9 9 re f\n");
    row("a page that has a size for some programs") << changed("/MediaBox [0 0 99 99]", "/MediaBox null       ");
    row("the same with an object") << updated(5, "null", changed("/MediaBox [0 0 99 99]", "/MediaBox 5 0 R      "));
    row("a page without end") << changed("/Rotate 0 >>\nendobj", "/Rotate 0 >>\n%ndobj");

    // Nobody sees the scripts behind "AA", but that can also be a name.
    const auto hasDamaged = [&](const char *name, const QByteArray &part) { row(name) << withPart(part); };
    hasDamaged("a picture", "/Resources << /XObject << /AA 9 0 R >> >>");
    hasDamaged("a font", "/Resources << /Font << /AA 9 0 R >> >>");
    hasDamaged("a letter", "/Resources << /Font << /F << /CharProcs << /AA 9 0 R >> >> >> >>");
    hasDamaged("an ink", "/Resources << /ColorSpace << /C [/DeviceN [/AA] 0 0 << /Colorants << /AA 9 0 R >> >>] >> >>");
    hasDamaged("a state of a field", "/Annots [<< /AP << /N << /AA 9 0 R >> >> >>]");
    row("a picture in a list that was seen before")
        << updated(3, FirstPage.chopped(2) + "/X 7 0 R /Resources << /XObject 7 0 R >> >>", updated(7, "<< /AA 9 0 R >>"));

    // Layers that are not shown, or not everywhere.
    row("a hidden layer") << withLayer("/OCGs [7 0 R] /D << /OFF [7 0 R] >>");
    row("a hidden layer that is not listed") << withLayer("/OCGs [] /D << /OFF [7 0 R] >>");
    row("a hidden layer without a list") << withLayer("/D << /OFF [7 0 R] >>");
    row("a hidden layer that is no list") << withLayer("/OCGs [7 0 R] /D << /OFF 7 0 R >>");
    row("hidden layers with exceptions") << withLayer("/OCGs [7 0 R] /D << /BaseState /OFF /ON [7 0 R] >>");
    row("a layer that is hidden in another preset")
        << withLayer("/OCGs [7 0 R] /D << >> /Configs [<< >> << /OFF [7 0 R] >>]");
    row("a list of layers with something else in it") << withLayer("/OCGs [6 7 0 R] /D << >>");
    const QByteArray onlyOnPaper = "<< /Type /OCG /Usage << /Print << /PrintState /ON >> /View << /ViewState /OFF >> >> >>";
    const QByteArray onlyOnScreen = "<< /Type /OCG /Usage << /Print << /PrintState /OFF >> >> >>";
    row("a layer only for paper") << withLayer("/OCGs [7 0 R] /D << >>", onlyOnPaper);
    row("a layer only for the screen") << withLayer("/OCGs [7 0 R] /D << >>", onlyOnScreen);
    row("a layer for one language")
        << withLayer("/OCGs [7 0 R] /D << >>", "<< /Type /OCG /Usage << /Language << /Lang (de) >> >> >>");
    row("a part only for paper") << withLayeredPage(onlyOnPaper);
    row("a picture only for paper") << withLayeredPage(onlyOnPaper, "/Resources << /XObject << /P << /OC 8 0 R >> >> >>");
    row("a note only for paper") << withLayeredPage(onlyOnPaper, "/Annots [<< /Subtype /Square /OC 8 0 R >>]");
    row("a part that is shown if a layer is hidden") << withLayeredPage("<< /Type /OCMD /OCGs 7 0 R /P /AllOff >>");
    row("a part that is shown if one of them is hidden") << withLayeredPage("<< /OCGs [7 0 R] /P /AnyOff >>");
    row("a part with a condition") << withLayeredPage("<< /Type /OCMD /OCGs 7 0 R /VE [/Not 7 0 R] >>");
    row("a part that goes by a layer that is not listed") << withLayeredPage("<< /Type /OCMD /OCGs [5 0 R] >>");
    row("a part that goes by no layer") << withLayeredPage("<< /Type /OCMD /OCGs [] >>");
    const QByteArray note = "/Annots [<< /Subtype /Square /AP << /N 9 0 R >> >>]";
    row("the picture of a note only for paper")
        << updated(9, streamOf("0 0 9 9 re f", "/Subtype /Form /OC 8 0 R"), withLayeredPage(onlyOnPaper, note));

    // What a document does by itself, or when somebody clicks on something.
    const auto withAction = [](const QByteArray &catalog) {
        return withLayer("/OCGs [7 0 R] /D << >>", "<< /Type /OCG /Name (Layer) >>", catalog);
    };
    row("a layer that is hidden in the beginning") << withAction("/OpenAction << /S /SetOCGState /State [/OFF 7 0 R] >>");
    row("a layer that is hidden after something else")
        << withAction("/OpenAction << /S /Named /Next [<< /S /SetOCGState /State [/OFF 7 0 R] >>] >>");
    row("a layer and a script") << withAction("/OpenAction << /S /JavaScript /JS (this.getOCGs\\(\\)) >>");
    row("a layer and a script with a name")
        << withAction("/Names << /JavaScript << /Names [(a) << /S /JavaScript /JS (this.getOCGs\\(\\)) >>] >> >>");
    row("a layer and a script before printing")
        << withAction("/AA << /WP << /S /JavaScript /JS (this.getOCGs\\(\\)) >> >>");
    row("a layer that is hidden when somebody clicks")
        << withLayeredPage("<< /Type /OCG >>", "/Annots [<< /Subtype /Link /A << /S /SetOCGState /State [/OFF 8 0 R] >> >>]");
    row("a layer that is hidden when the page appears")
        << withLayeredPage("<< /Type /OCG >>", "/AA << /O << /S /SetOCGState /State [/OFF 8 0 R] >> >>");

    // A note that nobody sees until the document is open elsewhere.
    const QByteArray show = "<< /S /Hide /T (Note) /H false >>";
    const auto withCatalog = [](const QByteArray &part) { return updated(1, Catalog.chopped(2) + part + " >>"); };
    row("a note that appears in the beginning") << withCatalog("/OpenAction " + show);
    row("a note that appears after something else") << withCatalog("/OpenAction << /S /Named /Next [" + show + "] >>");
    row("a note that appears before printing") << withCatalog("/AA << /WP " + show + " >>");
    row("a note that appears with a bookmark") << withCatalog("/Outlines << /First << /A " + show + " >> >>");
    row("a note that appears with the page") << withPart("/AA << /O " + show + " >>");
    row("a note that appears with a field")
        << withPart("/Annots [<< /Subtype /Widget /AA << /PV " + show + " /K 99 0 R >> >>]");
    row("a note that appears with a click") << withPart("/Annots [<< /Subtype /Link /A " + show + " >>]");

    // What is on paper instead of what is on the screen, or in some programs.
    row("another picture for paper")
        << withPart("/Resources << /XObject << /P << /Subtype /Image /Alternates [<< /DefaultForPrinting true >>] >> >> >>");
    row("a note with a page of another document")
        << updated(9, streamOf("0 0 9 9 re f", "/Subtype /Form /Ref << /F (other.pdf) /Page 0 >>"), withPart(note));
    row("a page of another document")
        << withPart("/Resources << /XObject << /P << /Subtype /Form /Ref << /F (other.pdf) /Page 0 >> >> >> >>");
    row("a note that is only printed") << withPart("/Annots [<< /Subtype /Square /F 36 >>]");
    row("a note that is shown to some programs") << withPart("/Annots [<< /Subtype /Square /F 32.0 >>]");
    row("a number that is too large for some programs") << withPart("/Annots [<< /Subtype /Square /F 4294967330 >>]");
    row("a negative one") << withPart("/UserUnit -4294967295.5");

    // The pages.
    row("a catalog that refers to nothing") << changed("/Outlines 6 0 R", "/Outlines 0 0 R");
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
    const std::optional<std::string> reason = findAmbiguity(pdf, {});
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
    const QByteArray web = linearized();
    row("an index at the beginning") << web;
    row("an index at the beginning that is out of date") << updated(3, FirstPage, changed("/N 1", "/N 2", web));
    row("filters") << withContents("/Filter [/A85 /ASCIIHexDecode /LZWDecode /Fl] /DecodeParms [null null null null]");
    row("a filter that is somewhere else") << updated(7, "/DCTDecode", withContents("/Filter 7 0 R"));
    row("a filter that is no filter") << updated(3, FirstPage.chopped(2) + "/V << /Filter /Adobe.PPKLite >> >>");

    // What programs write, although they should not.
    row("something behind the end") << good + QByteArray(5000, '\0') + "<html>";
    row("spaces before the index") << changed("startxref\n", "startxref\n\r\n ");
    {
        Builder builder;
        builder.pdf = "%PDF-1.4 Scanner 2000\n";
        for (const auto &[id, body] : {std::pair(1, Catalog), std::pair(2, Pages), std::pair(3, FirstPage)})
            builder.add(id, body);
        builder.add(4, streamOf("0 0 9 9 re f"));
        builder.addTable(5, {});
        row("a name on the first line") << builder.pdf;
    }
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
    row("a layer") << withLayer("/OCGs [7 0 R] /D << /BaseState /ON /ON [7 0 R] /OFF [] /Order [7 0 R] "
                                "/AS [<< /Event /Print /Category [/Print] /OCGs [7 0 R] >>] >>",
                                "<< /Type /OCG /Name (Layer) /Usage << /CreatorInfo << /Creator (X) >> /PageElement << /Subtype "
                                "/HF >> /Print << /PrintState /ON >> /View << /ViewState /ON >> >> >>");
    row("no layers") << withLayer("/D << /Order [] >>");
    row("a part in a layer") << withLayeredPage("<< /Type /OCG /Name (Layer) >>");
    row("a part that goes by a layer") << withLayeredPage("<< /Type /OCMD /OCGs 7 0 R >>");
    row("a part that goes by layers") << withLayeredPage("<< /Type /OCMD /OCGs [7 0 R] /P /AllOn >>");
    row("a layer and a link")
        << withLayer("/OCGs [7 0 R] /D << >>", "<< /Type /OCG /Name (Layer) >>", "/OpenAction << /S /GoTo /D [3 0 R /Fit] >>");
    row("a script without layers") << updated(1, Catalog.chopped(2) + "/OpenAction << /S /JavaScript /JS (x) >> >>");
    row("large numbers") << withPart("/X [2147483647 -2147483647 0.0000000000001 12345678.90123456789]");
    row("a part that is no layer") << withLayeredPage("<< /MCID 0 /P /AllOff >>");
    row("things with names like that")
        << withPart("/Resources << /XObject << /OC 5 0 R /OCGs 5 0 R /Alternates 5 0 R /Properties 5 0 R >> >>");
    row("a note that is hidden") << withPart("/Annots [<< /Subtype /Popup /F 34 >> << /Subtype /Square /F 4 >>]");
    row("a catalog without a type") << changed("<< /Type /Catalog", "<< /Tipe /Catalog");

    // What is wrong where nobody sees it.
    row("something old for new programs only") << hybrid({6});
    row("something else for new programs") << updatedForNewPrograms({{6, "<< >>"}});
    row("scripts that are damaged") << withPart("/Annots [<< /AA 9 0 R >>]");
    row("outlines that are damaged") << changed("<< /Type /Outlines /First 9 0 R", "<< /Type /Outlines (First 9 0 R");
}

void TestAmbiguity::clear()
{
    QFETCH(const QByteArray, pdf);
    const std::optional<std::string> reason = findAmbiguity(pdf, {});
    QVERIFY2(!reason, reason.value_or("").c_str());
}

void TestAmbiguity::protectedClear_data()
{
    QTest::addColumn<QByteArray>("pdf");
    const auto row = [](const char *name) -> QTestData & { return QTest::newRow(name); };
    for (const Encryption &encryption : {Rc4With40Bits, Rc4With128Bits, FilterWithRc4, Aes128, OldAes256, Aes256}) {
        QTest::addRow("%s", encryption.name) << Protected{.encryption = encryption}.build();
        QTest::addRow("%s, packed", encryption.name) << Protected{.encryption = encryption, .isPacked = true}.build();
    }
    row("described in the trailer") << Protected{.place = Rc4With128Bits.dictionary}.build();
    row("one identifier") << Protected{.id = "[<" + Rc4With128Bits.id + ">]"}.build();
    row("two revisions") << withTrailers(0, "/ID", "/ID");
    row("an older section that says nothing about the document")
        << withTrailers(0, "/Root 1 0 R /Encrypt 8 0 R /ID", QByteArray("/X").leftJustified(30));
    row("nothing drawn") << Protected{.encryption = Aes256, .contents = QByteArray(16, 'x')}.build();
    row("metadata that are not encrypted")
        << Protected{.encryption = Aes256,
                     .catalog = Catalog.chopped(2) + "/Metadata 5 0 R >>",
                     .page = FirstPage.chopped(2) + "/Metadata 5 0 R >>",
                     .more = streamOf("<x/>", "/Type /Metadata /Subtype /XML")}
               .build();
    const QByteArray text = Aes256.cipher("user").encrypted({3, 0}, "text").toHex();
    row("strings")
        << Protected{.encryption = Aes256,
                     .page = FirstPage.chopped(2) + "/A () /B <" + text + "> /C << /ByteRange [] /Contents <00> >> >>"}
               .build();
    row("a note") << Protected{.encryption = Aes256,
                               .page = FirstPage.chopped(2) + "/Annots [<< /Type /Annot /FT /Sig /Contents <" + text
                                   + "> >> << /Contents <" + text + "> >>] >>"}
                         .build();
}

void TestAmbiguity::protectedClear()
{
    QFETCH(const QByteArray, pdf);
    for (const char *password : {"user", "owner"}) {
        const std::optional<std::string> reason = findAmbiguity(pdf, password);
        QVERIFY2(!reason, reason.value_or("").c_str());
    }
    QVERIFY(findAmbiguity(pdf, {}));
    QVERIFY(findAmbiguity(pdf, "other"));
}

void TestAmbiguity::protectedAmbiguous_data()
{
    QTest::addColumn<QByteArray>("pdf");
    QTest::addColumn<std::string>("reason");
    const auto row = [](const char *name, const Protected &document, const char *reason) {
        QTest::newRow(name) << document.build() << std::string(reason);
    };

    // What is packed is examined like everything else.
    for (const Encryption &encryption : {Rc4With128Bits, Aes128, Aes256}) {
        QTest::addRow("a wrong number of packed pages, %s", encryption.name)
            << Protected{.encryption = encryption,
                         .isPacked = true,
                         .pages = "<< /Type /Pages /Kids [3 0 R] /Count 2 >>"}
                   .build()
            << std::string("a wrong number of pages");
    }
    row("a key twice in a packed page", {.isPacked = true, .page = FirstPage.chopped(2) + "/Rotate 90 >>"},
        "two values for the same key");
    {
        QByteArray pdf = Protected{.encryption = Aes256, .isPacked = true}.build();
        const qsizetype lastBlock = pdf.indexOf("\nendstream", pdf.indexOf("\n7 0 obj")) - 16;
        pdf[lastBlock - 1] = char(pdf[lastBlock - 1] ^ 0x80);
        QTest::newRow("a damaged packet") << pdf << std::string("encrypted data with a damaged end");
    }

    // Where the description of the encryption is.
    const char *several = "an encryption that is described in several objects";
    const char *notForAll = "a reference to an object that not all programs find";
    row("no description", {.place = "9 0 R"}, notForAll);
    row("a packed description", {.isPacked = true, .place = "2 0 R"}, "an object stream that cannot be decrypted yet");
    row("a description for new programs", {.isForNewPrograms = true}, notForAll);
    row("a description that is a stream", {.description = streamOf("x")},
        "a stream where it should not be");
    {
        Encryption encryption = Aes128;
        encryption.dictionary.replace("<< /StdCF << /CFM /AESV2 /Length 16 >> >>", "5 0 R");
        Protected document{.contents = "x", .place = "8 0 R", .description = encryption.dictionary,
                           .more = "<< /StdCF << /CFM /AESV2 /Length 16 >> >>"};
        row("a description in two objects", document, several);
    }
    row("a reference in the description", {.description = Rc4With128Bits.dictionary.chopped(2) + "/X 4 0 R >>"},
        several);

    // Every revision has to say the same.
    const auto revision = [](const char *name, int number, const char *before, const char *after, const char *reason) {
        QTest::newRow(name) << withTrailers(number, before, after) << std::string(reason);
    };
    const char *encryptions = "revisions with different encryption";
    const char *identifiers = "revisions with different identifiers";
    revision("another encryption before", 0, "/Encrypt 8 0 R", "/Encrypt 5 0 R", encryptions);
    revision("another encryption afterwards", 1, "/Encrypt 8 0 R", "/Encrypt 5 0 R", encryptions);
    revision("no encryption before", 0, "/Encrypt 8 0 R", "              ", encryptions);
    revision("no encryption afterwards", 1, "/Encrypt 8 0 R", "              ", encryptions);
    revision("another identifier before", 0, "<26fc", "<26fd", identifiers);
    revision("another identifier afterwards", 1, "<26fc", "<26fd", identifiers);
    revision("no identifier before", 0, "/ID", "/XX", identifiers);
    row("an identifier elsewhere", {.id = "5 0 R", .more = "[<" + Rc4With128Bits.id + ">]"},
        "an unusual identifier of the document");
    row("the first identifier elsewhere", {.id = "[5 0 R]", .more = '<' + Rc4With128Bits.id + '>'},
        "an unusual identifier of the document");

    // What some programs do not decrypt.
    const char *orNot = "something that could be encrypted or not";
    row("contents that are an index", {.contentsKeys = "/Type /XRef"}, "a stream that could be encrypted or not");
    row("contents that are metadata", {.contentsKeys = "/Type /Metadata"}, orNot);
    row("contents that are also metadata",
        {.page = FirstPage.chopped(2) + "/Metadata 4 0 R >>", .contentsKeys = "/Type /Metadata"}, orNot);
    row("contents that are the metadata of the document", {.catalog = Catalog.chopped(2) + "/Metadata 4 0 R >>"},
        orNot);
    row("the same with another generation", {.catalog = Catalog.chopped(2) + "/Metadata 4 1 R >>"}, orNot);
    row("packed pages that are the metadata of the document",
        {.isPacked = true, .catalog = Catalog.chopped(2) + "/Metadata 7 0 R >>"}, orNot);
    row("a page that uses the description", {.page = FirstPage.chopped(2) + "/Resources 8 0 R >>"}, orNot);

    // Programs repair these in different ways.
    const QByteArray good = Aes256.cipher("user").encrypted({4, 0}, Drawing);
    QByteArray damaged = good;
    damaged[15] = char(damaged[15] ^ 0x20);
    row("contents with a damaged end", {.encryption = Aes256, .contents = damaged},
        "encrypted data with a damaged end");
    row("contents with half a block", {.encryption = Aes256, .contents = good + "12345678"},
        "encrypted data of impossible length");
    row("a string that is not encrypted", {.encryption = Aes256, .page = FirstPage.chopped(2) + "/X (text) >>"},
        "encrypted data of impossible length");
    row("a string that is only one block",
        {.encryption = Aes256, .page = FirstPage.chopped(2) + "/X (0123456789abcdef) >>"},
        "an encrypted string that is too short");
    row("a color table that only has the name of a signature's contents",
        {.encryption = Aes256,
         .page = FirstPage.chopped(2)
             + "/X << /ByteRange [0 1 2 3] /Contents [/Indexed /DeviceRGB 1 (text)] >> >>"},
        "encrypted data of impossible length");
    row("a string next to something that belongs to the encryption",
        {.page = FirstPage.chopped(2) + "/X << /CF 1 /Y (text) >> >>"}, "a string that could be encrypted or not");

    // The text of a note is drawn, but that of a signature is not encrypted.
    const auto withNote = [&](const char *name, const QByteArray &note, const char *reason) {
        row(name, {.encryption = Aes256, .page = FirstPage.chopped(2) + "/Annots [<< " + note + " >>] >>"}, reason);
    };
    const QByteArray text = "/Contents <" + Aes256.cipher("user").encrypted({3, 0}, "text").toHex() + '>';
    const char *noteOrNot = "a string that could be encrypted or not";
    withNote("a note that is not encrypted", "/Subtype /FreeText /Contents (text)",
             "encrypted data of impossible length");
    withNote("a note that is also a signature", "/Subtype /FreeText /Type /Sig " + text, noteOrNot);
    withNote("a note that covers a part of the file", "/Subtype /FreeText /Type /Annot /ByteRange [0 1 2 3] " + text,
             noteOrNot);
    withNote("a note in a field for signatures", "/Subtype /FreeText /FT /Sig " + text, noteOrNot);
}

void TestAmbiguity::protectedAmbiguous()
{
    QFETCH(const QByteArray, pdf);
    QTEST(findAmbiguity(pdf, "user").value_or(""), "reason");
}

QTEST_GUILESS_MAIN(TestAmbiguity)
#include "test_ambiguity.moc"
