// SPDX-License-Identifier: GPL-3.0-or-later
#include "ambiguity.h"

#include "pdfstructure.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <set>

namespace vtoken::sign {

namespace {

using Kind = PdfValue::Kind;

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

/// What a value is for.
enum class Role {
    Other,
    Collection,  ///< of things that can have any name
    Appearances, ///< what an annotation looks like: a picture for each case, or a collection of them
    Layers,      ///< a collection of layers
    Layer,       ///< one of them, or a list
    Note,        ///< an annotation, or a list of them
    Metadata,    ///< a description that is not drawn
};

Role roleOf(QByteArrayView key, Role parent)
{
    constexpr QByteArrayView Collections[] = {
        "CharProcs", "Colorants", "ColorSpace", "ExtGState", "Font", "Pattern", "Shading", "XObject",
    };

    if (parent == Role::Collection)
        return Role::Other;
    if (parent == Role::Appearances)
        return Role::Collection;
    if (parent == Role::Layers)
        return Role::Layer;
    if (key == "AP")
        return Role::Appearances;
    if (key == "Properties")
        return Role::Layers;
    if (key == "OC" || key == "OCGs")
        return Role::Layer;
    if (key == "Annots")
        return Role::Note;
    if (key == "Metadata")
        return Role::Metadata;
    const bool isCollection = std::ranges::find(Collections, key) != std::end(Collections);
    return isCollection ? Role::Collection : Role::Other;
}

/// Follows the references from the pages to all that they are drawn from. What
/// is there has to be the same for all programs, and nothing may be hidden, or
/// shown only sometimes.
class PartsCheck
{
public:
    PartsCheck(const PdfStructure &pdf, const PdfValue &catalog)
        : m_pdf(pdf), m_metadata(catalog["Metadata"]), m_encryption(pdf.trailer()["Encrypt"])
    {
        // Then some programs would not find what is packed there.
        if (m_pdf.isEncrypted() && m_pdf.isPacket(m_metadata.reference.number))
            throw UnreadablePdf("something that could be encrypted or not");
        const PdfValue about = m_pdf.resolve(catalog["OCProperties"]);
        for (const PdfValue &layer : m_pdf.resolve(about["OCGs"]).items) {
            // Some programs do not read any further.
            if (layer.kind != Kind::Reference)
                throw UnreadablePdf("a list of layers with something else in it");
            m_layers.insert(layer.reference);
        }
        checkPreset(about["D"]);
        for (const PdfValue &preset : m_pdf.resolve(about["Configs"]).items)
            checkPreset(preset);
    }

    void checkFrom(const PdfValue &value)
    {
        collect(value, Role::Other);
        while (!m_open.empty()) {
            const auto [reference, role] = m_open.back();
            m_open.pop_back();
            const PdfValue value = m_pdf.checkedObject(reference);
            if (value.isNull())
                throw UnreadablePdf("a reference to nothing");
            if (m_pdf.isEncrypted() && role != Role::Metadata)
                checkDecryption(reference, value);
            collect(value, value.isStream && role == Role::Collection ? Role::Other : role);
        }
    }

    bool hasLayers() const { return !m_layers.empty(); }

