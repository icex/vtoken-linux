// SPDX-License-Identifier: GPL-3.0-or-later
#include "pdf.h"

#include "logging.h"

#include <QBuffer>
#include <QImage>

#include <algorithm>
#include <cmath>
#include <stdexcept>

#include <nss.h>
#include <poppler-form.h>
#include <prerror.h>
#include <secport.h>

namespace vtoken::sign {

namespace {

using Poppler::FormFieldSignature;
using Poppler::SignatureValidationInfo;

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

Signature readSignature(const FormFieldSignature &field)
{
    // Only the cryptography: checking the certificate would contact servers on
    // the Internet, and tell them what the user is reading.
    const auto info = field.validateAsync(FormFieldSignature::ValidateWithoutOCSPRevocationCheck).first;
    return {
        .field = field.fullyQualifiedName(),
        .signer = info.signerName(),
        .signerCertificate = info.certificateInfo().certificateData(),
        .time = info.signingTime() > 0 ? QDateTime::fromSecsSinceEpoch(info.signingTime()) : QDateTime(),
        .reason = info.reason(),
        .location = info.location(),
        .status = toStatus(info.signatureStatus()),
        .coversWholeDocument = info.signsTotalDocument(),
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

QList<EmptyField> readEmptyFields(const Poppler::Page &page)
{
    QList<EmptyField> result;
    for (const auto &field : page.formFields()) {
        const auto *signature = dynamic_cast<const FormFieldSignature *>(field.get());
        if (signature && isEmpty(*signature))
            result.append(EmptyField{signature->fullyQualifiedName(), page.index(), signature->rect().normalized(),
                                     rotationOf(page)});
    }
    return result;
}

} // namespace

void initialisePoppler()
{
    Poppler::setDebugErrorFunction(
        [](const QString &message, const QVariant &) { qCDebug(libraryLog, "Poppler: %s", qPrintable(message)); }, {});

    // Otherwise Poppler would open the certificate store of the user's Firefox.
    if (NSS_NoDB_Init(nullptr) != SECSuccess)
        throw std::runtime_error(std::string("cannot initialise NSS: ") + PORT_ErrorToString(PORT_GetError()));
    if (!Poppler::setActiveCryptoSignBackend(Poppler::CryptoSignBackend::NSS))
        throw std::runtime_error("this Poppler cannot sign with NSS");
    // Poppler prepares itself when it first needs NSS, and that is not safe
    // while there are several threads.
    Poppler::getAvailableSigningCertificates();
}

std::unique_ptr<Poppler::Document> openPdf(const QByteArray &pdf, const QByteArray &password)
{
    // Either of the two passwords opens a document, and the user need not know
    // which one it is.
    auto document = Poppler::Document::loadFromData(pdf, password, password);
    if (!document || (!document->isLocked() && document->numPages() < 1))
        return nullptr;
    document->setRenderHint(Poppler::Document::Antialiasing);
    document->setRenderHint(Poppler::Document::TextAntialiasing);
    return document;
}

PdfContent readContent(const Poppler::Document &document)
{
    // Takes the place of a page that is too damaged to be read.
    constexpr QSizeF a4(595, 842);

    PdfContent content;
    const bool hasForm = document.formType() != Poppler::Document::NoForm;
    for (int index = 0; index < document.numPages(); ++index) {
        const std::unique_ptr<Poppler::Page> page = document.page(index);
        content.pages.append(page ? page->pageSizeF() : a4);
        if (page && hasForm)
            content.emptyFields.append(readEmptyFields(*page));
    }
    for (const auto &field : document.signatures()) {
        if (!isEmpty(*field))
            content.signatures.append(readSignature(*field));
    }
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
