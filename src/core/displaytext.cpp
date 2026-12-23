// SPDX-License-Identifier: GPL-3.0-or-later
#include "displaytext.h"

#include <string>

namespace vtoken {

QString displayText(const QString &raw, qsizetype limit)
{
    // Whole code points, so that no surrogate pair is cut in half.
    std::u32string text = raw.toStdU32String();
    std::erase_if(text, [](char32_t c) {
        switch (QChar::category(c)) {
        case QChar::Other_Control:
            return !QChar::isSpace(c); // a line break has to become a space
        case QChar::Other_Format: // includes everything that changes the direction of text
            return true;
        default:
            return false;
        }
    });
    text = QString::fromStdU32String(text).simplified().toStdU32String();
    if (qsizetype(text.size()) > limit) {
        const size_t tail = size_t(limit - 1) / 2;
        const size_t head = size_t(limit - 1) - tail;
        text.replace(head, text.size() - head - tail, U"…");
    }
    return QString::fromStdU32String(text);
}

} // namespace vtoken
