// SPDX-License-Identifier: GPL-3.0-or-later
//
// Reads a PDF as its bytes are, for the few things that Poppler does not tell
// or gets wrong. Nothing is repaired, guessed or decrypted. The documents come
// from anywhere, so the time and memory that they can take are limited.
#pragma once

#include <QByteArray>
#include <QByteArrayView>
#include <QString>

#include <map>
#include <stdexcept>
#include <vector>

namespace vtoken::sign {

/// Something in the document is damaged, encrypted, or of a kind that is not
/// supported here.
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
    PdfReference reference;
    std::vector<PdfValue> items;  ///< of an array or a dictionary
    std::vector<QByteArray> keys; ///< of a dictionary, one for each item

    bool isNull() const { return kind == Kind::Null; }
    /// The value that a dictionary has for the key, or null. Throws
    /// UnreadablePdf if it has several.
    const PdfValue &operator[](QByteArrayView key) const;
    bool isName(QByteArrayView name) const;
    /// Throws UnreadablePdf if this is not a whole number.
    qint64 toInteger() const;
    /// The text that a string stands for. Of no use if the document is
    /// encrypted.
    QString toString() const;
};

/// The objects of a document. All functions may throw UnreadablePdf.
class PdfStructure
{
public:
    enum class Extent {
        WholeDocument,
        LastRevision, ///< the objects that were written last; the others seem not to be there
    };

    explicit PdfStructure(const QByteArray &pdf, Extent extent = Extent::WholeDocument);

    const PdfValue &trailer() const { return m_trailer; }
    bool isEncrypted() const { return !m_trailer["Encrypt"].isNull(); }

    /// The objects that are not packed into streams.
    std::vector<PdfReference> unpackedObjects() const;

    /// Null if there is no such object. Throws if it is a stream.
    PdfValue object(PdfReference wanted) const;
    /// The object that a reference refers to, or any other value as it is.
    PdfValue resolve(const PdfValue &value) const;

    /// The document with one more revision, in which the object is this value.
    QByteArray withObject(PdfReference object, const QByteArray &value) const;

private:
    struct Entry {
        enum Kind : quint8 { Unknown, Free, InFile, InStream } kind = Unknown;
        int detail = 0;      ///< the generation, or the index in the stream
        qint64 position = 0; ///< in the file, or the number of the stream
    };
    struct Object {
        PdfReference id;
        PdfValue value;
        qsizetype data = -1; ///< where the data of a stream begin
    };
    struct ObjectStream {
        QByteArray data;
        std::vector<std::pair<int, qsizetype>> objects; ///< number and position
    };

    PdfValue readSection(qint64 position);
    PdfValue readTable(qsizetype position);
    PdfValue readTableStream(qint64 position);
    void add(int number, const Entry &entry);

    Object readObject(qint64 position) const;
    QByteArray readStream(const Object &object) const;
    const ObjectStream &objectStream(int number) const;
    void checkPosition(qint64 position) const;
    void countValue() const;

    const QByteArray m_pdf;
    qint64 m_lastSection = 0;
    bool m_usesTableStreams = false;
    PdfValue m_trailer;
    std::vector<Entry> m_entries; ///< the index is the object's number

    mutable std::map<int, ObjectStream> m_objectStreams;
    mutable int m_valuesLeft;
    mutable qsizetype m_unpackedLeft;
    mutable int m_openStreams = 0; ///< that are being read right now
};

} // namespace vtoken::sign
