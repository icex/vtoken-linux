// SPDX-License-Identifier: GPL-3.0-or-later
#include "documentstore.h"

#include "http.h"
#include "logging.h"

#include <algorithm>

namespace vtoken::sign {

namespace {

/// Where the document starts in the file, or a negative number if it does not
/// look like a PDF.
qsizetype startOfPdf(const QByteArray &file)
{
    constexpr qsizetype SearchedByPoppler = 1024;
    return file.first(std::min(file.size(), SearchedByPoppler)).indexOf("%PDF-");
}

/// What can matter for the signature, without anything of the content.
void log(const Document &document)
{
    if (!document.content) {
        qCInfo(signLog, "Document %d: %lld bytes, needs a password", document.id, qint64(document.pdf.size()));
        return;
    }
    const PdfContent &content = *document.content;
    const auto damagedPages = std::ranges::count_if(content.pages, &PageLayout::isDamaged);
    qCInfo(signLog,
           "Document %d: %lld bytes, %lld pages, %lld of them damaged, %lld signatures, %lld empty signature fields, "
           "%lld attached files%s%s%s",
           document.id, qint64(document.pdf.size()), qint64(content.pages.size()), qint64(damagedPages),
           qint64(content.signatures.size()), qint64(content.emptyFields.size()), qint64(content.attachments.size()),
           document.password.isEmpty() ? "" : ", opened with a password", content.isXfaForm ? ", XFA form" : "",
           content.obstacle == Obstacle::ChangesForbidden ? ", no changes allowed"
               : content.obstacle == Obstacle::Ambiguous  ? ", ambiguous"
                                                          : "");
}

} // namespace

DocumentStore::~DocumentStore()
{
    close();
}

DocumentPtr DocumentStore::current() const
{
    const std::lock_guard lock(m_mutex);
    return m_current;
}

DocumentPtr DocumentStore::open(const QByteArray &file, const QString &name, const QString &savingPath)
{
    return m_worker.post([&] {
        // Some servers send something in front of a document, empty lines for
        // example. Poppler puts up with it, but does not copy it when it signs.
        const qsizetype start = startOfPdf(file);
        const QByteArray pdf = file.sliced(std::max<qsizetype>(start, 0));
        auto poppler = openPdf(pdf, {});
        if (!poppler) {
            const HttpError reason = start < 0 ? errors::notAPdf : errors::damaged;
            qCInfo(signLog, "A file with %lld bytes cannot be opened: %s", qint64(file.size()), reason.code);
            throw reason;
        }
        auto document = std::make_shared<Document>(Document{++m_lastId, name, savingPath, pdf, {}, {}});
        if (!poppler->isLocked())
            document->content = readContent(*poppler, pdf, {});
        replace(document, std::move(poppler));
        return current();
    }).get();
}

DocumentPtr DocumentStore::unlock(const QString &password)
{
    return m_worker.post([&] {
        const DocumentPtr locked = current();
        if (!locked)
            throw errors::noDocument;
        // Documents up to PDF 1.7 have their passwords in an 8-bit encoding,
        // later ones in UTF-8.
        for (const QByteArray &encoded : {password.toUtf8(), password.toLatin1()}) {
            auto poppler = openPdf(locked->pdf, encoded);
            if (!poppler || poppler->isLocked())
                continue;
            auto document = std::make_shared<Document>(*locked);
            document->password = encoded;
            document->content = readContent(*poppler, document->pdf, encoded);
            replace(document, std::move(poppler));
            return current();
        }
        throw errors::wrongPassword;
    }).get();
}

void DocumentStore::close()
{
    m_worker.post([this] { replace(nullptr, nullptr); }).get();
}

QByteArray DocumentStore::renderPage(int documentId, int index, int width)
{
    return m_worker.post([&] {
        const DocumentPtr document = current();
        if (!document || !document->content)
            throw errors::noDocument;
        if (document->id != documentId)
            throw errors::otherDocument;
        if (index < 0 || index >= document->content->pages.size())
            throw errors::notFound;
        if (document->content->pages[index].isDamaged)
            throw errors::damagedPage;
        const QByteArray png = vtoken::sign::renderPage(*m_poppler, index, width);
        if (png.isEmpty())
            throw errors::internal;
        return png;
    }).get();
}

void DocumentStore::replace(const DocumentPtr &document, std::unique_ptr<Poppler::Document> poppler)
{
    if (document)
        log(*document);
    m_poppler = std::move(poppler);
    const std::lock_guard lock(m_mutex);
    m_current = document;
}

} // namespace vtoken::sign
