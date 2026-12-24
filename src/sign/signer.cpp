// SPDX-License-Identifier: GPL-3.0-or-later
#include "signer.h"

#include "ambiguity.h"
#include "app.h"
#include "logging.h"
#include "looks.h"
#include "pdfform.h"

#include <QColor>
#include <QCryptographicHash>
#include <QFile>
#include <QSet>

#include <algorithm>
#include <sys/mman.h>
#include <unistd.h>

#include <poppler-annotation.h>
#include <poppler-converter.h>
#include <poppler-form.h>
#include <prerror.h>
#include <secerr.h>
#include <secport.h>

namespace vtoken::sign {

namespace {

using Poppler::FormFieldSignature;
using Poppler::PDFConverter;

/// To draw all pages. Real documents with hundreds of them take a few seconds.
constexpr auto LongestLook = std::chrono::minutes(1);
/// The same after signing. The computer may be busier by then, and the
/// signature would be lost.
constexpr auto LongestSecondLook = std::chrono::minutes(5);

/// A file in memory. The signed document never touches a disk before the user
/// saves it, and nothing is left behind however this process ends.
class MemoryFile
{
public:
    MemoryFile() : m_file(memfd_create("signed-pdf", MFD_CLOEXEC)) {}
    ~MemoryFile()
    {
        if (m_file >= 0)
            close(m_file);
    }
    MemoryFile(const MemoryFile &) = delete;
    MemoryFile &operator=(const MemoryFile &) = delete;

    /// Works in this process only.
    QString path() const { return QStringLiteral("/proc/self/fd/%1").arg(m_file); }

