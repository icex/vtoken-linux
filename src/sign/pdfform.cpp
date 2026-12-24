// SPDX-License-Identifier: GPL-3.0-or-later
#include "pdfform.h"

#include "logging.h"
#include "pdfstructure.h"

#include <algorithm>
#include <set>
#include <vector>

namespace vtoken::sign {

namespace {

using Kind = PdfValue::Kind;

/// The bits of /SigFlags: the document has signatures, and may only be
/// appended to.
constexpr qint64 SignedAndAppendOnly = 3;

PdfValue readCatalog(const PdfStructure &pdf)
{
    const PdfValue catalog = pdf.resolve(pdf.trailer()["Root"]);
    if (catalog.kind != Kind::Dictionary)
        throw UnreadablePdf("no catalog");
    return catalog;
}

/// Whether this permission of a signature or a lock is "no changes".
bool isNoChanges(const PdfStructure &pdf, const PdfValue &dictionary)
{
    const PdfValue permission = pdf.resolve(dictionary["P"]);
    return permission.kind == Kind::Number && permission.toInteger() == 1;
}

bool forbidsChanges(const PdfStructure &pdf, const PdfValue &signature)
{
    const PdfValue references = pdf.resolve(signature["Reference"]);
    return std::ranges::any_of(references.items, [&pdf](const PdfValue &item) {
        const PdfValue reference = pdf.resolve(item);
        const PdfValue method = pdf.resolve(reference["TransformMethod"]);
        return (method.isName("DocMDP") || method.isName("FieldMDP"))
            && isNoChanges(pdf, pdf.resolve(reference["TransformParams"]));
    });
}

/// Whether the signature covers the file to its end.
bool isLast(const PdfStructure &pdf, const PdfValue &signature, qsizetype size)
{
    const std::vector<PdfValue> range = pdf.resolve(signature["ByteRange"]).items;
    return range.size() == 4 && quint64(range[2].toInteger()) + quint64(range[3].toInteger()) == quint64(size);
}

/// A field of the form, and what it inherits.
struct Node {
    PdfValue field;
    QString parentName;
    bool isSignature = false;
};

/// Returns the fields below this one.
std::vector<Node> examineField(const PdfStructure &pdf, const Node &node, qsizetype size, FormReport &report)
{
    const PdfValue field = pdf.resolve(node.field);
    const PdfValue type = pdf.resolve(field["FT"]);
    const bool isSignature = type.isNull() ? node.isSignature : type.isName("Sig");
    const PdfValue partialName = pdf.resolve(field["T"]);
    QString name = node.parentName;
    if (partialName.kind == Kind::String)
        name += (name.isEmpty() ? QString() : QStringLiteral(".")) + pdf.toString(partialName);

    if (isSignature) {
        if (report.signatureFields)
            report.signatureFields->insert(name);
        if (const PdfValue signature = pdf.resolve(field["V"]); !signature.isNull()) {
            report.listsLastSignature |= isLast(pdf, signature, size);
            report.forbidsChanges |= forbidsChanges(pdf, signature) || isNoChanges(pdf, pdf.resolve(field["Lock"]));
        }
    }
    std::vector<Node> below;
    for (const PdfValue &kid : pdf.resolve(field["Kids"]).items)
        below.push_back({kid, name, isSignature});
    return below;
}

void examineFields(const PdfStructure &pdf, const PdfValue &list, qsizetype size, FormReport &report)
{
    std::vector<Node> open;
    for (const PdfValue &field : pdf.resolve(list).items)
        open.push_back({field, {}});
    std::set<PdfReference> seen;
    int unreadable = 0;
    std::string reason;
    while (!open.empty()) {
        const Node node = open.back();
        open.pop_back();
        if (node.field.kind == Kind::Reference && !seen.insert(node.field.reference).second)
            continue;
        try {
            std::ranges::move(examineField(pdf, node, size, report), std::back_inserter(open));
        } catch (const UnreadablePdf &problem) {
            // The others still count.
            ++unreadable;
            reason = problem.what();
        }
    }
    if (unreadable > 0) {
        qCInfo(signLog, "%d of the document's fields cannot be examined, the last one because of %s", unreadable,
               reason.c_str());
        report.signatureFields.reset();
    }
}

/// The dictionary with another value for the key, which may be new.
QByteArray withEntry(const QByteArray &dictionaryText, const char *key, const QByteArray &value)
{
    PdfLimits limits;
    const PdfValue dictionary = PdfScanner(dictionaryText, 0, limits).readValue();
    QByteArray text = dictionaryText;
    const PdfValue &old = dictionary[key];
    if (old.text.isEmpty())
        return text.insert(text.size() - 2, QByteArray(" /") + key + ' ' + value + ' ');
    return text.replace(old.text.data() - dictionary.text.data(), old.text.size(), ' ' + value + ' ');
}

} // namespace

FormReport examineForm(const QByteArray &pdf, const QByteArray &password)
{
    FormReport report;
    try {
        const PdfStructure structure(pdf, password);
        const PdfValue catalog = readCatalog(structure);
        const PdfValue permissions = structure.resolve(catalog["Perms"]);
        report.forbidsChanges = forbidsChanges(structure, structure.resolve(permissions["DocMDP"]));
        report.signatureFields.emplace();
        examineFields(structure, structure.resolve(catalog["AcroForm"])["Fields"], pdf.size(), report);
    } catch (const UnreadablePdf &problem) {
        qCInfo(signLog, "The document's form cannot be examined: %s", problem.what());
        report.signatureFields.reset();
    }
    return report;
}

bool listsNewField(const QByteArray &pdf)
{
    std::set<PdfReference> signatures;
    std::set<PdfReference> listed;
    std::vector<std::pair<PdfReference, PdfReference>> values; // of the fields
    const auto examine = [&](const PdfStructure &revision, PdfReference id) {
        const PdfValue object = revision.object(id);
        if (isLast(revision, object, pdf.size()))
            signatures.insert(id);
        if (object["V"].kind == Kind::Reference)
            values.emplace_back(id, object["V"].reference);
        // The form is an object of its own, or a part of the catalog.
        const PdfValue &form = object["AcroForm"].isNull() ? object : object["AcroForm"];
        for (const PdfValue &field : form["Fields"].items)
            listed.insert(field.reference);
    };
    try {
        const PdfStructure revision(pdf, {}, PdfStructure::Extent::LastRevision);
        for (const PdfReference id : revision.unpackedObjects()) {
            try {
                examine(revision, id);
            } catch (const UnreadablePdf &) {
                // This is no part of the form. It can be a stream with the
                // picture of the signature, for example.
            }
        }
    } catch (const UnreadablePdf &problem) {
        qCWarning(signLog, "The new revision cannot be read: %s", problem.what());
    }
    return std::ranges::any_of(values, [&](const auto &field) {
        return listed.contains(field.first) && signatures.contains(field.second);
    });
}

QByteArray withFormForSigning(const QByteArray &pdf, const QByteArray &password, SignedField field)
{
    try {
        const PdfStructure structure(pdf, password);
        const PdfValue catalog = readCatalog(structure);
        const PdfValue form = structure.resolve(catalog["AcroForm"]);
        if (form.kind != Kind::Dictionary)
            return pdf; // Poppler makes a new one.

        QByteArray changed;
        if (field == SignedField::New) {
            // To a list that is an object of its own Poppler adds the new field
            // in vain: it changes a copy that is not written.
            const PdfValue list = structure.resolve(form["Fields"]);
            if (form["Fields"].kind == Kind::Reference && list.kind == Kind::Array)
                changed = withEntry(structure.decryptedText(form), "Fields", structure.decryptedText(list));
        } else {
            // Poppler changes these flags, too, but does not write the form if
            // that is all.
            const PdfValue flags = structure.resolve(form["SigFlags"]);
            const qint64 set = flags.isNull() ? 0 : flags.toInteger();
            if ((set & SignedAndAppendOnly) != SignedAndAppendOnly)
                changed = withEntry(structure.decryptedText(form), "SigFlags",
                                    QByteArray::number(set | SignedAndAppendOnly));
        }
        if (changed.isEmpty())
            return pdf;

        const PdfValue &place = catalog["AcroForm"];
        const QByteArray result = place.kind == Kind::Reference
            ? structure.withObject(place.reference, changed)
            : structure.withObject(structure.trailer()["Root"].reference,
                                   withEntry(structure.decryptedText(catalog), "AcroForm", changed));
        const PdfStructure check(result, password);
        if (check.decryptedText(check.resolve(readCatalog(check)["AcroForm"])) != changed)
            throw UnreadablePdf("the changed form cannot be read back");
        return result;
    } catch (const UnreadablePdf &problem) {
        qCInfo(signLog, "The document's form is left as it is: %s", problem.what());
        return pdf;
    }
}

} // namespace vtoken::sign
