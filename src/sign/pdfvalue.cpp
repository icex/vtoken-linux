// SPDX-License-Identifier: GPL-3.0-or-later
#include "pdfvalue.h"

#include <QStringDecoder>

#include <algorithm>
#include <cctype>
#include <cstring>

namespace vtoken::sign {

namespace {

constexpr int DeepestNesting = 100;

bool isRegular(char character)
{
    return !isPdfSpace(character) && !std::strchr("()<>[]{}/%", character);
}

/// Such as 12, -0.5, +3. or .25.
bool isNumber(QByteArrayView word)
{
    if (word.startsWith('+') || word.startsWith('-'))
        word = word.sliced(1);
    const auto digits = std::ranges::count_if(word, isPdfDigit);
    return digits > 0 && word.size() - digits == word.count('.') && word.count('.') <= 1;
}

/// What is between the brackets of a string, without escapes.
QByteArray stringContent(QByteArrayView text)
{
    const QByteArrayView inner = text.sliced(1).chopped(1);
    // A last digit that is missing is 0.
    if (text.startsWith('<')) {
        QByteArray digits;
        std::ranges::copy_if(inner, std::back_inserter(digits), [](char character) { return !isPdfSpace(character); });
        return QByteArray::fromHex(digits.size() % 2 == 0 ? digits : digits + '0');
    }

    QByteArray result;
    for (qsizetype index = 0; index < inner.size(); ++index) {
        if (inner[index] != '\\') {
            result += inner[index];
            continue;
        }
        const auto isOctal = [&](qsizetype at) { return at < inner.size() && inner[at] >= '0' && inner[at] <= '7'; };
        if (isOctal(++index)) {
            int code = inner[index] - '0';
            for (int digits = 1; digits < 3 && isOctal(index + 1); ++digits)
                code = code * 8 + inner[++index] - '0';
            result += char(code);
        } else if (inner[index] == '\n' || inner[index] == '\r') {
            // The line goes on.
            if (inner[index] == '\r' && inner.sliced(index + 1).startsWith('\n'))
                ++index;
        } else {
            constexpr QByteArrayView names("nrtbf");
            const qsizetype known = names.indexOf(inner[index]);
            result += known < 0 ? inner[index] : "\n\r\t\b\f"[known];
        }
    }
    return result;
}

/// The 8-bit encoding of PDF is Latin-1, except here.
QChar fromPdfEncoding(char character)
{
    constexpr char16_t from18[] = u"\u02d8\u02c7\u02c6\u02d9\u02dd\u02db\u02da\u02dc";
    constexpr char16_t from80[] = u"\u2022\u2020\u2021\u2026\u2014\u2013\u0192\u2044\u2039\u203a\u2212\u2030\u201e"
                                  u"\u201c\u201d\u2018\u2019\u201a\u2122\ufb01\ufb02\u0141\u0152\u0160\u0178\u017d"
                                  u"\u0131\u0142\u0153\u0161\u017e\ufffd\u20ac";
    const int code = uchar(character);
    if (code >= 0x18 && code <= 0x1f)
        return from18[code - 0x18];
    if (code >= 0x80 && code <= 0xa0)
        return from80[code - 0x80];
    return QChar(code);
}

} // namespace

bool isPdfSpace(char character)
{
    return character == ' ' || character == '\n' || character == '\r' || character == '\t' || character == '\f'
        || character == '\0';
}

bool isPdfDigit(char character)
{
    return character >= '0' && character <= '9';
}

bool PdfValue::hasKey(QByteArrayView key) const
{
    return std::ranges::find(keys, key) != keys.end();
}

const PdfValue &PdfValue::operator[](QByteArrayView key) const
{
    static const PdfValue none;
    const auto found = std::ranges::find(keys, key);
    if (found == keys.end())
        return none;
    const PdfValue &value = items[size_t(found - keys.begin())];
    for (auto other = std::find(found + 1, keys.end(), key); other != keys.end();
         other = std::find(other + 1, keys.end(), key)) {
        if (items[size_t(other - keys.begin())].text != value.text)
            throw UnreadablePdf("two values for the same key");
    }
    return value;
}

bool PdfValue::isName(QByteArrayView name) const
{
    return kind == Kind::Name && toName() == name;
}

QByteArray PdfValue::toName() const
{
    return kind == Kind::Name ? QByteArray::fromPercentEncoding(text.sliced(1).toByteArray(), '#') : QByteArray();
}

qint64 PdfValue::toInteger() const
{
    bool isValid = false;
    const qint64 number = kind == Kind::Number ? text.toLongLong(&isValid) : 0;
    if (!isValid)
        throw UnreadablePdf("no whole number where it should be");
    return number;
}

QByteArray PdfValue::toBytes() const
{
    return kind == Kind::String ? stringContent(text) : QByteArray();
}

QString PdfValue::toString() const
{
    return fromPdfText(toBytes());
}

QString fromPdfText(const QByteArray &text)
{
    if (text.startsWith("\xfe\xff"))
        return QStringDecoder(QStringDecoder::Utf16BE)(text.sliced(2));
    if (text.startsWith("\xef\xbb\xbf"))
        return QString::fromUtf8(text.sliced(3));
    QString result;
    for (const char character : text)
        result += fromPdfEncoding(character);
    return result;
}

void PdfLimits::countValue()
{
    if (--m_values < 0)
        throw UnreadablePdf("too many values");
}

void PdfLimits::countBytes(qsizetype count)
{
    m_bytes -= count;
    if (m_bytes < 0)
        throw UnreadablePdf("too much to read");
}

void PdfLimits::countUnpacked(qsizetype count)
{
    m_unpacked -= count;
    if (m_unpacked < 0)
        throw UnreadablePdf("too much to unpack");
}

PdfScanner::PdfScanner(QByteArrayView text, qsizetype position, PdfLimits &limits)
    : m_text(text), m_position(position), m_limits(limits)
{
}

bool PdfScanner::accept(QByteArrayView word)
{
    const qsizetype start = m_position;
    skipSpace();
    if (readWord() == word)
        return true;
    m_position = start;
    return false;
}

void PdfScanner::expect(QByteArrayView word)
{
    if (!accept(word))
        throw UnreadablePdf("no \"" + word.toByteArray().toStdString() + "\" where it should be");
}

qint64 PdfScanner::readDigits()
{
    skipSpace();
    const QByteArrayView word = readWord();
    bool isValid = false;
    const qint64 number = word.toLongLong(&isValid);
    if (!isValid || !std::ranges::all_of(word, isPdfDigit))
        throw UnreadablePdf("no number where it should be");
    return number;
}

QByteArrayView PdfScanner::take(qsizetype count)
{
    const QByteArrayView taken = rest().first(std::min(count, rest().size()));
    moveTo(m_position + taken.size());
    return taken;
}

void PdfScanner::skipLineEnd()
{
    qsizetype end = m_position;
    while (end < m_text.size() && m_text[end] == ' ')
        ++end;
    const QByteArrayView next = m_text.sliced(end);
    if (!next.startsWith('\n') && !next.startsWith('\r'))
        throw UnreadablePdf("something else at the end of a line");
    moveTo(end + (next.startsWith("\r\n") ? 2 : 1));
}

PdfValue PdfScanner::readValue()
{
    return readValue(0);
}

void PdfScanner::moveTo(qsizetype position)
{
    m_limits.countBytes(position - m_position);
    m_position = position;
}

void PdfScanner::skipSpace()
{
    qsizetype end = m_position;
    while (end < m_text.size() && isPdfSpace(m_text[end]))
        ++end;
    moveTo(end);
}

void PdfScanner::skipSpaceAndComments()
{
    skipSpace();
    while (rest().startsWith('%')) {
        qsizetype end = m_position;
        while (end < m_text.size() && m_text[end] != '\n' && m_text[end] != '\r')
            ++end;
        moveTo(end);
        skipSpace();
    }
}

QByteArrayView PdfScanner::readWord()
{
    const qsizetype start = m_position;
    qsizetype end = start;
    while (end < m_text.size() && isRegular(m_text[end]))
        ++end;
    moveTo(end);
    return m_text.sliced(start, end - start);
}

PdfValue PdfScanner::readValue(int depth)
{
    m_limits.countValue();
    if (depth > DeepestNesting)
        throw UnreadablePdf("values that are nested too deeply");
    skipSpaceAndComments();
    PdfValue value;
    const qsizetype start = m_position;
    if (acceptSign("<<")) {
        value.kind = PdfValue::Kind::Dictionary;
        while (!acceptSign(">>")) {
            value.keys.push_back(readName());
            value.items.push_back(readValue(depth + 1));
        }
    } else if (acceptSign("[")) {
        value.kind = PdfValue::Kind::Array;
        while (!acceptSign("]"))
            value.items.push_back(readValue(depth + 1));
    } else if (rest().startsWith('/')) {
        value.kind = PdfValue::Kind::Name;
        readName();
    } else if (rest().startsWith('(')) {
        value.kind = PdfValue::Kind::String;
        skipString();
    } else if (rest().startsWith('<')) {
        value.kind = PdfValue::Kind::String;
        skipHexadecimalString();
    } else {
        readSimpleValue(value);
    }
    value.text = m_text.sliced(start, m_position - start);
    return value;
}

/// Brackets need no space around them.
bool PdfScanner::acceptSign(QByteArrayView sign)
{
    skipSpaceAndComments();
    if (!rest().startsWith(sign))
        return false;
    moveTo(m_position + sign.size());
    return true;
}

/// Returns it without the slash, and with "#20" and the like replaced.
QByteArray PdfScanner::readName()
{
    if (!acceptSign("/"))
        throw UnreadablePdf("no name where it should be");
    // Directly after the slash: a name can be empty.
    return QByteArray::fromPercentEncoding(readWord().toByteArray(), '#');
}

void PdfScanner::skipString()
{
    qsizetype end = m_position;
    int open = 0;
    do {
        if (end >= m_text.size())
            throw UnreadablePdf("a string without end");
        const char character = m_text[end++];
        if (character == '\\')
            ++end;
        else if (character == '(')
            ++open;
        else if (character == ')')
            --open;
    } while (open > 0);
    moveTo(end);
}

void PdfScanner::skipHexadecimalString()
{
    qsizetype end = m_position + 1;
    while (end < m_text.size() && (isPdfSpace(m_text[end]) || std::isxdigit(uchar(m_text[end]))))
        ++end;
    if (end >= m_text.size() || m_text[end] != '>')
        throw UnreadablePdf("a damaged string");
    moveTo(end + 1);
}

void PdfScanner::readSimpleValue(PdfValue &value)
{
    const QByteArrayView word = readWord();
    if (word == "null")
        return;
    if (word == "true" || word == "false") {
        value.kind = PdfValue::Kind::Boolean;
        return;
    }
    if (!isNumber(word))
        throw UnreadablePdf("no value where it should be");
    value.kind = PdfValue::Kind::Number;

    // It may be the beginning of a reference, such as "12 0 R".
    const qsizetype end = m_position;
    skipSpaceAndComments();
    const QByteArrayView next = readWord();
    skipSpaceAndComments();
    if (!next.isEmpty() && std::ranges::all_of(word, isPdfDigit) && std::ranges::all_of(next, isPdfDigit)
        && readWord() == "R") {
        bool isValid[2];
        value.kind = PdfValue::Kind::Reference;
        value.reference = {word.toInt(&isValid[0]), next.toInt(&isValid[1])};
        if (!isValid[0] || !isValid[1] || value.reference.number == 0)
            throw UnreadablePdf("a reference to an impossible object");
    } else {
        m_position = end;
    }
}

} // namespace vtoken::sign