    /// Looks for actions that show what was hidden, in these values and in the
    /// scripts that checkFrom() has left out. What cannot be read is skipped:
    /// many real documents have damaged scripts and bookmarks.
    void checkActions(std::vector<PdfValue> open)
    {
        std::ranges::move(m_scripts, std::back_inserter(open));
        std::set<PdfReference> seen;
        while (!open.empty()) {
            PdfValue value = std::move(open.back());
            open.pop_back();
            bool showsSomething = false;
            try {
                if (value.kind == Kind::Reference) {
                    if (!seen.insert(value.reference).second)
                        continue;
                    value = m_pdf.object(value.reference);
                }
                showsSomething = m_pdf.resolve(value["S"]).isName("Hide");
            } catch (const UnreadablePdf &) {
            }
            if (showsSomething)
                throw UnreadablePdf("an action that shows something hidden");
            std::ranges::move(value.items, std::back_inserter(open));
        }
    }

private:
    void collect(const PdfValue &value, Role role)
    {
        const bool isCollection = role == Role::Collection || role == Role::Layers;
        if (value.kind == Kind::Reference && m_seen.emplace(value.reference, role).second)
            m_open.emplace_back(value.reference, role);
        if (value.kind == Kind::Number && std::abs(value.text.toDouble()) > std::numeric_limits<int>::max())
            throw UnreadablePdf("a number that is too large for some programs");
        if (value.kind != Kind::Dictionary) {
            for (const PdfValue &item : value.items)
                collect(item, isCollection ? Role::Other : role);
            return;
        }
        checkKeys(value);
        if (role == Role::Layer)
            checkLayer(value);
        if (role == Role::Note)
            checkNote(value);
        if (role == Role::Other) {
            checkPicture(value);
            checkAction(value);
        }
        for (size_t index = 0; index < value.items.size(); ++index) {
            // To some programs this is the same as no key at all. Others then
            // do not look for the value where it would be otherwise.
            if (value.items[index].isNull())
                throw UnreadablePdf("a key without a value");
            // Scripts are not drawn, and in many real forms they are damaged.
            const QByteArray &key = value.keys[index];
            if (key != "AA" || isCollection || hasLayers())
                collect(value.items[index], roleOf(key, role));
            else
                m_scripts.push_back(value.items[index]);
        }
    }

    /// These parts can do without encryption, and programs recognise them in
    /// different ways. So nothing may be drawn from them.
    void checkDecryption(PdfReference reference, const PdfValue &value) const
    {
        if (reference.number == m_metadata.reference.number || reference.number == m_encryption.reference.number
            || m_pdf.resolve(value["Type"]).isName("Metadata"))
            throw UnreadablePdf("something that could be encrypted or not");
    }

    void checkPreset(const PdfValue &value) const
    {
        const PdfValue preset = m_pdf.resolve(value);
        const PdfValue all = m_pdf.resolve(preset["BaseState"]);
        const PdfValue hidden = m_pdf.resolve(preset["OFF"]);
        const bool hidesSome = !hidden.isNull() && (hidden.kind != Kind::Array || !hidden.items.empty());
        if (hidesSome || !(all.isNull() || all.isName("ON")))
            throw UnreadablePdf("a hidden layer");
    }

    /// Either a layer, or a rule that says which layers something belongs to.
    void checkLayer(const PdfValue &layer) const
    {
        const PdfValue usage = m_pdf.resolve(layer["Usage"]);
        for (const QByteArray &key : usage.keys) {
            if (key == "CreatorInfo" || key == "PageElement")
                continue; // These only describe the layer.
            const PdfValue state = m_pdf.resolve(m_pdf.resolve(usage[key])[key + "State"]);
            const bool isKnown = key == "View" || key == "Print" || key == "Export";
            if (!isKnown || !(state.isNull() || state.isName("ON")))
                throw UnreadablePdf("a layer that is not always shown");
        }

        if (layer.hasKey("VE"))
            throw UnreadablePdf("a layer with a condition");
        if (!layer.hasKey("OCGs"))
            return;
        const PdfValue policy = m_pdf.resolve(layer["P"]);
        if (!policy.isNull() && !policy.isName("AnyOn") && !policy.isName("AllOn"))
            throw UnreadablePdf("something that is shown if a layer is hidden");
        // Without a layer that is listed, some programs show it and others do not.
        const PdfValue &layers = layer["OCGs"];
        const auto isListed = [this](const PdfValue &value) {
            return value.kind == Kind::Reference && m_layers.contains(value.reference);
        };
        if (isListed(layers))
            return;
        const PdfValue list = m_pdf.resolve(layers);
        if (list.kind != Kind::Array || list.items.empty() || !std::ranges::all_of(list.items, isListed))
            throw UnreadablePdf("something that belongs to an unknown layer");
    }

    void checkNote(const PdfValue &note) const
    {
        // The text is drawn, but that of a signature is not encrypted, and
        // programs recognise signatures in different ways.
        const PdfValue type = m_pdf.resolve(note["Type"]);
        const bool isUsual = type.isNull() ? !note.hasKey("FT") : type.isName("Annot");
        const PdfValue &text = note["Contents"];
        if ((!isUsual || note.hasKey("ByteRange")) && text.kind == Kind::String && text.reference != PdfReference())
            throw UnreadablePdf("a string that could be encrypted or not");

        constexpr qint64 Hidden = 1 << 1;
        constexpr qint64 NotOnScreen = 1 << 5;
        const PdfValue flags = m_pdf.resolve(note["F"]);
        if (!flags.isNull() && (flags.toInteger() & (Hidden | NotOnScreen)) == NotOnScreen)
            throw UnreadablePdf("an annotation that is only printed");
    }

