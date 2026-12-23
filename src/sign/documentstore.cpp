// SPDX-License-Identifier: GPL-3.0-or-later
#include "documentstore.h"

#include "http.h"

#include <algorithm>

namespace vtoken::sign {

namespace {

/// Leaves out what some servers send in front of a document, empty lines for
/// example. Poppler puts up with it, but does not copy it when it signs.
QByteArray withoutPreamble(const QByteArray &pdf)
{
    constexpr qsizetype SearchedByPoppler = 1024;
    const qsizetype start = pdf.first(std::min(pdf.size(), SearchedByPoppler)).indexOf("%PDF-");
    return start > 0 ? pdf.sliced(start) : pdf;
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
        const QByteArray pdf = withoutPreamble(file);
        auto poppler = openPdf(pdf, {});
        if (!poppler)
            throw errors::notAPdf;
        auto document = std::make_shared<Document>(Document{++m_lastId, name, savingPath, pdf, {}, {}});
        if (!poppler->isLocked())
            document->content = readContent(*poppler);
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
            document->content = readContent(*poppler);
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
        const QByteArray png = vtoken::sign::renderPage(*m_poppler, index, width);
        if (png.isEmpty())
            throw errors::internal;
        return png;
    }).get();
}

void DocumentStore::replace(const DocumentPtr &document, std::unique_ptr<Poppler::Document> poppler)
{
    m_poppler = std::move(poppler);
    const std::lock_guard lock(m_mutex);
    m_current = document;
}

} // namespace vtoken::sign
