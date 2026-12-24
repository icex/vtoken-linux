// SPDX-License-Identifier: GPL-3.0-or-later
#include "codewindow.h"

#include "agent.h"
#include "codefield.h"
#include "contentsize.h"
#include "countdown.h"
#include "programname.h"
#include "straykeyguard.h"
#include "tofront.h"
#include "widgets.h"

#include <KIconColors>
#include <KIconLoader>
#include <KLocalizedString>

#include <QEvent>
#include <QHBoxLayout>
#include <QStackedWidget>
#include <QVBoxLayout>

namespace vtoken {

namespace {

constexpr int ContentWidth = 360;
constexpr int Margin = 24;
/// Room for the tallest page, so that the window keeps its size while a request
/// goes through its phases.
constexpr int PageHeight = 236;
/// ANAF closes the connection this long after asking for the certificate
/// (measured, see docs/design.md).
constexpr std::chrono::seconds AnafPatience{180};
/// Browsers do so with sites that ask for it when the connection begins.
constexpr std::chrono::seconds BrowserPatience{30};

QLabel *centered(QLabel *label, int pixels, QFont::Weight weight = QFont::Normal)
{
    setTextSize(label, pixels, weight);
    label->setAlignment(Qt::AlignCenter);
    label->setWordWrap(true);
    return label;
}

/// A label breaks lines at spaces only. The end of a long file name with
/// underscores would be cut off, and "…_1.pdf" would look like "…_2.pdf".
QString breakable(const QString &text)
{
    constexpr qsizetype usualWord = 20;
    QStringList words = text.split(QLatin1Char(' '));
    for (QString &word : words) {
        for (qsizetype i = word.size() - 1; i > 0 && word.size() > usualWord; --i) {
            const bool isGoodPlace = !word.at(i - 1).isLetterOrNumber() || i % 10 == 0;
            if (isGoodPlace && !word.at(i).isLowSurrogate() && !word.at(i).isMark())
                word.insert(i, QChar(0x200b)); // a space without width
        }
    }
    return words.join(QLatin1Char(' '));
}

QString requesterName(const CodePrompt &prompt)
{
    return prompt.requester.isEmpty()
        ? i18nc("@info stands for the name of a program that could not be found out", "A program")
        : programName(prompt.requester, prompt.requesterIsFileName);
}

QString requestText(const CodePrompt &prompt)
{
    const QString program = requesterName(prompt);
    if (!prompt.document.isEmpty())
        return i18nc("@info %1 is a program, %2 a file name", "%1 asks you to sign “%2”.", program, prompt.document);
    if (prompt.requesterIsBrowser)
        return i18nc("@info %1 is a browser", "%1 asks for your certificate to log in to a website.", program);
    return i18nc("@info %1 is a program", "%1 asks for a signature with your certificate.", program);
}

QString instructionText(const CodePrompt &prompt)
{
    switch (prompt.method) {
    case CodePrompt::Method::Authenticator:
        return i18nc("@info", "Enter the 6-digit code that your authenticator app shows now.");
    case CodePrompt::Method::Email:
        return i18nc("@info", "Enter the code that you received by e-mail.");
    case CodePrompt::Method::Sms:
        return prompt.destination.isEmpty()
            ? i18nc("@info", "Enter the code that you received by text message.")
            : i18nc("@info %1 is a phone number, partly hidden", "Enter the code that was sent to %1.",
                    prompt.destination);
    case CodePrompt::Method::None:
        return i18nc("@info", "Enter the code that you received.");
    case CodePrompt::Method::Unknown:
        break;
    }
    return i18nc("@info", "Enter the authorization code.");
}

bool expires(CodePrompt::Method method)
{
    return method == CodePrompt::Method::Email || method == CodePrompt::Method::Sms;
}

/// Why the program that asks does not react. Empty if it does.
QString standstillText(const CodePrompt &prompt)
{
    if (!prompt.requesterStandsStill)
        return {};
    const QString text = i18nc("@info %1 is a browser", "%1 stands still until you enter the code or refuse.",
                               requesterName(prompt));
    if (prompt.method != CodePrompt::Method::Email)
        return text;
    return text + QLatin1Char(' ') + i18nc("@info", "Read the e-mail on your phone or in another program.");
}

/// What was wrong with the last try, or why the request is over.
QString problemText(const CodePrompt &prompt)
{
    if (!prompt.explanation.isEmpty())
        return i18nc("@info %1 is webSIGN's own explanation of a problem", "Message from webSIGN: %1",
                     prompt.explanation);
    switch (prompt.problem) {
    case Problem::None:
        return {};
    case Problem::NoConnection:
        return i18nc("@info", "webSIGN cannot be reached. Please check your internet connection.");
    case Problem::SignInFailed:
        return i18nc("@info", "Your certificate cannot be used because the sign-in failed.");
    case Problem::NoCertificate:
        return i18nc("@info", "Your webSIGN account no longer has this certificate. Please check your account on the "
                              "webSIGN website.");
    case Problem::UpdateRequired:
        return i18nc("@info", "webSIGN no longer accepts this version of vTOKEN. Please install a newer one.");
    case Problem::ServerError:
        return prompt.phase == CodePrompt::Phase::EnterCode
            ? i18nc("@info", "webSIGN could not check the code. Please try again.")
            : i18nc("@info", "webSIGN gave an unexpected answer. Please try again in a few minutes.");
    case Problem::WrongCode:
        return prompt.attemptsLeft > 0
            ? i18ncp("@info", "Wrong code. You have one more try.", "Wrong code. You have %1 more tries.",
                     prompt.attemptsLeft)
            : i18nc("@info", "The code was wrong too many times.");
    case Problem::CodeAlreadyUsed:
        return i18nc("@info", "This code has been used already. Please wait for the next one.");
    case Problem::ResendFailed:
        return i18nc("@info", "A new code could not be sent. Please try again in a moment.");
    case Problem::CertificateMismatch:
        return i18nc("@info", "webSIGN signed with a different certificate, so the signature was not used. If you have "
                              "more than one certificate, please choose the other one.");
    case Problem::TimedOut:
        return i18nc("@info", "No code was entered in time.");
    }
    Q_UNREACHABLE_RETURN({});
}

/// How to get another chance after a failure; empty if that would not help.
QString retryText(const CodePrompt &prompt)
{
    if (prompt.problem == Problem::NoCertificate || prompt.problem == Problem::UpdateRequired)
        return {};
    if (prompt.requesterIsBrowser && prompt.document.isEmpty())
        return i18nc("@info %1 is a browser", "To try again, go back to %1 and reload the page.",
                     requesterName(prompt));
    return i18nc("@info", "To try again, repeat the last step in the program that asked.");
}

} // namespace

CodeWindow::CodeWindow(Agent &agent, QWidget *parent)
    : QDialog(parent, Qt::Window | Qt::WindowTitleHint | Qt::WindowMinimizeButtonHint | Qt::WindowCloseButtonHint)
    , m_agent(agent)
    , m_guard(new StrayKeyGuard(this))
{
    setObjectName(QStringLiteral("codeWindow"));

    m_pages = new QStackedWidget;
    m_pages->setFixedWidth(ContentWidth); // or a long text would make the window wider instead of higher
    m_pages->setMinimumHeight(PageHeight);
    m_pages->addWidget(m_preparingPage = createPreparingPage());
    m_pages->addWidget(m_codePage = createCodePage());
    m_pages->addWidget(m_failedPage = createFailedPage());

    m_standstillText = new SignalLabel(KColorScheme::InactiveText);
    m_standstillText->setObjectName(QStringLiteral("standstillText"));
    m_standstillText->setTextFormat(Qt::PlainText);
    m_standstillText->setFixedWidth(ContentWidth);
    centered(m_standstillText, 14);
    m_resendButton = new LinkButton(14);
    m_resendButton->setObjectName(QStringLiteral("resendButton"));
    connect(m_resendButton, &QPushButton::clicked, this, &CodeWindow::resend);
    m_refuseButton = new LinkButton(14);
    m_refuseButton->setObjectName(QStringLiteral("refuseButton"));
    QSizePolicy keepsItsPlace = m_refuseButton->sizePolicy();
    keepsItsPlace.setRetainSizeWhenHidden(true); // or the window would shrink when a request fails
    m_refuseButton->setSizePolicy(keepsItsPlace);
    connect(m_refuseButton, &QPushButton::clicked, this, &CodeWindow::reject);
    auto *links = new QHBoxLayout;
    links->setSpacing(24);
    links->addStretch();
    links->addWidget(m_resendButton);
    links->addWidget(m_refuseButton);
    links->addStretch();

    auto *content = new QVBoxLayout;
    content->setContentsMargins(Margin, Margin, Margin, Margin);
    content->setSpacing(12);
    content->addWidget(createHeader());
    content->addWidget(m_pages, 1);
    content->addWidget(m_standstillText);
    content->addLayout(links);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins({});
    layout->setSpacing(0);
    layout->addLayout(content);
    layout->addWidget(createLateNotice());
    fitToContent(this);

    m_clock.setInterval(Countdown::Refresh);
    connect(&m_clock, &QTimer::timeout, this, &CodeWindow::updateClock);
    connect(&m_agent, &Agent::promptChanged, this, &CodeWindow::followAgent);
    updateColors();
    updateTexts();
    followAgent();
}

/// Who asks, for what, and with which certificate.
QWidget *CodeWindow::createHeader()
{
    m_requesterIcon = new IconView(32);
    m_requesterIcon->setObjectName(QStringLiteral("requesterIcon"));
    m_requesterText = new QLabel;
    m_requesterText->setObjectName(QStringLiteral("requesterText"));
    setTextSize(m_requesterText, 15, QFont::Medium);
    m_certificateText = new SignalLabel(KColorScheme::InactiveText);
    m_certificateText->setObjectName(QStringLiteral("certificateText"));
    setTextSize(m_certificateText, 13);
    m_waitingText = new SignalLabel(KColorScheme::InactiveText);
    m_waitingText->setObjectName(QStringLiteral("waitingText"));
    setTextSize(m_waitingText, 13);

    auto *texts = new QVBoxLayout;
    texts->setSpacing(4);
    for (QLabel *label : {m_requesterText, m_certificateText, m_waitingText}) {
        label->setWordWrap(true);
        label->setTextFormat(Qt::PlainText); // the names come from other programs
        texts->addWidget(label);
    }

    auto *header = new Tile(Tile::Shape::Box, KColorScheme::AlternateBackground);
    header->setFixedWidth(ContentWidth);
    auto *layout = new QHBoxLayout(header);
    layout->setContentsMargins(12, 12, 12, 12);
    layout->setSpacing(12);
    layout->addWidget(m_requesterIcon, 0, Qt::AlignTop);
    layout->addLayout(texts, 1);
    return header;
}

QWidget *CodeWindow::createPreparingPage()
{
    m_preparingDots = new BusyDots(60);
    m_preparingText = centered(new QLabel, 16);

    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins({});
    layout->setSpacing(16);
    layout->addStretch();
    layout->addWidget(m_preparingDots, 0, Qt::AlignHCenter);
    layout->addWidget(m_preparingText);
    layout->addStretch();
    return page;
}

QWidget *CodeWindow::createCodePage()
{
    m_instructionText = centered(new QLabel, 16);
    m_instructionText->setObjectName(QStringLiteral("instructionText"));
    m_instructionText->setTextFormat(Qt::PlainText);

    m_countdownIcon = new IconView(16);
    m_countdownText = new QLabel;
    m_countdownText->setObjectName(QStringLiteral("countdown"));
    setTextSize(m_countdownText, 16);
    m_countdownRow = new QWidget;
    auto *countdown = new QHBoxLayout(m_countdownRow);
    countdown->setContentsMargins({});
    countdown->setSpacing(6);
    countdown->addWidget(m_countdownIcon);
    countdown->addWidget(m_countdownText);

    m_codeField = new CodeField;
    m_codeField->setObjectName(QStringLiteral("codeField"));

    m_checkingDots = new BusyDots(20);
    m_problemText = new SignalLabel(KColorScheme::NegativeText);
    m_problemText->setObjectName(QStringLiteral("problemText"));
    m_problemText->setTextFormat(Qt::PlainText);
    centered(m_problemText, 14);
    auto *outcome = new QWidget;
    outcome->setMinimumHeight(40); // two lines, so that nothing moves when they appear
    auto *outcomeLayout = new QVBoxLayout(outcome);
    outcomeLayout->setContentsMargins({});
    outcomeLayout->addWidget(m_checkingDots, 0, Qt::AlignHCenter);
    outcomeLayout->addWidget(m_problemText);
    outcomeLayout->addStretch();

    m_okButton = new PrimaryButton({60, 40}, 16);
    m_okButton->setObjectName(QStringLiteral("okButton"));
    connect(m_okButton, &QPushButton::clicked, this, &CodeWindow::submit);
    connect(m_codeField, &QLineEdit::textChanged, this, &CodeWindow::updateOkButton);

    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins({});
    layout->setSpacing(10);
    layout->addStretch();
    layout->addWidget(m_instructionText);
    layout->addWidget(m_countdownRow, 0, Qt::AlignHCenter);
    layout->addWidget(m_codeField, 0, Qt::AlignHCenter);
    layout->addWidget(outcome);
    layout->addWidget(m_okButton, 0, Qt::AlignHCenter);
    layout->addStretch();
    return page;
}

QWidget *CodeWindow::createFailedPage()
{
    m_failureIcon = new IconView(48);
    m_failureIcon->setIcon(QIcon::fromTheme(QStringLiteral("dialog-error")));
    m_failureText = centered(new QLabel, 16);
    m_failureText->setObjectName(QStringLiteral("failureText"));
    m_failureText->setTextFormat(Qt::PlainText);
    m_retryText = new SignalLabel(KColorScheme::InactiveText);
    centered(m_retryText, 14);
    m_retryText->setTextFormat(Qt::PlainText);
    m_closeButton = new PrimaryButton({100, 40}, 16);
    m_closeButton->setObjectName(QStringLiteral("closeButton"));
    connect(m_closeButton, &QPushButton::clicked, this, &CodeWindow::reject);

    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins({});
    layout->setSpacing(12);
    layout->addStretch();
    layout->addWidget(m_failureIcon, 0, Qt::AlignHCenter);
    layout->addWidget(m_failureText);
    layout->addWidget(m_retryText);
    layout->addWidget(m_closeButton, 0, Qt::AlignHCenter);
    layout->addStretch();
    return page;
}

/// Below everything else, because it comes while the user may be typing.
QWidget *CodeWindow::createLateNotice()
{
    m_lateText = centered(new QLabel, 14);
    m_lateText->setObjectName(QStringLiteral("lateText"));
    m_lateNotice = new Tile(Tile::Shape::Strip, KColorScheme::NeutralBackground);
    auto *layout = new QVBoxLayout(m_lateNotice);
    layout->setContentsMargins(Margin, 12, Margin, 12);
    layout->addWidget(m_lateText);
    return m_lateNotice;
}

void CodeWindow::followAgent()
{
    const std::optional<CodePrompt> prompt = m_agent.prompt();
    if (!prompt) {
        m_prompt = {};
        m_codeField->wipe();
        m_clock.stop();
        hide();
        return;
    }

    const bool isAnother = prompt->id != m_prompt.id;
    const QWidget *previousFocus = focusWidget();
    m_prompt = *prompt;
    if (isAnother || m_prompt.phase == CodePrompt::Phase::Failed
        || (m_codeSent && m_prompt.phase == CodePrompt::Phase::EnterCode)) {
        m_codeSent = false; // the code belonged to another request, or was not accepted
        m_codeField->wipe();
    }
    updateTexts();

    switch (m_prompt.phase) {
    case CodePrompt::Phase::Preparing:
        m_pages->setCurrentWidget(m_preparingPage);
        setFocus();
        break;
    case CodePrompt::Phase::EnterCode:
        m_pages->setCurrentWidget(m_codePage);
        m_okButton->setDefault(true);
        m_codeField->setFocus();
        break;
    case CodePrompt::Phase::Checking:
        m_pages->setCurrentWidget(m_codePage);
        break;
    case CodePrompt::Phase::Failed:
        m_pages->setCurrentWidget(m_failedPage);
        m_closeButton->setDefault(true);
        m_closeButton->setFocus();
        break;
    }

    m_clock.start();
    if (isAnother)
        bringToFront(this, Stay::OnTop);
    if (isAnother || focusWidget() != previousFocus) // a key would do something else now than a moment ago
        m_guard->restart();
}

void CodeWindow::updateTexts()
{
    const bool isEntering = m_prompt.phase == CodePrompt::Phase::EnterCode;
    const bool isChecking = m_prompt.phase == CodePrompt::Phase::Checking;
    const bool isFailed = m_prompt.phase == CodePrompt::Phase::Failed;

    setWindowTitle(i18nc("@title:window", "vTOKEN: code"));

    m_requesterIcon->setIcon(QIcon::fromTheme(m_prompt.requesterIcon,
                                              QIcon::fromTheme(QStringLiteral("application-x-executable"))));
    m_requesterIcon->setAccessibleName(requesterName(m_prompt));
    m_requesterText->setText(breakable(requestText(m_prompt)));
    m_certificateText->setText(breakable(i18nc("@info %1 is the name of a certificate, usually that of a person",
                                               "Certificate: %1", m_prompt.certificate)));
    m_certificateText->setVisible(!m_prompt.certificate.isEmpty());
    m_waitingText->setText(i18ncp("@info", "One more request is waiting.", "%1 more requests are waiting.",
                                  m_prompt.waiting));
    m_waitingText->setVisible(m_prompt.waiting > 0);
    m_standstillText->setText(standstillText(m_prompt));
    m_standstillText->setVisible(!isFailed && !m_standstillText->text().isEmpty());

    m_preparingText->setText(i18nc("@info:status", "Contacting webSIGN…"));
    m_preparingDots->setAccessibleName(i18nc("@info accessible name of an animation", "In progress"));

    m_instructionText->setText(instructionText(m_prompt));
    m_countdownRow->setVisible(expires(m_prompt.method));
    m_countdownIcon->setAccessibleName(i18nc("@info accessible name of a clock", "Time left"));
    m_codeField->setAccessibleName(i18nc("@label:textbox", "Authorization code"));
    // A screen reader starts with the field and would not mention what is around it.
    const QStringList around{problemText(m_prompt), requestText(m_prompt), instructionText(m_prompt),
                             standstillText(m_prompt)};
    m_codeField->setAccessibleDescription(around.join(QLatin1Char(' ')).trimmed());
    if (m_prompt.method == CodePrompt::Method::Authenticator)
        m_codeField->setDigits(CodeField::Length::Exactly, 6);
    else // not much is known about the others; this is what the original checks
        m_codeField->setDigits(CodeField::Length::AtLeast, 4);
    m_codeField->setReadOnly(!isEntering);
    m_checkingDots->setAccessibleName(i18nc("@info:status", "Checking the code"));
    m_checkingDots->setVisible(isChecking);
    m_problemText->setText(problemText(m_prompt));
    m_problemText->setVisible(!isChecking);
    m_okButton->setText(i18nc("@action:button", "OK"));
    updateOkButton();

    m_failureIcon->setAccessibleName(i18nc("@info accessible name of an icon", "Error"));
    m_failureText->setText(m_prompt.problem == Problem::None ? i18nc("@info", "The request failed.")
                                                             : problemText(m_prompt));
    m_retryText->setText(retryText(m_prompt));
    m_retryText->setVisible(!m_retryText->text().isEmpty());
    m_closeButton->setText(i18nc("@action:button", "Close"));

    m_resendButton->setText(i18nc("@action:button", "Resend code"));
    m_resendButton->setVisible((isEntering || isChecking) && expires(m_prompt.method));
    m_resendButton->setEnabled(isEntering && m_prompt.canResend);
    m_refuseButton->setText(i18nc("@action:button refuse to sign", "Refuse"));
    m_refuseButton->setVisible(!isFailed);

    updateClock();
}

void CodeWindow::updateOkButton()
{
    m_okButton->setEnabled(m_prompt.phase == CodePrompt::Phase::EnterCode && !m_codeSent
                           && m_codeField->hasAcceptableInput());
}

/// Everything that depends on the time.
void CodeWindow::updateClock()
{
    m_countdownText->setText(Countdown::text(m_prompt.codeExpiresAt));

    const bool isWebsiteLogin = m_prompt.requesterIsBrowser && m_prompt.document.isEmpty();
    const auto hasWaited = [this](std::chrono::seconds time) {
        return m_prompt.startedAt.isValid()
            && m_prompt.startedAt.addDuration(time) <= QDateTime::currentDateTimeUtc();
    };
    if (hasWaited(AnafPatience)) {
        m_lateText->setText(i18nc("@info ANAF is the Romanian tax authority",
                                  "3 minutes have passed, and ANAF's website does not wait longer than that. If the page "
                                  "shows an error, reload it and try again."));
        m_lateNotice->setRole(KColorScheme::NeutralBackground);
    } else {
        // No warning, because ANAF is not one of them.
        m_lateText->setText(i18nc("@info", "Many websites wait only 30 seconds. If the page shows an error, refuse here "
                                           "and open it again."));
        m_lateNotice->setRole(KColorScheme::AlternateBackground);
    }
    m_lateNotice->setVisible(isWebsiteLogin && hasWaited(BrowserPatience)
                             && m_prompt.phase != CodePrompt::Phase::Failed);
}

void CodeWindow::updateColors()
{
    const QColor orange = KColorScheme(QPalette::Active, KColorScheme::Window).foreground(KColorScheme::NeutralText).color();
    m_countdownIcon->setIcon(KDE::icon(QStringLiteral("clock"), KIconColors(orange)));
}

void CodeWindow::submit()
{
    m_codeSent = true; // once is enough, however often Return is pressed
    updateOkButton();
    m_agent.submitCode(m_prompt.id, m_codeField->text());
}

void CodeWindow::resend()
{
    m_codeField->wipe(); // digits of the old code are of no use any more
    m_codeField->setFocus();
    m_agent.resendCode(m_prompt.id);
}

void CodeWindow::reject()
{
    m_agent.cancelPrompt(m_prompt.id);
}

void CodeWindow::changeEvent(QEvent *event)
{
    QDialog::changeEvent(event);
    if (event->type() == QEvent::LanguageChange)
        updateTexts();
    else if (event->type() == QEvent::PaletteChange)
        updateColors();
}

} // namespace vtoken
