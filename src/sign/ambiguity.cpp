// SPDX-License-Identifier: GPL-3.0-or-later
#include "ambiguity.h"

#include "pdfstructure.h"

#include <algorithm>
#include <cstring>
#include <set>

namespace vtoken::sign {

namespace {

using Kind = PdfValue::Kind;

/// Behind these keys, others can have any name.
constexpr QByteArrayView Collections[] = {
    "CharProcs", "Colorants", "ColorSpace", "D", "ExtGState", "Font",
    "N",         "Pattern",   "Properties", "R", "Shading",   "XObject",
};

/// Throws if a key has two values that are not the same.
void checkKeys(const PdfValue &dictionary)
{
    std::vector<size_t> order(dictionary.keys.size());
    for (size_t index = 0; index < order.size(); ++index)
        order[index] = index;
    std::ranges::sort(order, {}, [&](size_t index) { return std::pair(dictionary.keys[index], index); });
    for (size_t place = 1; place < order.size(); ++place) {
        if (dictionary.keys[order[place - 1]] == dictionary.keys[order[place]]
            && dictionary.items[order[place - 1]].text != dictionary.items[order[place]].text)
            throw UnreadablePdf("two values for the same key");
    }
}

/// Follows the references from the pages to all that they are drawn from.
class PartsCheck
{
public:
    explicit PartsCheck(const PdfStructure &pdf) : m_pdf(pdf) {}

    void checkFrom(const PdfValue &value)
    {
        collect(value, false);
        while (!m_open.empty()) {
            const auto [reference, isCollection] = m_open.back();
            m_open.pop_back();
            collect(m_pdf.checkedObject(reference), isCollection);
        }
    }

private:
    void collect(const PdfValue &value, bool isCollection)
    {
        if (value.kind == Kind::Reference && m_seen.emplace(value.reference, isCollection).second)
            m_open.emplace_back(value.reference, isCollection);
        if (value.kind != Kind::Dictionary) {
            for (const PdfValue &item : value.items)
                collect(item, false);
            return;
        }
        checkKeys(value);
        for (size_t index = 0; index < value.items.size(); ++index) {
            // Scripts are not drawn, and in many real forms they are damaged.
            const QByteArray &key = value.keys[index];
            if (key != "AA" || isCollection)
                collect(value.items[index], std::ranges::find(Collections, key) != std::end(Collections));
        }
    }

    const PdfStructure &m_pdf;
    std::set<std::pair<PdfReference, bool>> m_seen;
    std::vector<std::pair<PdfReference, bool>> m_open;
};

/// Some programs count the pages, others go by the numbers in the tree, and
/// what is wrong there makes some look for the pages themselves.
class PagesCheck
{
public:
    PagesCheck(const PdfStructure &pdf, const PdfValue &root) : m_pdf(pdf) { collect(root, {}, 0); }

    /// The pages in their order.
    const std::vector<PdfReference> &pages() const { return m_pages; }

private:
    void collect(const PdfValue &place, const PdfValue &parent, int depth)
    {
        constexpr int DeepestTree = 100;
        if (depth > DeepestTree)
            throw UnreadablePdf("pages that are nested too deeply");
        if (place.kind != Kind::Reference)
            throw UnreadablePdf("a page that is no object of its own");
        if (!m_seen.insert(place.reference).second)
            throw UnreadablePdf("a page that is there twice");
        const PdfValue node = m_pdf.checkedObject(place.reference);
        if (node.kind != Kind::Dictionary)
            throw UnreadablePdf("a page that is not there");
        if (node["Parent"].kind != parent.kind || node["Parent"].reference != parent.reference)
            throw UnreadablePdf("a page that belongs somewhere else");

        const PdfValue type = m_pdf.resolve(node["Type"]);
        const PdfValue kids = m_pdf.resolve(node["Kids"]);
        const bool hasKids = kids.kind == Kind::Array;
        if (type.isName(hasKids ? "Page" : "Pages"))
            throw UnreadablePdf("a page that could also be a list of pages");
        if (!hasKids) {
            m_pages.push_back(place.reference);
            return;
        }
        const size_t before = m_pages.size();
        for (const PdfValue &kid : kids.items)
            collect(kid, place, depth + 1);
        if (m_pdf.resolve(node["Count"]).toInteger() != qint64(m_pages.size() - before))
            throw UnreadablePdf("a wrong number of pages");
    }

    const PdfStructure &m_pdf;
    std::set<PdfReference> m_seen;
    std::vector<PdfReference> m_pages;
};

/// Files for the web begin with an index for the first page. Programs go by it
/// as long as the file has the size that is said there, and later by the end of
/// the file. Both have to lead to the same document.
void checkBeginning(const PdfStructure &structure, qint64 start, qsizetype size,
                    const std::vector<PdfReference> &pages)
{
    PdfScanner beginning = structure.scannerAt(start);
    beginning.skipSpaceAndComments();
    // Some programs write other things first, but no program takes these for an object.
    if (const char first = PdfScanner(beginning).take(1).front(); !isPdfDigit(first) && !std::strchr("+-.", first))
        return;
    beginning.readDigits();
    beginning.readDigits();
    beginning.expect("obj");
    const PdfValue about = beginning.readValue();
    if (about["Linearized"].isNull() || about["L"].toInteger() != size)
        return;
    beginning.expect("endobj");

    const auto pointsTo = [&](qint64 position, PdfScanner &expected) {
        PdfScanner scanner = structure.scannerAt(position);
        scanner.skipSpace();
        expected.skipSpace();
        return scanner.position() == expected.position();
    };
    // The rest of the index is a stream, or a table, of which the first row counts.
    PdfScanner rest = structure.scannerAt(structure.trailer()["Prev"].toInteger());
    if (rest.accept("xref")) {
        rest.readDigits();
        rest.readDigits();
    }
    const qint64 page = about["P"].isNull() ? 0 : about["P"].toInteger();
    if (!pointsTo(structure.lastSection(), beginning) || !pointsTo(about["T"].toInteger(), rest)
        || about["N"].toInteger() != qint64(pages.size()) || page < 0 || page >= qint64(pages.size())
        || about["O"].toInteger() != pages[size_t(page)].number)
        throw UnreadablePdf("another index at the beginning");
}

} // namespace

std::optional<std::string> findAmbiguity(const QByteArray &pdf)
{
    try {
        if (!pdf.startsWith("%PDF-"))
            throw UnreadablePdf("something in front of the document");
        const PdfStructure structure(pdf);
        structure.checkPlaces();
        const PdfValue &root = structure.trailer()["Root"];
        if (root.kind != Kind::Reference)
            throw UnreadablePdf("a catalog that is no object of its own");
        const PdfValue catalog = structure.checkedObject(root.reference);
        if (catalog.kind != Kind::Dictionary)
            throw UnreadablePdf("no catalog");
        PartsCheck parts(structure);
        for (const char *key : {"Pages", "AcroForm", "OCProperties"})
            parts.checkFrom(catalog[key]);
        const PagesCheck tree(structure, catalog["Pages"]);
        // The first line is a comment, but some programs already read what is
        // on it after the version.
        for (const qint64 start : {0, 8})
            checkBeginning(structure, start, pdf.size(), tree.pages());
        return {};
    } catch (const UnreadablePdf &problem) {
        return problem.what();
    }
}

} // namespace vtoken::sign
