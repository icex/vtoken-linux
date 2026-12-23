// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "accessguard.h"
#include "documentstore.h"
#include "http.h"
#include "lifetime.h"
#include "signingdesk.h"

#include <mutex>
#include <optional>

namespace vtoken::sign {

/// A file from the command line that could not be opened. The page has to say
/// so, because nobody reads what a program started from the desktop prints.
struct FileProblem {
    QString name;
    const char *code;
};

/// The HTTP API of docs/design.md, and the files of the page.
class Api : public HttpHandler
{
public:
    Api(AccessGuard &guard, DocumentStore &store, SigningDesk &desk, Lifetime &lifetime,
        const std::optional<FileProblem> &fileProblem);

    qsizetype bodyLimit(const HttpRequest &request) override;
    HttpResponse respond(const HttpRequest &request) override;

private:
    struct Route;
    static const Route routes[];
    static const Route &findRoute(const HttpRequest &request);

    HttpResponse openSession(const HttpRequest &request);
    HttpResponse getState(const HttpRequest &request);
    HttpResponse putDocument(const HttpRequest &request);
    HttpResponse unlockDocument(const HttpRequest &request);
    HttpResponse closeDocument(const HttpRequest &request);
    HttpResponse getPage(const HttpRequest &request);
    HttpResponse startSigning(const HttpRequest &request);
    HttpResponse getSigning(const HttpRequest &request);
    HttpResponse cancelSigning(const HttpRequest &request);
    HttpResponse getResult(const HttpRequest &request);
    HttpResponse saveResult(const HttpRequest &request);
    HttpResponse putPrefs(const HttpRequest &request);
    HttpResponse controlApp(const HttpRequest &request);
    HttpResponse sayGoodbye(const HttpRequest &request);

    void refuseWhileSigning() const;

    AccessGuard &m_guard;
    DocumentStore &m_store;
    SigningDesk &m_desk;
    Lifetime &m_lifetime;

    /// Held by whatever replaces the document, uses it for a signature, or
    /// saves the result, so that these cannot get in each other's way when the
    /// page is open twice. Never held while waiting for the user.
    std::mutex m_mutex;
    std::optional<FileProblem> m_fileProblem;
};

} // namespace vtoken::sign
