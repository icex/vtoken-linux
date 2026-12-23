// SPDX-License-Identifier: GPL-3.0-or-later
#include "codefield.h"

#include "widgets.h"

#include <KColorScheme>
#include <KLocalizedString>

#include <QEvent>
#include <QKeyEvent>
#include <QPainter>
#include <QToolTip>
#include <QValidator>

namespace vtoken {

class CodeField::Validator : public QValidator
{
public:
    using QValidator::QValidator;

    Length length = Length::AtLeast;
    int count = 1;

    /// Removes what is not a digit instead of rejecting the whole input, which
    /// is what makes pasting "123 456" work.
    State validate(QString &input, int &cursor) const override
    {
        QString digits;
        int newCursor = cursor;
        for (qsizetype i = 0; i < input.size(); ++i) {
            const QChar c = input.at(i);
            if (c >= u'0' && c <= u'9')
                digits += c;
            else if (i < cursor)
                --newCursor;
        }
        input = digits;
        cursor = newCursor;
        const bool isTooLong = length == Length::Exactly && digits.size() > count;
        return digits.size() < count || isTooLong ? Intermediate : Acceptable;
    }
};

CodeField::CodeField(QWidget *parent)
    : QLineEdit(parent)
    , m_validator(new Validator(this))
{
    setValidator(m_validator);
    setAlignment(Qt::AlignCenter);
    setFixedSize(120, 40);
    setTextSize(this, 18);
    // Input methods must not learn the code.
    setInputMethodHints(Qt::ImhDigitsOnly | Qt::ImhSensitiveData | Qt::ImhNoPredictiveText);
    connect(this, &QLineEdit::textChanged, this, &CodeField::updateToolTip);
}

void CodeField::setDigits(Length length, int count)
{
    m_validator->length = length;
    m_validator->count = count;
    updateToolTip();
    update();
}

void CodeField::wipe()
{
    setText(QString()); // unlike clear(), this also empties the undo history
}

void CodeField::updateToolTip()
{
    if (!hasWrongLength()) {
        setToolTip({});
    } else if (m_validator->length == Length::Exactly) {
        setToolTip(i18ncp("@info:tooltip", "The code has %1 digit.", "The code has %1 digits.", m_validator->count));
    } else {
        setToolTip(i18ncp("@info:tooltip", "The code has at least %1 digit.", "The code has at least %1 digits.",
                          m_validator->count));
    }
}

void CodeField::changeEvent(QEvent *event)
{
    QLineEdit::changeEvent(event);
    if (event->type() == QEvent::LanguageChange)
        updateToolTip();
}

void CodeField::keyPressEvent(QKeyEvent *event)
{
    QLineEdit::keyPressEvent(event);
    // Return does nothing while the length is wrong. Say why.
    if (hasWrongLength() && (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter))
        QToolTip::showText(mapToGlobal(rect().bottomLeft()), toolTip(), this);
}

void CodeField::paintEvent(QPaintEvent *event)
{
    QLineEdit::paintEvent(event);
    if (!hasWrongLength())
        return;
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(KColorScheme(QPalette::Active).foreground(KColorScheme::NegativeText), 2));
    painter.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), 5, 5);
}

} // namespace vtoken
