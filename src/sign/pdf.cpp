// SPDX-License-Identifier: GPL-3.0-or-later
#include "pdf.h"

#include "ambiguity.h"
#include "certificatename.h"
#include "displaytext.h"
#include "logging.h"
#include "looks.h"
#include "paths.h"
#include "pdfform.h"

#include <QBuffer>
#include <QFileInfo>
#include <QHash>
#include <QImage>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <stdexcept>

#include <nss.h>
#include <poppler-annotation.h>
#include <poppler-form.h>
#include <poppler-global.h>
#include <prerror.h>
#include <secport.h>

namespace vtoken::sign {

namespace {

using Poppler::FormFieldSignature;
using Poppler::SignatureValidationInfo;

thread_local const PopplerListener::Function *currentListener = nullptr;

bool isEmpty(const FormFieldSignature &field)
{
    return field.signatureType() == FormFieldSignature::UnsignedSignature;
}

Signature::Status toStatus(SignatureValidationInfo::SignatureStatus status)
{
    switch (status) {
    case SignatureValidationInfo::SignatureValid:
        return Signature::Status::Valid;
    case SignatureValidationInfo::SignatureInvalid:
    case SignatureValidationInfo::SignatureDigestMismatch:
    case SignatureValidationInfo::SignatureDecodingError:
        return Signature::Status::Invalid;
    case SignatureValidationInfo::SignatureGenericError:
    case SignatureValidationInfo::SignatureNotFound:
    case SignatureValidationInfo::SignatureNotVerified:
        break;
    }
    return Signature::Status::Unknown;
}

/// Like SignatureValidationInfo::signsTotalDocument(), for a document that had
/// this size before openPdf() could add to it.
bool coversAll(const SignatureValidationInfo &info, qsizetype size)
{
    const QList<qint64> range = info.signedRangeBounds();
    return range.size() == 4 && range[0] == 0 && std::ranges::is_sorted(range) && range[3] == size
        && !info.signature().isEmpty();
}

Signature readSignature(const FormFieldSignature &field, qsizetype size)
{
    // Only the cryptography: checking the certificate would contact servers on
    // the Internet, and tell them what the user is reading.
    const auto info = field.validateAsync(FormFieldSignature::ValidateWithoutOCSPRevocationCheck).first;
    return {
        .field = field.fullyQualifiedName(),
        .signer = withoutEscapes(info.signerName()),
        .signerCertificate = info.certificateInfo().certificateData(),
        .time = info.signingTime() > 0 ? QDateTime::fromSecsSinceEpoch(info.signingTime()) : QDateTime(),
        .reason = info.reason(),
        .location = info.location(),
        .status = toStatus(info.signatureStatus()),
        .coversWholeDocument = coversAll(info, size),
    };
}

/// Clockwise, in degrees.
int rotationOf(const Poppler::Page &page)
{
    switch (page.orientation()) {
    case Poppler::Page::Portrait:
        break;
    case Poppler::Page::Landscape:
        return 90;
    case Poppler::Page::UpsideDown:
        return 180;
    case Poppler::Page::Seascape:
        return 270;
    }
    return 0;
}

/// The empty signature fields on the pages, but none that shares its name with
/// another signature field: a request only says the name.
QList<EmptyField> readEmptyFields(const Poppler::Document &document)
{
    QList<EmptyField> result;
    QHash<QString, int> onPages;
    for (int index = 0; index < document.numPages(); ++index) {
        const std::unique_ptr<Poppler::Page> page = document.page(index);
        if (!page)
            continue;
        for (const auto &field : page->formFields()) {
            const auto *signature = dynamic_cast<const FormFieldSignature *>(field.get());
            if (!signature)
                continue;
            const QString name = signature->fullyQualifiedName();
            ++onPages[name];
            if (isEmpty(*signature))
                result.append(EmptyField{name, index, signature->rect().normalized(), rotationOf(*page)});
        }
    }
    QHash<QString, int> inForm;
    for (const auto &signature : document.signatures())
        ++inForm[signature->fullyQualifiedName()];
    result.removeIf([&](const EmptyField &field) { return onPages[field.name] != 1 || inForm[field.name] != 1; });
    return result;
}

/// Of a document that is not locked.
bool hasReadablePage(const Poppler::Document &document)
{
    for (int index = 0; index < document.numPages(); ++index) {
        if (document.page(index))
            return true;
    }
    return false;
}

/// Files can also be on a page, where the page image only shows an icon, if anything.
void addPinnedFiles(const Poppler::Page &page, QStringList &names)
{
    for (const auto &annotation : page.annotations({Poppler::Annotation::AFileAttachment})) {
        const auto *pin = static_cast<const Poppler::FileAttachmentAnnotation *>(annotation.get());
        const QString name = displayText(pin->embeddedFile() ? pin->embeddedFile()->name() : QString());
        if (!names.contains(name)) // it can be in the document's list as well
            names.append(name);
    }
}

} // namespace

void initialisePoppler()
{
    Poppler::setDebugErrorFunction(
        [](const QString &message, const QVariant &) {
            qCDebug(libraryLog, "Poppler: %s", qPrintable(message));
            if (currentListener)
                (*currentListener)(message);
        },
        {});

    // Without these tables it leaves out much Chinese, Japanese and Korean text. Our packages
    // bring them along; other installations have them where their Poppler looks by itself.
    const QString tables = paths::prefix() + QStringLiteral("/" VTOKEN_REL_DATADIR "/poppler");
    if (QFileInfo::exists(tables) && !poppler::set_data_dir(QFile::encodeName(tables).toStdString()))
        throw std::runtime_error("cannot tell Poppler where its tables are");

    // Otherwise Poppler would open the certificate store of the user's Firefox.
    if (NSS_NoDB_Init(nullptr) != SECSuccess)
        throw std::runtime_error(std::string("cannot initialise NSS: ") + PORT_ErrorToString(PORT_GetError()));
    if (!Poppler::setActiveCryptoSignBackend(Poppler::CryptoSignBackend::NSS))
        throw std::runtime_error("this Poppler cannot sign with NSS");
    // Poppler prepares itself when it first needs NSS, and that is not safe
    // while there are several threads.
    Poppler::getAvailableSigningCertificates();
}

PopplerListener::PopplerListener(const Function &function) : m_function(function)
{
    currentListener = &m_function;
}

PopplerListener::~PopplerListener()
{
    currentListener = nullptr;
}

std::unique_ptr<Poppler::Document> openPdf(const QByteArray &pdf, const QByteArray &password)
{
    // Either of the two passwords opens a document, and the user need not know
    // which one it is.
    auto document = Poppler::Document::loadFromData(pdf, password, password);
    if (document && document->isLinearized())
        document = Poppler::Document::loadFromData(pdf + '\n', password, password);
    if (!document || (!document->isLocked() && !hasReadablePage(*document)))
        return nullptr;
    document->setRenderHint(Poppler::Document::Antialiasing);
    document->setRenderHint(Poppler::Document::TextAntialiasing);
    return document;
}

QList<Signature> readSignatures(const QByteArray &pdf, const QByteArray &password)
{
    QList<Signature> signatures;
    const auto document = openPdf(pdf, password);
    if (!document || document->isLocked())
        return signatures;
    for (const auto &field : document->signatures()) {
        if (!isEmpty(*field))
            signatures.append(readSignature(*field, pdf.size()));
    }
    return signatures;
}

PdfContent readContent(const Poppler::Document &document, const QByteArray &pdf, const QByteArray &password)
{
    constexpr QSizeF a4(595, 842);
    constexpr auto LongestLook = std::chrono::seconds(10);

    PdfContent content;
    for (const Poppler::EmbeddedFile *file : document.embeddedFiles())
        content.attachments.append(displayText(file->name()));
    const auto form = document.formType();
    content.isXfaForm = form == Poppler::Document::XfaForm;
    for (int index = 0; index < document.numPages(); ++index) {
        const std::unique_ptr<Poppler::Page> page = document.page(index);
        content.pages.append(page ? PageLayout{page->pageSizeF()} : PageLayout{a4, true});
        if (page)
            addPinnedFiles(*page, content.attachments);
    }
    if (const std::optional<std::string> reason = findAmbiguity(pdf, password)) {
        qCInfo(signLog, "Other programs could read the document in another way: %s", reason->c_str());
        content.obstacle = Obstacle::Ambiguous;
    } else if (document.xrefWasReconstructed() || std::ranges::any_of(content.pages, &PageLayout::isDamaged)) {
        qCInfo(signLog, "Poppler had to repair the document");
        content.obstacle = Obstacle::Ambiguous;
    }
    if (form == Poppler::Document::NoForm)
        return content;

    content.signatures = readSignatures(pdf, password);
    const FormReport report = examineForm(pdf, password);
    if (report.forbidsChanges)
        content.obstacle = Obstacle::ChangesForbidden;
    if (content.obstacle != Obstacle::None)
        return content;

    content.emptyFields = readEmptyFields(document);
    // Nobody would find a signature in a field that the form does not list.
    if (report.signatureFields)
        content.emptyFields.removeIf(
            [&](const EmptyField &field) { return !report.signatureFields->contains(field.name); });
    content.emptyFields = blankFields(pdf, password, content.emptyFields, LongestLook);
    // Poppler writes along the paper, even if the page is turned. signPdf()
    // prevents that with a change that could invalidate other signatures.
    if (content.signatures.isEmpty()) {
        for (EmptyField &field : content.emptyFields)
            field.rotation = 0;
    }
    return content;
}

QByteArray renderPage(const Poppler::Document &document, int index, int width)
{
    constexpr double MostPixels = 40e6;
    constexpr double PointsPerInch = 72;

    const std::unique_ptr<Poppler::Page> page = document.page(index);
    const QSizeF size = page ? page->pageSizeF() : QSizeF();
    if (size.isEmpty())
        return {};

    // A page may be a thousand times as high as it is wide.
    const double scale = std::min(width / size.width(), std::sqrt(MostPixels / (size.width() * size.height())));
    const QSize pixels = (size * scale).toSize().expandedTo({1, 1});
    const QImage image = page->renderToImage(PointsPerInch * scale, PointsPerInch * scale, 0, 0, pixels.width(),
                                             pixels.height());
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    if (image.isNull() || !image.save(&buffer, "PNG"))
        return {};
    return png;
}

} // namespace vtoken::sign
