// SPDX-License-Identifier: GPL-3.0-or-later
//
// Shows one window of vTOKEN in one state, without webSIGN:
//
//   uidemo [--language ro] [--scheme BreezeDark] [--save FILE.png] STATE
//   uidemo --list
//
// QT_SCALE_FACTOR=1.5 shows it as on a screen with 150%. The language needs
// translations in VTOKEN_LOCALE_DIR/<language>/LC_MESSAGES/vtoken.mo.
#include "fakeinstallation.h"
#include "language.h"
#include "links.h"
#include "states.h"

#include <KColorSchemeManager>
#include <KLocalizedString>
#include <KSignalHandler>

#include <QApplication>
#include <QCommandLineParser>
#include <QModelIndex>
#include <QTimer>

#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstdio>

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QGuiApplication::setDesktopFileName(QStringLiteral("vtoken"));
    QApplication::setWindowIcon(vtoken::appIcon());

    QCommandLineParser parser;
    parser.addHelpOption();
    const QCommandLineOption list(QStringLiteral("list"), QStringLiteral("Print the names of all states."));
    const QCommandLineOption languageOption(QStringLiteral("language"), QStringLiteral("en, ro, fr or sq"),
                                            QStringLiteral("code"), QStringLiteral("en"));
    const QCommandLineOption scheme(QStringLiteral("scheme"), QStringLiteral("Colour scheme, such as BreezeDark"),
                                    QStringLiteral("name"));
    const QCommandLineOption save(QStringLiteral("save"), QStringLiteral("Save the window as an image and exit."),
                                  QStringLiteral("file"));
    parser.addOptions({list, languageOption, scheme, save});
    parser.addPositionalArgument(QStringLiteral("state"), QStringLiteral("One of the names from --list"));
    parser.process(app);

    const QList<UiState> &states = uiStates();
    if (parser.isSet(list)) {
        for (const UiState &state : states)
            puts(qPrintable(state.name));
        return 0;
    }
    const auto state = std::ranges::find(states, parser.positionalArguments().value(0), &UiState::name);
    if (state == states.end())
        parser.showHelp(2);

    KLocalizedString::setApplicationDomain("vtoken");
    KLocalizedString::addDomainLocaleDir("vtoken", qEnvironmentVariable("VTOKEN_LOCALE_DIR"));
    KLocalizedString::setLanguages({parser.value(languageOption)});
    if (parser.isSet(scheme)) {
        KColorSchemeManager *schemes = KColorSchemeManager::instance();
        const QModelIndex index = schemes->indexForSchemeId(parser.value(scheme));
        if (!index.isValid()) {
            qCritical("There is no colour scheme \"%s\"", qPrintable(parser.value(scheme)));
            return 2;
        }
        schemes->activateScheme(index);
    }

    // The fake installation removes its files at the end of main(), also after Ctrl+C.
    KSignalHandler::self()->watchSignal(SIGINT);
    KSignalHandler::self()->watchSignal(SIGTERM);
    QObject::connect(KSignalHandler::self(), &KSignalHandler::signalReceived, &app, &QCoreApplication::quit);

    FakeInstallation installation;
    installation.setStatus(state->setupStatus);
    FakeAgent agent;
    vtoken::SetupTool setup;
    std::shared_ptr<QWidget> window;
    // The windows show what is known, so wait until vtoken-setup has answered.
    QObject::connect(&setup, &vtoken::SetupTool::changed, &app, [&] {
        if (window || setup.isBusy())
            return;
        window = state->create(agent, setup);
        window->show();
        if (parser.isSet(save)) {
            QTimer::singleShot(std::chrono::milliseconds(700), &app,
                               [&] { app.exit(window->grab().save(parser.value(save)) ? 0 : 1); });
        }
    });
    setup.refresh();
    return app.exec();
}
