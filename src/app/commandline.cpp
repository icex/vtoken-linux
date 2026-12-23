// SPDX-License-Identifier: GPL-3.0-or-later
#include "commandline.h"

#include <KLocalizedString>

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDir>

namespace vtoken {

namespace {

constexpr QLatin1StringView Background("background");
constexpr QLatin1StringView SignIn("sign-in");
constexpr QLatin1StringView SignPdf("sign-pdf");
constexpr QLatin1StringView ConnectBrowsers("connect-browsers");

void describe(QCommandLineParser &parser)
{
    parser.setApplicationDescription(
        i18nc("@info:shell", "Lets you use a certSIGN Paperless vToken certificate on Linux. Unofficial port."));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addOptions({
        {Background, i18nc("@info:shell", "Show only the tray icon.")},
        {SignIn, i18nc("@info:shell", "Sign in to webSIGN.")},
        {SignPdf, i18nc("@info:shell", "Sign a PDF: FILE, or one that you choose.")},
        {ConnectBrowsers, i18nc("@info:shell", "Choose which browsers can use your certificate.")},
    });
    parser.addPositionalArgument(QStringLiteral("file"), i18nc("@info:shell", "The PDF for --sign-pdf."),
                                 QStringLiteral("[FILE]"));
}

Command toCommand(const QCommandLineParser &parser, const QDir &workingDirectory)
{
    if (parser.isSet(SignPdf)) {
        const QString file = parser.positionalArguments().value(0);
        return {Command::Action::SignPdf, file.isEmpty() ? QString() : workingDirectory.absoluteFilePath(file)};
    }
    if (parser.isSet(SignIn))
        return {Command::Action::SignIn, {}};
    if (parser.isSet(ConnectBrowsers))
        return {Command::Action::ConnectBrowsers, {}};
    if (parser.isSet(Background))
        return {Command::Action::StayInBackground, {}};
    return {};
}

} // namespace

Command readOwnCommandLine()
{
    QCommandLineParser parser;
    describe(parser);
    parser.process(*QCoreApplication::instance());
    if (parser.positionalArguments().size() > (parser.isSet(SignPdf) ? 1 : 0))
        parser.showHelp(1);
    return toCommand(parser, QDir::current());
}

Command readCommandLine(const QStringList &arguments, const QString &workingDirectory)
{
    if (arguments.isEmpty()) // KDBusService's way to say "just show yourself"
        return {};
    QCommandLineParser parser;
    describe(parser);
    parser.parse(arguments);
    return toCommand(parser, QDir(workingDirectory));
}

} // namespace vtoken