    void checkPicture(const PdfValue &picture) const
    {
        if (picture.hasKey("Alternates"))
            throw UnreadablePdf("a picture with alternatives");
        if (picture.hasKey("Ref") && m_pdf.resolve(picture["Subtype"]).isName("Form"))
            throw UnreadablePdf("a page of another document");
    }

    /// Programs do this when the document appears, or when somebody clicks.
    void checkAction(const PdfValue &action) const
    {
        if (m_pdf.resolve(action["S"]).isName("Hide"))
            throw UnreadablePdf("an action that shows something hidden");
        if (hasLayers() && (action.hasKey("JS") || m_pdf.resolve(action["S"]).isName("SetOCGState")))
            throw UnreadablePdf("an action that could hide a layer");
    }

    const PdfStructure &m_pdf;
    const PdfValue m_metadata;
    const PdfValue m_encryption;
    std::set<PdfReference> m_layers;
    std::set<std::pair<PdfReference, Role>> m_seen;
    std::vector<std::pair<PdfReference, Role>> m_open;
    std::vector<PdfValue> m_scripts;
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

/// The first line is a comment, but some programs already look for an object on
/// it, and they do not agree where to begin.
void checkFirstLine(const PdfStructure &structure, QByteArrayView pdf)
{
    constexpr QByteArrayView Version = "%PDF-0.0";
    const auto fits = [](char wanted, char found) { return wanted == '0' ? isPdfDigit(found) : found == wanted; };
    if (pdf.size() < Version.size() || !std::equal(Version.begin(), Version.end(), pdf.begin(), fits))
        throw UnreadablePdf("something else than the version at the beginning");

    const auto isLineEnd = [](char character) { return character == '\r' || character == '\n'; };
    const QByteArrayView line(pdf.begin(), std::ranges::find_if(pdf, isLineEnd));
    // What begins there can end later, for example "8", "0 obj".
    PdfScanner next = structure.scannerAt(line.size());
    const auto isWithin = [&next] {
        next.skipSpaceAndComments();
        return next.accept("obj");
    };
    if (line.contains("obj") || isWithin() || (next.readWord(), isWithin()))
        throw UnreadablePdf("an object on the first line");
}

/// Files for the web begin with an index for the first page. Programs go by it
/// as long as the file has the size that is said there, and later by the end of
/// the file. Both have to lead to the same document.
void checkBeginning(const PdfStructure &structure, qsizetype size, const std::vector<PdfReference> &pages)
{
    PdfScanner beginning = structure.scannerAt(0);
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

std::optional<std::string> findAmbiguity(const QByteArray &pdf, const QByteArray &password)
{
    try {
        const PdfStructure structure(pdf, password);
        checkFirstLine(structure, pdf);
        structure.checkPlaces();
        const PdfValue &root = structure.trailer()["Root"];
        if (root.kind != Kind::Reference)
            throw UnreadablePdf("a catalog that is no object of its own");
        const PdfValue catalog = structure.checkedObject(root.reference);
        if (catalog.kind != Kind::Dictionary)
            throw UnreadablePdf("no catalog");
        PartsCheck parts(structure, catalog);
        for (const char *key : {"Pages", "AcroForm", "OCProperties"})
            parts.checkFrom(catalog[key]);
        if (parts.hasLayers()) {
            for (const char *key : {"OpenAction", "AA", "Names", "Outlines"})
                parts.checkFrom(catalog[key]);
        }
        parts.checkActions({catalog["OpenAction"], catalog["AA"], catalog["Names"], catalog["Outlines"]});
        const PagesCheck tree(structure, catalog["Pages"]);
        checkBeginning(structure, pdf.size(), tree.pages());
        return {};
    } catch (const UnreadablePdf &problem) {
        return problem.what();
    }
}

} // namespace vtoken::sign
