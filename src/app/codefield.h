// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QLineEdit>

namespace vtoken {

/// The field for the code. It keeps digits and drops everything else, so a code
/// copied as "123 456" fits, too. A code of the wrong length gets a red border
/// and a tooltip that says so.
class CodeField : public QLineEdit
{
    Q_OBJECT

public:
    enum class Length { AtLeast, Exactly };

    explicit CodeField(QWidget *parent = nullptr);

    /// Other codes are not acceptable input.
    void setDigits(Length length, int count);

    /// Empties the field and forgets what was in it.
    void wipe();

protected:
    void changeEvent(QEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    class Validator;

    bool hasWrongLength() const { return !text().isEmpty() && !hasAcceptableInput(); }
    void updateToolTip();

    Validator *m_validator;
};

} // namespace vtoken
