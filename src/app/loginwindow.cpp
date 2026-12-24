// SPDX-License-Identifier: GPL-3.0-or-later
#include "loginwindow.h"

#include "agent.h"
#include "busyoverlay.h"
#include "contentsize.h"
#include "language.h"
#include "links.h"
#include "openpage.h"
#include "programname.h"
#include "setuptool.h"
#include "widgets.h"

#include <KLocalizedString>

#include <QCloseEvent>
#include <QComboBox>
#include <QHBoxLayout>
#include <QStackedWidget>
#include <QVBoxLayout>

#include <utility>

namespace vtoken {

namespace {

constexpr QSize ContentSize(500, 540);
constexpr int ColumnWidth = 340;

QLabel *createText(int pixels, QFont::Weight weight = QFont::Normal)
{
    auto *label = new QLabel;
    setTextSize(label, pixels, weight);
    label->setAlignment(Qt::AlignCenter);
    label->setWordWrap(true);
    label->setTextFormat(Qt::PlainText); // names of programs and people end up in here
    return label;
}

QString validityText(const Certificate &certificate)
{
    const QString date = language::dayText(certificate.notAfter);
    return certificate.notAfter < QDateTime::currentDateTimeUtc()
        ? i18nc("@info %1 is a date", "The certificate expired on %1.", date)
        : i18nc("@info %1 is a date", "The certificate is valid until %1.", date);
}

} // namespace

LoginWindow::LoginWindow(Agent &agent, const SetupTool &setup, QWidget *parent)
    : QWidget(parent, Qt::Window | Qt::WindowTitleHint | Qt::WindowMinimizeButtonHint | Qt::WindowCloseButtonHint)
    , m_agent(agent)
    , m_setup(setup)
{
    setObjectName(QStringLiteral("loginWindow"));
    setWindowTitle(QStringLiteral("vTOKEN for Linux"));

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins({});
    layout->setSpacing(0);
    layout->addWidget(createContent());
    layout->addWidget(createPanel());
    fitToContent(this);

    m_overlay = new BusyOverlay(this);
    connect(m_overlay, &BusyOverlay::openPageAgainRequested, this, [this] { openPage(m_agent.login().approvalUrl); });
    connect(m_overlay, &BusyOverlay::cancelRequested, &m_agent, &Agent::cancelSignIn);

    connect(&m_agent, &Agent::loginChanged, this, &LoginWindow::updateEverything);
    connect(&m_agent, &Agent::certificatesChanged, this, &LoginWindow::updateEverything);
    connect(&m_setup, &SetupTool::changed, this, &LoginWindow::updateEverything);
    updateEverything();
}

void LoginWindow::setTurnedAway(const QString &program)
{
    m_turnedAway = program;
    updateEverything();
}

QString LoginWindow::problemText(const LoginState &state)
{
    if (!state.explanation.isEmpty())
        return i18nc("@info %1 is webSIGN's own explanation of a problem", "Message from webSIGN: %1",
                     state.explanation);
    switch (state.problem) {
    case Problem::NoConnection:
        return i18nc("@info", "webSIGN cannot be reached. Please check your internet connection.");
    case Problem::NoCertificate:
        return i18nc("@info", "There is no usable certificate in your webSIGN account. Please check your account on "
                              "the webSIGN website.");
    case Problem::UpdateRequired:
        return i18nc("@info", "webSIGN no longer accepts this version of vTOKEN. Please install a newer one.");
    case Problem::ServerError:
        return i18nc("@info", "webSIGN gave an unexpected answer. Please try again in a few minutes.");
    case Problem::None:
    case Problem::SignInFailed:
    case Problem::WrongCode:
    case Problem::CodeAlreadyUsed:
    case Problem::ResendFailed:
    case Problem::CertificateMismatch:
    case Problem::TimedOut:
        break;
    }
    return i18nc("@info", "Sign-in failed. Please try again.");
}

QWidget *LoginWindow::createContent()
{
    m_language = new QComboBox;
    m_language->setObjectName(QStringLiteral("languageBox"));
    for (const language::Language &language : language::available())
        m_language->addItem(language.name, language.code);
    connect(m_language, &QComboBox::activated, this,
            [this](int index) { language::choose(m_language->itemData(index).toString()); });

    auto *logo = new IconView(64);
    logo->setIcon(appIcon());
    auto *title = new QLabel(QStringLiteral("vTOKEN"));
    setTextSize(title, 24, QFont::Medium);
    auto *heading = new QHBoxLayout;
    heading->setSpacing(16);
    heading->addStretch();
    heading->addWidget(logo);
    heading->addWidget(title);
    heading->addStretch();

    m_description = createText(16, QFont::Medium);
    m_request = new Tile(Tile::Shape::Box, KColorScheme::ActiveBackground);
    m_requestText = createText(15);
    auto *request = new QVBoxLayout(m_request);
    request->setContentsMargins(16, 12, 16, 12);
    request->addWidget(m_requestText);

    m_signInPage = createSignInPage();
    m_signedInPage = createSignedInPage();
    m_pages = new QStackedWidget;
    m_pages->addWidget(m_signInPage);
    m_pages->addWidget(m_signedInPage);

    m_manual = new LinkButton(16);
    m_manual->setObjectName(QStringLiteral("manualLink"));
    connect(m_manual, &QPushButton::clicked, this, [] { openPage(links::manual()); });

    auto *column = new QWidget;
    column->setFixedWidth(ColumnWidth);
    auto *columnLayout = new QVBoxLayout(column);
    columnLayout->setContentsMargins({});
    columnLayout->setSpacing(16);
    columnLayout->addLayout(heading);
    columnLayout->addWidget(m_description);
    columnLayout->addWidget(m_request);
    columnLayout->addWidget(m_pages, 1);

    m_content = new QWidget;
    m_content->setFixedWidth(ContentSize.width());
    m_content->setMinimumHeight(ContentSize.height());
    auto *layout = new QVBoxLayout(m_content);
    layout->setContentsMargins(20, 20, 20, 20);
    layout->setSpacing(0);
    layout->addWidget(m_language, 0, Qt::AlignRight);
    layout->addLayout(inTheMiddle(column), 1);
    layout->addWidget(m_manual, 0, Qt::AlignRight);
    return m_content;
}

QWidget *LoginWindow::createSignInPage()
{
    m_signIn = new PrimaryButton({200, 50}, 20);
    m_signIn->setObjectName(QStringLiteral("signInButton"));
    m_signIn->setAutoDefault(true);
    connect(m_signIn, &QPushButton::clicked, &m_agent, &Agent::signIn);

    m_problem = new SignalLabel(KColorScheme::NegativeText);
    m_problem->setObjectName(QStringLiteral("signInProblem"));
    m_problem->setTextFormat(Qt::PlainText);
    setTextSize(m_problem, 14);
    m_problem->setAlignment(Qt::AlignHCenter | Qt::AlignTop);
    m_problem->setWordWrap(true);
    m_problem->setMinimumHeight(60); // three lines, so that the button stays where it is when a problem appears

    m_instructions = createText(16, QFont::Medium);

    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins({});
    layout->setSpacing(8);
    layout->addStretch(1);
    layout->addWidget(m_signIn, 0, Qt::AlignHCenter);
    layout->addWidget(m_problem);
    layout->addStretch(1);
    layout->addWidget(m_instructions);
    layout->addStretch(1);
    return page;
}

QWidget *LoginWindow::createSignedInPage()
{
    auto *checkMark = new IconView(48);
    checkMark->setIcon(QIcon::fromTheme(QStringLiteral("dialog-positive")));
    m_holder = createText(16, QFont::Medium);
    m_validity = createText(14);
    m_signOut = new QPushButton;
    m_signOut->setObjectName(QStringLiteral("signOutButton"));
    m_signOut->setAutoDefault(true);
    setTextSize(m_signOut, 14);
    connect(m_signOut, &QPushButton::clicked, &m_agent, &Agent::signOut);

    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins({});
    layout->setSpacing(12);
    layout->addStretch(1);
    layout->addWidget(checkMark, 0, Qt::AlignHCenter);
    layout->addWidget(m_holder);
    layout->addWidget(m_validity);
    layout->addSpacing(8);
    layout->addWidget(m_signOut, 0, Qt::AlignHCenter);
    layout->addStretch(2);
    return page;
}

QWidget *LoginWindow::createPanel()
{
    m_panel = new Tile(Tile::Shape::Strip, KColorScheme::AlternateBackground);
    m_panelText = createText(14, QFont::Medium);
    m_panelText->setObjectName(QStringLiteral("panelText"));
    m_panelText->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_panelButton = new PrimaryButton({116, 40}, 14);
    m_panelButton->setObjectName(QStringLiteral("panelButton"));
    m_panelButton->setAutoDefault(true);
    connect(m_panelButton, &QPushButton::clicked, this, &LoginWindow::connectBrowsersRequested);

    auto *layout = new QHBoxLayout(m_panel);
    layout->setContentsMargins(20, 12, 20, 12);
    layout->setSpacing(16);
    layout->addWidget(m_panelText, 1);
    layout->addWidget(m_panelButton);
    return m_panel;
}

void LoginWindow::updateEverything()
{
    const LoginState state = m_agent.login();
    const bool isBusy = BusyOverlay::isBusy(state.phase);

    m_language->setCurrentIndex(m_language->findData(language::current()));
    m_language->setToolTip(i18nc("@info:tooltip", "Language"));
    m_manual->setText(i18nc("@action:button opens a web page", "User manual"));
    updateIntroduction(state);

    m_signIn->setText(i18nc("@action:button", "Sign in"));
    m_problem->setText(state.phase == LoginState::Phase::Failed ? problemText(state) : QString());
    m_instructions->setText(i18nc("@info", "Use the same account as on the paperLESS webSIGN website."));
    updateSignedInPage();
    m_pages->setCurrentWidget(state.phase == LoginState::Phase::SignedIn ? m_signedInPage : m_signInPage);
    updatePanel(state.update);

    // The overlay hides these from the mouse only.
    m_content->setEnabled(!isBusy);
    m_panel->setEnabled(!isBusy);
    m_overlay->showState(state);

    if (std::exchange(m_shownPhase, state.phase) == state.phase)
        return;
    if (state.phase == LoginState::Phase::SignedIn)
        setFocus(); // or "Sign out" would get it, and with it a Return pressed out of habit
    else if (!isBusy)
        m_signIn->setFocus();
}

/// Below the logo: who is waiting for the sign-in, that nobody has to sign in
/// now, or else what this app is.
void LoginWindow::updateIntroduction(const LoginState &state)
{
    QString request;
    if (!m_turnedAway.isEmpty())
        request = i18nc("@info %1 is a browser that could not wait for the sign-in",
                        "%1 needs your certificate. Please sign in here first. Then go back to %1 and reload the page.",
                        m_turnedAway);
    else if (!state.requester.isEmpty())
        request = i18nc("@info %1 is a program", "%1 is waiting for your certificate. Please sign in to continue.",
                        programName(state.requester, state.requesterIsFileName));
    m_requestText->setText(request);
    m_request->setVisible(!request.isEmpty());

    const QList<Certificate> certificates = m_agent.certificates();
    if (state.phase == LoginState::Phase::SignedIn || certificates.isEmpty())
        m_description->setText(i18nc("@info", "Virtual token for your digital certificate in the cloud"));
    else // remembered from an earlier sign-in, and browsers can see them
        m_description->setText(i18nc("@info %1 is a person", "The certificate of %1 is ready. Sign in when a program "
                                                             "asks for it.",
                                     certificates.first().subjectName));
    m_description->setVisible(request.isEmpty());
}

void LoginWindow::updateSignedInPage()
{
    m_signOut->setText(i18nc("@action:button", "Sign out"));
    const QList<Certificate> certificates = m_agent.certificates();
    if (certificates.isEmpty()) {
        m_holder->setText(i18nc("@info", "You are signed in"));
        m_validity->clear();
        return;
    }
    m_holder->setText(i18nc("@info %1 is a person", "Signed in as %1", certificates.first().subjectName));
    m_validity->setText(validityText(certificates.first()));
}

/// One message at a time, the most important one.
void LoginWindow::updatePanel(const UpdateNotice &update)
{
    const bool offersBrowsers = update.need != UpdateNotice::Need::Required && m_setup.isNothingConnected();
    m_panel->setRole(update.need == UpdateNotice::Need::Required ? KColorScheme::NegativeBackground
                                                                 : KColorScheme::AlternateBackground);
    if (offersBrowsers) {
        m_panelText->setText(i18nc("@info", "No browser is connected to vTOKEN yet, so websites cannot ask for your "
                                            "certificate."));
    } else if (update.need == UpdateNotice::Need::Required) {
        m_panelText->setText(i18nc("@info", "certSIGN requires a newer version of its original app, so signing in "
                                            "may fail. Look for a new version of vTOKEN for Linux."));
    } else if (update.need == UpdateNotice::Need::Optional && update.deadline.isValid()) {
        m_panelText->setText(i18nc("@info %1 is a date", "certSIGN wants its original app updated before %1. After that, "
                                                         "vTOKEN for Linux may need a new version as well.", language::dayText(update.deadline)));
    } else if (update.need == UpdateNotice::Need::Optional) {
        m_panelText->setText(i18nc("@info", "certSIGN has a new version of its original app. vTOKEN for Linux may "
                                            "need one later as well."));
    }
    m_panelButton->setText(i18nc("@action:button opens the window for connecting browsers", "Connect…"));
    m_panelButton->setVisible(offersBrowsers);
    m_panel->setVisible(offersBrowsers || update.need != UpdateNotice::Need::None);
}

void LoginWindow::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::LanguageChange)
        updateEverything();
}

void LoginWindow::closeEvent(QCloseEvent *event)
{
    QWidget::closeEvent(event);
    setTurnedAway({});

    // A sign-in that is under way goes on without the window. Otherwise closing
    // it means "no" to a program that is waiting, which should hear that now,
    // and that the user has read why the last sign-in failed.
    const LoginState state = m_agent.login();
    if (state.phase == LoginState::Phase::Failed
        || (state.phase == LoginState::Phase::Idle && !state.requester.isEmpty()))
        m_agent.cancelSignIn();
}

void LoginWindow::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    m_overlay->setGeometry(rect());
}

} // namespace vtoken