    QByteArray content() const
    {
        QFile file(path());
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }

private:
    const int m_file;
};

/// "Signature1" or the next one that no form field of the document uses.
QString newFieldName(const Poppler::Document &document)
{
    QSet<QString> used;
    if (document.formType() != Poppler::Document::NoForm) {
        for (int index = 0; index < document.numPages(); ++index) {
            const std::unique_ptr<Poppler::Page> page = document.page(index);
            if (!page)
                continue;
            for (const auto &field : page->formFields())
                used.insert(field->fullyQualifiedName());
        }
    }
    for (const auto &field : document.signatures())
        used.insert(field->fullyQualifiedName());

    for (int number = 1;; ++number) {
        const QString name = QStringLiteral("Signature%1").arg(number);
        if (!used.contains(name))
            return name;
    }
}

void describe(const SigningJob &job, PDFConverter::NewSignatureData &data)
{
    data.setCertNickname(job.certificate.nickname);
    data.setRequestedSignatureType(job.format == SignatureFormat::Pades
                                       ? Poppler::SMimeSignatureType::ETSI_CAdES_B
                                       : Poppler::SMimeSignatureType::adbe_pkcs7_detached);
    data.setReason(job.reason);
    data.setLocation(job.location);
    data.setDocumentOwnerPassword(job.document->password);
    data.setDocumentUserPassword(job.document->password);
    data.setBackgroundColor(QColor());
    if (job.appearance) {
        // The preview on the page is laid out for a border of this width.
        data.setBorderWidth(1);
        data.setBorderColor(QColor(0x7f, 0x8c, 0x8d));
        data.setFontColor(Qt::black);
        data.setPage(job.appearance->page);
        data.setBoundingRectangle(job.appearance->rect);
        data.setSignatureText(job.appearance->text);
        data.setFontSize(job.appearance->fontSize);
    } else {
        data.setBorderWidth(0);
        data.setBorderColor(QColor());
        // Even a signature that cannot be seen belongs to a page.
        data.setPage(0);
        data.setBoundingRectangle(QRectF());
        // Poppler insists on a text, even if there is no room for it.
        data.setSignatureText(QStringLiteral(" "));
    }
}

/// What Poppler says about a signature that it could not make.
struct PopplerFailure {
    enum Kind { KeyMissing, WriteFailed, Other } kind;
    int code;
    QString details;
};

/// Works for PDFConverter and FormFieldSignature, which report the same
/// results in different types.
template <typename Signer>
std::optional<PopplerFailure> failureOf(const Signer &signer, typename Signer::SigningResult result)
{
    if (result == Signer::SigningSuccess)
        return {};
    const auto kind = result == Signer::KeyMissing ? PopplerFailure::KeyMissing
        : result == Signer::WriteFailed            ? PopplerFailure::WriteFailed
                                                   : PopplerFailure::Other;
    return PopplerFailure{kind, int(result), signer.lastSigningErrorDetails().data.toString()};
}

std::optional<PopplerFailure> signNewField(const Poppler::Document &document,
                                           const PDFConverter::NewSignatureData &data, const QString &output)
{
    if (!document.page(data.page()))
        return PopplerFailure{PopplerFailure::Other, 0, QStringLiteral("no such page")};
    const std::unique_ptr<PDFConverter> converter = document.pdfConverter();
    converter->setOutputFileName(output);
    converter->sign(data);
    return failureOf(*converter, converter->lastSigningResult());
}

bool isSamePlace(const QRectF &one, const QRectF &other)
{
    const QPointF distances[] = {one.topLeft() - other.topLeft(), one.bottomRight() - other.bottomRight()};
    return std::ranges::all_of(distances, [](const QPointF &distance) { return distance.manhattanLength() < 1e-6; });
}

/// Poppler writes along the paper, so on a page that is turned the text would
/// lie on its side. This makes the field stand still when its page is turned,
/// as Poppler does with new ones. Its rectangle changes with that, but not the
/// place where it is displayed.
void keepUpright(const Poppler::Document &document, const EmptyField &field)
{
    const std::unique_ptr<Poppler::Page> page = document.page(field.page);
    if (!page || page->orientation() == Poppler::Page::Portrait)
        return;
    for (const auto &widget : page->annotations({Poppler::Annotation::AWidget})) {
        if (isSamePlace(widget->boundary(), field.rect)) {
            widget->setFlags(widget->flags() | Poppler::Annotation::FixedRotation);
            widget->setBoundary(field.rect);
        }
    }
}

std::optional<PopplerFailure> signExistingField(const Poppler::Document &document, const EmptyField &wanted,
                                                const PDFConverter::NewSignatureData &data, const QString &output)
{
    if (wanted.rotation == 0)
        keepUpright(document, wanted);
    for (const auto &field : document.signatures()) {
        if (field->fullyQualifiedName() == wanted.name)
            return failureOf(*field, field->sign(output, data));
    }
    return PopplerFailure{PopplerFailure::Other, 0, QStringLiteral("no such field")};
}

/// Poppler does not notice when it cannot write everything, for want of memory
/// for example. It then fails for a reason that says nothing about it, or not
/// at all. If it failed before it came to writing, there is nothing in the file.
bool isCutShort(const QByteArray &written, const QByteArray &original)
{
    return !written.isEmpty() && (written.size() <= original.size() || !written.endsWith("%%EOF\r\n"));
}

/// NSS only finds that the certificate is not there. The app knows more.
SigningProblem whyCertificateIsGone()
{
    switch (askApp()) {
    case AppState::NotRunning:
        return SigningProblem::NotRunning;
    case AppState::SignedOut:
        return SigningProblem::SignInRequired;
    case AppState::Ready:
        break;
    }
    return SigningProblem::CertificateGone;
}

SigningProblem explain(const PopplerFailure &failure, int nssError)
{
    if (failure.kind == PopplerFailure::WriteFailed)
        return SigningProblem::WriteFailed;
    if (failure.kind == PopplerFailure::KeyMissing)
        return whyCertificateIsGone();

    // What NSS makes of the module's answers.
    switch (nssError) {
    case SEC_ERROR_NO_TOKEN:
    case SEC_ERROR_INVALID_KEY:
        return whyCertificateIsGone();
    case SEC_ERROR_TOKEN_NOT_LOGGED_IN:
        return SigningProblem::SignInRequired;
    case SEC_ERROR_LIBRARY_FAILURE: // CKR_FUNCTION_CANCELED
        return SigningProblem::Cancelled;
    case SEC_ERROR_PKCS11_FUNCTION_FAILED:
    case SEC_ERROR_UNKNOWN_PKCS11_ERROR: // CKR_TOKEN_RESOURCE_EXCEEDED: too many requests are waiting
        return SigningProblem::Refused;
    default:
        return SigningProblem::Internal;
    }
}

bool isSignedBy(const Signature &signature, const Certificate &certificate)
{
    return QCryptographicHash::hash(signature.signerCertificate, QCryptographicHash::Sha256) == certificate.id;
}

/// The signature in `pdf`, provided that everything is as it should be.
std::optional<Signature> checkedSignature(const QByteArray &pdf, const QString &field, const SigningJob &job)
{
    if (!pdf.startsWith(job.document->pdf))
        return {};
    const QList<Signature> signatures = readSignatures(pdf, job.document->password);
    const auto made = std::ranges::find(signatures, field, &Signature::field);
    if (made == signatures.end() || signatures.size() != job.document->content->signatures.size() + 1
        || made->status != Signature::Status::Valid || !made->coversWholeDocument
        || !isSignedBy(*made, job.certificate))
        return {};
    return *made;
}

/// Whether programs that go by the form find the signature. Poppler finds it in
/// other ways, too.
bool isListedInForm(const QByteArray &pdf, const SigningJob &job)
{
    const FormReport report = examineForm(pdf, job.document->password);
    if (report.listsLastSignature || report.signatureFields)
        return report.listsLastSignature;
    // The document is damaged. Then this is at least known of fields that are
    // new.
    return job.field || listsNewField(pdf);
}

/// Where the signature can be seen. Somebody may have prepared a field with a
/// picture, which is gone afterwards even if the signature is invisible.
std::optional<SignaturePlace> placeOfSignature(const SigningJob &job, const QString &field)
{
    if (job.field)
        return SignaturePlace{job.field->page, job.field->rect, field};
    if (job.appearance)
        return SignaturePlace{job.appearance->page, job.appearance->rect, field};
    return {};
}

/// Whether nothing has changed but the signature. `before` is how the original
/// looked before signing.
bool looksAsBefore(const QByteArray &pdf, const QByteArray &original, const QByteArray &password,
                   const std::optional<SignaturePlace> &signature, const Looks &before, const std::stop_token &stop)
{
    if (const std::optional<std::string> reason = findAmbiguity(pdf, password)) {
        qCWarning(signLog, "Other programs could read the signed document in another way: %s", reason->c_str());
        return false;
    }
    const auto look = [&](const QByteArray &version) {
        return drawPages(version, password, signature, LongestSecondLook, stop);
    };
    const std::optional<Looks> after = look(pdf);
    if (after && after->pages == before.pages)
        return true;
    // Poppler remembers what it has chosen instead of missing fonts, and the
    // text of the signature adds to that. So the document itself may look
    // different from now on.
    const std::optional<Looks> now = after ? look(original) : std::nullopt;
    if (!now) {
        qCWarning(signLog, "The pages of the signed document could not be drawn in time");
        return false;
    }
    if (now->pages != after->pages) {
        const auto difference = std::ranges::mismatch(now->pages, after->pages);
        qCWarning(signLog, "Page %lld of the signed document looks different",
                  difference.in1 - now->pages.begin() + 1);
        return false;
    }
    return true;
}

} // namespace

std::variant<SignedPdf, SigningFailure> signPdf(const SigningJob &job, const std::stop_token &stop)
{
    qCInfo(signLog, "Signing document %d: %s, %s", job.document->id,
           job.field            ? "in an existing field"
               : job.appearance ? "in a new field"
                                : "invisibly",
           job.format == SignatureFormat::Pades ? "PAdES" : "PKCS #7");
    const QByteArray original = withFormForSigning(job.document->pdf, job.document->password,
                                                   job.field ? SignedField::Existing : SignedField::New);
    const auto document = openPdf(original, job.document->password);
    if (!document || document->isLocked()) {
        qCWarning(signLog, "The document can no longer be opened");
        return SigningProblem::Internal;
    }
    const QString fieldName = job.field ? job.field->name : newFieldName(*document);

    const std::optional<SignaturePlace> place = placeOfSignature(job, fieldName);
    const std::optional<Looks> before =
        drawPages(job.document->pdf, job.document->password, place, LongestLook, stop);
    if (stop.stop_requested())
        return SigningProblem::Cancelled;
    if (!before) {
        qCWarning(signLog, "The pages of the document could not be drawn in time");
        return SigningProblem::Altered;
    }
    if (before->incompletePage)
        return SigningFailure{SigningProblem::Incomplete, before->incompletePage};

    const MemoryFile output;
    PDFConverter::NewSignatureData data;
    describe(job, data);
    data.setFieldPartialName(fieldName);

    PORT_SetError(0);
    const std::optional<PopplerFailure> failure = job.field
        ? signExistingField(*document, *job.field, data, output.path())
        : signNewField(*document, data, output.path());
    const int nssError = PORT_GetError();
    if (failure) {
        qCWarning(signLog, "Signing failed: Poppler's result %d, %s; NSS error %s", failure->code,
                  qPrintable(failure->details), PR_ErrorToName(nssError));
    }

    const QByteArray pdf = output.content();
    if (isCutShort(pdf, original)) {
        qCWarning(signLog, "The signed document could not be written completely");
        return SigningProblem::WriteFailed;
    }
    if (failure)
        return explain(*failure, nssError);

    const std::optional<Signature> signature = checkedSignature(pdf, fieldName, job);
    if (!signature) {
        qCWarning(signLog, "The signed document is not as it should be; it is discarded");
        return SigningProblem::Internal;
    }
    if (!isListedInForm(pdf, job)) {
        qCWarning(signLog, "The document's form does not list the signature; the signed document is discarded");
        return SigningProblem::UnsupportedForm;
    }
    if (!looksAsBefore(pdf, job.document->pdf, job.document->password, place, *before, stop))
        return stop.stop_requested() ? SigningProblem::Cancelled : SigningProblem::Altered;
    qCInfo(signLog, "Signed: %lld bytes", qint64(pdf.size()));
    return SignedPdf{pdf, *signature};
}

} // namespace vtoken::sign
