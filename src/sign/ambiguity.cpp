// SPDX-License-Identifier: GPL-3.0-or-later
#include "ambiguity.h"

#include "pdfstructure.h"

#include <algorithm>
#include <set>

namespace vtoken::sign {

namespace {

using Kind = PdfValue::Kind;

/// What pages, fields and drawings have besides what is drawn. Much is wrong
/// there in real documents, but nobody sees it, or only after a click. Some of
/// these keys lead back to a page or on to the whole document.
constexpr QByteArrayView NotDrawn[] = {
    "A",          "AA",          "AF",            "Alt",       "B",            "DPart",           "Data",
    "Dest",       "IRT",         "JS",            "Lang",      "LastModified", "Measure",         "Metadata",
    "OPI",        "OutputIntents", "P",           "PA",        "PieceInfo",    "Popup",           "PresSteps",
    "Prop_Build", "PtData",      "SeparationInfo", "StructParent", "StructParents", "StructTreeRoot", "Thumb",
    "ToUnicode",  "Trans",       "VP",
};

bool isDrawn(QByteArrayView key)
{
    return std::ranges::find(NotDrawn, key) == std::end(NotDrawn);
}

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
        collect(value);
        while (!m_open.empty()) {
            const PdfReference next = m_open.back();
            m_open.pop_back();
            collect(m_pdf.checkedObject(next));
        }
    }

private:
    void collect(const PdfValue &value)
    {
        if (value.kind == Kind::Reference && m_seen.insert(value.reference).second)
            m_open.push_back(value.reference);
        if (value.kind == Kind::Dictionary)
            checkKeys(value);
        for (size_t index = 0; index < value.items.size(); ++index) {
            if (value.kind != Kind::Dictionary || isDrawn(value.keys[index]))
                collect(value.items[index]);
        }
    }

    const PdfStructure &m_pdf;
    std::set<PdfReference> m_seen;
    std::vector<PdfReference> m_open;
};

/// Some programs count the pages, others go by the numbers in the tree, and
/// what is wrong there makes some look for the pages themselves.
class PagesCheck
{
public:
    explicit PagesCheck(const PdfStructure &pdf) : m_pdf(pdf) {}

    void checkFrom(const PdfValue &root) { countPages(root, {}, 0); }

private:
    qint64 countPages(const PdfValue &place, const PdfValue &parent, int depth)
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
        if (!hasKids)
            return 1;
        qint64 count = 0;
        for (const PdfValue &kid : kids.items)
            count += countPages(kid, place, depth + 1);
        if (m_pdf.resolve(node["Count"]).toInteger() != count)
            throw UnreadablePdf("a wrong number of pages");
        return count;
    }

    const PdfStructure &m_pdf;
    std::set<PdfReference> m_seen;
};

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
        const bool hasSealedObjects = structure.hasSealedObjects();
        if (catalog.kind != Kind::Dictionary && !(hasSealedObjects && catalog.isNull()))
            throw UnreadablePdf("no catalog");
        PartsCheck parts(structure);
        for (const char *key : {"Pages", "AcroForm", "OCProperties"})
            parts.checkFrom(catalog[key]);
        if (!hasSealedObjects)
            PagesCheck(structure).checkFrom(catalog["Pages"]);
        return {};
    } catch (const UnreadablePdf &problem) {
        return problem.what();
    }
}

} // namespace vtoken::sign
