// SPDX-License-Identifier: GPL-3.0-or-later
//
// vtoken-sign serves the page on which a PDF is signed, for one document, and
// ends when the page has been closed. See "PDF signing" in docs/design.md.
#include "accessguard.h"
#include "api.h"
#include "app.h"
#include "background.h"
#include "commandline.h"
#include "documentstore.h"
#include "filenames.h"
#include "httpserver.h"
#include "launch.h"
#include "lifetime.h"
#include "logfile.h"
#include "logging.h"
#include "paths.h"
#include "signingdesk.h"
#include "token.h"
#include "vtoken_config.h"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QSocketNotifier>
#include <QTimer>

#include <cerrno>
#include <csignal>
#include <cstdio>
#include <fcntl.h>
#include <optional>
#include <stdexcept>
#include <system_error>
#include <unistd.h>

#include <nss.h>
#include <poppler-version.h>

using namespace vtoken;
using namespace vtoken::sign;
using namespace std::chrono_literals;

namespace {

/// How long an orderly end may take, in seconds. A hostile PDF can keep a
/// thread busy for ever, and then the process must end without it.
constexpr unsigned int EndingTime = 5;

int wakeUp[2];

void onSignal(int)
{
    const int before = errno;
    alarm(EndingTime);
    [[maybe_unused]] const ssize_t sent = write(wakeUp[1], "", 1);
    errno = before;
}

/// Lets the usual signals end the event loop instead of the process, so that a
/// file that is being saved is completed.
void quitOnSignals(QCoreApplication &application)
{
    if (pipe2(wakeUp, O_CLOEXEC | O_NONBLOCK) != 0)
        throw std::system_error(errno, std::generic_category(), "pipe");
    auto *notifier = new QSocketNotifier(wakeUp[0], QSocketNotifier::Read, &application);
    QObject::connect(notifier, &QSocketNotifier::activated, &application, &QCoreApplication::quit);

    struct sigaction action{};
    action.sa_handler = &onSignal;
    action.sa_flags = SA_RESTART;
    for (const int number : {SIGINT, SIGTERM, SIGHUP})
        sigaction(number, &action, nullptr);
}

/// Opens the document from the command line, if there is one.
std::optional<FileProblem> openFile(const CommandLine &commandLine, DocumentStore &store)
{
    if (commandLine.file.isEmpty())
        return {};
    const QString name = safeFileName(commandLine.name.isEmpty() ? commandLine.file : commandLine.name);
    QFile file(commandLine.file);
    const bool readable = QFileInfo(commandLine.file).isFile() && file.open(QIODevice::ReadOnly);
    const bool tooLarge = file.size() > LargestPdf;
    const QByteArray pdf = readable && !tooLarge ? file.readAll() : QByteArray();
    const bool complete = file.error() == QFile::NoError;
    if (commandLine.take)
        file.remove();

    const auto refused = [&name](const char *code) {
        qCInfo(signLog, "The file cannot be opened: %s", code);
        return FileProblem{name, code};
    };
    if (!readable || !complete)
        return refused("unreadable");
    if (tooLarge)
        return refused(errors::tooLarge.code);
    const bool mayAddFiles = !commandLine.take && QFileInfo(QFileInfo(commandLine.file).path()).isWritable();
    try {
        store.open(pdf, name, mayAddFiles ? commandLine.file : QString(), commandLine.refetched);
    } catch (const HttpError &error) {
        return FileProblem{name, error.code};
    }
    return {};
}

void print(const QString &address)
{
    if (std::puts(qPrintable(address)) < 0 || std::fflush(stdout) != 0)
        throw std::system_error(errno, std::generic_category(), "cannot print the address of the page");
}

void openInBrowser(const QString &address)
{
    if (!launch(QStringLiteral("xdg-open"), {address}))
        throw std::runtime_error("cannot open a browser; with --print-url you can do it yourself");
    // The browser may still fail to come up. This does not go into logs,
    // because the address gives access to the document.
    if (isatty(STDOUT_FILENO))
        print(address);
}

} // namespace

int main(int argc, char **argv)
{
    const CommandLine commandLine = parseCommandLine(argc, argv);
    startLog();
    try {
        std::optional<Background> background;
        if (commandLine.printUrl)
            background.emplace();

        QCoreApplication application(argc, argv);
        quitOnSignals(application);

        initialisePoppler();
        qCInfo(signLog, "vtoken-sign %s, Qt %s, Poppler %s, NSS %s", VTOKEN_VERSION, qVersion(),
               qPrintable(Poppler::Version::string()), NSS_GetVersion());
        SigningDesk desk(loadToken(paths::module()));
        DocumentStore store;
        const std::optional<FileProblem> fileProblem = openFile(commandLine, store);
        if (askApp() == AppState::NotRunning)
            startApp(QStringLiteral("--background"));

        LoopbackPort port;
        AccessGuard guard(port.number());
        Lifetime lifetime(Lifetime::Clock::now());
        Api api(guard, store, desk, lifetime, fileProblem);
        const HttpServer server(port, guard, api);

        if (background) {
            // Ends this process if the caller has given up waiting.
            print(guard.launchUrl());
            background->ready();
        } else {
            openInBrowser(guard.launchUrl());
        }

        QTimer everySecond;
        everySecond.callOnTimeout([&] {
            const auto now = Lifetime::Clock::now();
            if (desk.status().state == SigningStatus::State::Working)
                lifetime.prolong(now);
            else if (lifetime.isOver(now))
                QCoreApplication::quit();
        });
        everySecond.start(1s);

        const int status = QCoreApplication::exec();
        alarm(EndingTime);
        return status;
    } catch (const std::exception &error) {
        std::fprintf(stderr, "vtoken-sign: %s\n", error.what());
        qCInfo(signLog, "Failed: %s", error.what()); // for the log file only
        return 1;
    }
}
