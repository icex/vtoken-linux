// SPDX-License-Identifier: GPL-3.0-or-later
//
// The values that a PDF consists of, read from their text.
#pragma once

#include <QByteArray>
#include <QByteArrayView>
#include <QString>

#include <stdexcept>
#include <vector>

namespace vtoken::sign {

/// Something in the document is damaged, or of a kind that is not supported
/// here.
class UnreadablePdf : public std::runtime_error
{
    using std::runtime_error::runtime_error;
};

struct PdfReference {
    int number = 0;
    int generation = 0;
    auto operator<=>(const PdfReference &) const = default;
};

/// A value, and its text in the document. The text belongs to the PdfStructure
/// that the value comes from.
struct PdfValue {
    enum class Kind { Null, Boolean, Number, String, Name, Array, Dictionary, Reference };

    Kind kind = Kind::Null;
    QByteArrayView text;          ///< empty if the document has no such value at all
    PdfReference reference;       ///< or of a string: the object with whose key it is encrypted, if it is
    std::vector<PdfValue> items;  ///< of an array or a dictionary
    std::vector<QByteArray> keys; ///< of a dictionary, one for each item
    bool isStream = false;        ///< the dictionary of one; only checkedObject() finds out

    bool isNull() const { return kind == Kind::Null; }
    /// Even if its value is null.
    bool hasKey(QByteArrayView key) const;
    /// The value that a dictionary has for the key, or null. Throws
    /// UnreadablePdf if it has two that are not the same.
    const PdfValue &operator[](QByteArrayView key) const;
    bool isName(QByteArrayView name) const;
    /// Without the slash. Empty if this is not a name.
    QByteArray toName() const;
    /// Throws UnreadablePdf if this is not a whole number.
    qint64 toInteger() const;
    /// What is in a string, as it is in the file. Empty if this is not one.
    QByteArray toBytes() const;
    /// The same as a text. PdfStructure::toString() also decrypts it.
    QString toString() const;
};

/// Texts are in one of several encodings.
QString fromPdfText(const QByteArray &text);

/// How much of a document may be read, however often. Real ones do not come
/// close to it, but others could keep us busy for hours.
class PdfLimits
{
public:
    /// These throw UnreadablePdf when it is too much.
    void countValue();
    void countBytes(qsizetype count);
    void countUnpacked(qsizetype count);

private:
    int m_values = 3'000'000;
    qsizetype m_bytes = 1024 * 1024 * 1024;
    qsizetype m_unpacked = 256 * 1024 * 1024;
};

/// Reads words and values from a text, one after the other. Comments may only
/// be inside of values: between them, not all programs expect any.
class PdfScanner
{
public:
    PdfScanner(QByteArrayView text, qsizetype position, PdfLimits &limits);

    qsizetype position() const { return m_position; }

    /// Skips this word if it comes next.
    bool accept(QByteArrayView word);
    void expect(QByteArrayView word);
    /// A number that consists of nothing but digits.
    qint64 readDigits();
    /// So many bytes, whatever they are, or fewer at the end.
    QByteArrayView take(qsizetype count);
    /// Up to the next space or character with a meaning.
    QByteArrayView readWord();
    /// The end of this line, with nothing but blanks before it.
    void skipLineEnd();
    void skipSpace();
    void skipSpaceAndComments();
    PdfValue readValue();

private:
    QByteArrayView rest() const { return m_text.sliced(m_position); }
    void moveTo(qsizetype position);

    PdfValue readValue(int depth);
    bool acceptSign(QByteArrayView sign);
    QByteArray readName();
    void skipString();
    void skipHexadecimalString();
    void readSimpleValue(PdfValue &value);

    const QByteArrayView m_text;
    qsizetype m_position;
    PdfLimits &m_limits;
};

bool isPdfSpace(char character);
bool isPdfDigit(char character);

} // namespace vtoken::sign
