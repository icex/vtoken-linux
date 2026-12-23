// SPDX-License-Identifier: GPL-3.0-or-later
#include "api.h"

#include "app.h"
#include "filenames.h"
#include "json.h"
#include "settings.h"
#include "vtoken_config.h"
#include "webfiles.h"

#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>

#include <algorithm>

namespace vtoken::sign {

using namespace Qt::StringLiterals;

namespace {

constexpr qsizetype NoBody = 0;
constexpr qsizetype PrefsBody = 16 * 1024;
constexpr qsizetype JsonBody = 64 * 1024;

const HttpResponse Accepted{202, {}, {}, {}};
const HttpResponse NoContent{204, {}, {}, {}};

HttpResponse jsonResponse(const QJsonObject &object)
{
    return {200, "application/json", QJsonDocument(object).toJson(QJsonDocument::Compact), {}};
}

int readInteger(QStringView text, int least, int most)
{
    bool valid = false;
    const int number = text.toInt(&valid);
    if (!valid || number < least || number > most)
        throw errors::badRequest;
    return number;
}

} // namespace

struct Api::Route {
    const char *method;
    QLatin1StringView path; ///< if it ends with a slash, something follows
    qsizetype bodyLimit;
    HttpResponse (Api::*respond)(const HttpRequest &);
};

const Api::Route Api::routes[] = {
    {"POST", "/api/session"_L1, JsonBody, &Api::openSession},
    {"GET", "/api/state"_L1, NoBody, &Api::getState},
    {"PUT", "/api/document"_L1, LargestPdf, &Api::putDocument},
    {"DELETE", "/api/document"_L1, NoBody, &Api::closeDocument},
    {"POST", "/api/document/password"_L1, JsonBody, &Api::unlockDocument},
    {"GET", "/api/pages/"_L1, NoBody, &Api::getPage},
    {"POST", "/api/sign"_L1, JsonBody, &Api::startSigning},
    {"GET", "/api/sign"_L1, NoBody, &Api::getSigning},
    {"DELETE", "/api/sign"_L1, NoBody, &Api::cancelSigning},
    {"GET", "/api/result"_L1, NoBody, &Api::getResult},
    {"POST", "/api/result/save"_L1, NoBody, &Api::saveResult},
    {"PUT", "/api/prefs"_L1, PrefsBody, &Api::putPrefs},
    {"POST", "/api/app"_L1, JsonBody, &Api::controlApp},
    {"POST", "/api/bye"_L1, NoBody, &Api::sayGoodbye},
};

Api::Api(AccessGuard &guard, DocumentStore &store, SigningDesk &desk, Lifetime &lifetime,
         const std::optional<FileProblem> &fileProblem)
    : m_guard(guard), m_store(store), m_desk(desk), m_lifetime(lifetime), m_fileProblem(fileProblem)
{
}

const Api::Route &Api::findRoute(const HttpRequest &request)
{
    bool known = false;
    for (const Route &route : routes) {
        const bool matches =
            route.path.endsWith('/'_L1) ? request.path.startsWith(route.path) : request.path == route.path;
        if (matches && request.method == route.method)
            return route;
        known |= matches;
    }
    throw known ? errors::wrongMethod : errors::notFound;
}

qsizetype Api::bodyLimit(const HttpRequest &request)
{
    if (request.path.startsWith("/api/"_L1))
        return findRoute(request).bodyLimit;
    if (request.method != "GET")
        throw errors::wrongMethod;
    return NoBody;
}

HttpResponse Api::respond(const HttpRequest &request)
{
    m_lifetime.requestReceived(Lifetime::Clock::now());
    if (request.path.startsWith("/api/"_L1))
        return (this->*findRoute(request).respond)(request);

    const HttpResponse file = webFile(request.path);
    if (request.path == "/"_L1)
        m_lifetime.pageOpened(Lifetime::Clock::now());
    return file;
}

HttpResponse Api::openSession(const HttpRequest &request)
{
    const QByteArray key = m_guard.openSession(parseObject(request.body)[u"code"].toString().toLatin1());
    return jsonResponse({{u"key"_s, QString::fromLatin1(key)}});
}

HttpResponse Api::getState(const HttpRequest &)
{
    const AppState app = askApp();
    QJsonArray certificates;
    if (app == AppState::Ready) {
        for (const Certificate &certificate : m_desk.certificates())
            certificates.append(toJson(certificate));
    }
    // It can take NSS a second to notice a new token.
    const auto token = app == AppState::NotRunning ? u"not-running"_s
        : certificates.isEmpty()                   ? u"signed-out"_s
                                                   : u"ready"_s;

    QJsonValue fileProblem;
    {
        const std::lock_guard lock(m_mutex);
        if (m_fileProblem)
            fileProblem = QJsonObject{{u"name"_s, m_fileProblem->name},
                                      {u"error"_s, QLatin1StringView(m_fileProblem->code)}};
    }
    const DocumentPtr document = m_store.current();
    return jsonResponse({{u"version"_s, u"" VTOKEN_VERSION ""_s},
                         {u"language"_s, language()},
                         {u"token"_s, token},
                         {u"certificates"_s, certificates},
                         {u"document"_s, document ? QJsonValue(toJson(*document)) : QJsonValue()},
                         {u"fileProblem"_s, fileProblem},
                         {u"prefs"_s, loadPrefs()}});
}

HttpResponse Api::putDocument(const HttpRequest &request)
{
    const std::lock_guard lock(m_mutex);
    refuseWhileSigning();
    const DocumentPtr document = m_store.open(request.body, safeFileName(request.query.value(u"name"_s)));
    m_desk.clear();
    m_fileProblem.reset();
    return jsonResponse(toJson(*document));
}

HttpResponse Api::unlockDocument(const HttpRequest &request)
{
    const std::lock_guard lock(m_mutex);
    refuseWhileSigning();
    return jsonResponse(toJson(*m_store.unlock(parseObject(request.body)[u"password"].toString())));
}

HttpResponse Api::closeDocument(const HttpRequest &)
{
    const std::lock_guard lock(m_mutex);
    m_desk.clear();
    m_store.close();
    return NoContent;
}

HttpResponse Api::getPage(const HttpRequest &request)
{
    constexpr int Narrowest = 50;
    constexpr int Widest = 3000;
    constexpr int Any = std::numeric_limits<int>::max();
    const int index = readInteger(QStringView(request.path).sliced("/api/pages/"_L1.size()), 0, Any);
    const int document = readInteger(request.query.value(u"document"_s), 0, Any);
    const int width = readInteger(request.query.value(u"width"_s), Narrowest, Widest);
    return {200, "image/png", m_store.renderPage(document, index, width), {}};
}

HttpResponse Api::startSigning(const HttpRequest &request)
{
    const std::lock_guard lock(m_mutex);
    refuseWhileSigning();
    const DocumentPtr document = m_store.current();
    if (!document || !document->content)
        throw errors::noDocument;
    const SigningJob job = readSignRequest(parseObject(request.body), document, m_desk.certificates());
    m_desk.start(job, signedFileName(document->name, language()));
    return Accepted;
}

HttpResponse Api::getSigning(const HttpRequest &)
{
    return jsonResponse(toJson(m_desk.status()));
}

HttpResponse Api::cancelSigning(const HttpRequest &)
{
    m_desk.cancel();
    return NoContent;
}

HttpResponse Api::getResult(const HttpRequest &)
{
    const ResultPtr result = m_desk.status().result;
    if (!result)
        throw errors::noResult;
    return {200, "application/pdf", result->pdf, attachment(result->name)};
}

HttpResponse Api::saveResult(const HttpRequest &)
{
    const std::lock_guard lock(m_mutex);
    const ResultPtr result = m_desk.status().result;
    if (!result)
        throw errors::noResult;
    if (result->original->savingPath.isEmpty())
        throw errors::noPath;
    // Asked for twice, because the page is open twice or was reloaded.
    QString path = result->savedTo;
    if (path.isEmpty() || !QFileInfo::exists(path)) {
        path = saveNextTo(result->original->savingPath, result->name, result->pdf);
        m_desk.markSaved(result, path);
    }
    return jsonResponse({{u"path"_s, path}});
}

HttpResponse Api::putPrefs(const HttpRequest &request)
{
    const QJsonObject prefs = parseObject(request.body);
    const std::lock_guard lock(m_mutex);
    savePrefs(prefs);
    return NoContent;
}

HttpResponse Api::controlApp(const HttpRequest &request)
{
    if (parseObject(request.body)[u"action"] != "sign-in"_L1)
        throw errors::badRequest;
    if (!startApp(u"--sign-in"_s))
        throw errors::internal;
    return Accepted;
}

HttpResponse Api::sayGoodbye(const HttpRequest &)
{
    m_lifetime.pageClosed(Lifetime::Clock::now());
    return NoContent;
}

void Api::refuseWhileSigning() const
{
    if (m_desk.status().state == SigningStatus::State::Working)
        throw errors::busy;
}

} // namespace vtoken::sign
