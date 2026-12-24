// SPDX-License-Identifier: GPL-3.0-or-later
//
// Reads a PDF as its bytes are, for the few things that Poppler does not tell
// or gets wrong. Nothing is repaired or guessed: what programs could understand
// in different ways is not understood here. The documents come from anywhere,
// so the time and memory that they can take are limited.
#pragma once

#include "pdfcipher.h"
#include "pdfvalue.h"

#include <map>
#include <optional>

namespace vtoken::sign {

/// The objects of a document. All functions may throw UnreadablePdf. For
/// documents with a password NSS has to be there.
class PdfStructure
{
public:
    enum class Extent {
        WholeDocument,
        /// The objects that were written last. The others seem not to be there,
        /// and nothing is decrypted.
        LastRevision,
    };

    /// The password is the one that opens the document, or empty.
    PdfStructure(const QByteArray &pdf, const QByteArray &password, Extent extent = Extent::WholeDocument);

    const PdfValue &trailer() const { return m_trailer; }
    /// Where the last cross-reference section begins.
    qint64 lastSection() const { return m_lastSection; }

    bool isEncrypted() const { return !m_trailer["Encrypt"].isNull(); }

    /// Reads the file from this position on. Throws if there is no such one.
    PdfScanner scannerAt(qint64 position) const;

    /// The objects that are not packed into streams.
    std::vector<PdfReference> unpackedObjects() const;

    /// Whether other objects are packed into the one with this number.
    bool isPacket(int number) const;

    /// Null if there is no such object. Throws if it is a stream.
    PdfValue object(PdfReference wanted) const;
    /// The object that a reference refers to, or any other value as it is.
    PdfValue resolve(const PdfValue &value) const;

    /// Throws unless every object is where the cross-reference says. Otherwise
    /// some programs would look for the objects themselves, and find others.
    void checkPlaces() const;
    /// An object, or the dictionary of a stream. Throws unless all programs find
    /// it, and find the same data in the stream and the same strings.
    PdfValue checkedObject(PdfReference wanted) const;

    /// What a string says, wherever it is in the document.
    QString toString(const PdfValue &string) const;
    /// The text of a value, in which no string is encrypted.
    QByteArray decryptedText(const PdfValue &value) const;

    /// The document with one more revision, in which the object is this value.
    /// Strings in it are encrypted here if the document is.
    QByteArray withObject(PdfReference object, const QByteArray &value) const;

private:
    struct Entry {
        enum Kind : quint8 { Unknown, Free, InFile, InStream } kind = Unknown;
        /// Only new programs read the streams of cross-reference tables.
        enum Audience : quint8 { Everybody, Undecided, NewPrograms } audience = Everybody;
        int section = 0;       ///< the last one that mentions the object
        int detail = 0;        ///< the generation, or the index in the stream
        qint64 position = 0;   ///< in the file, or the number of the stream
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
    PdfValue readTable(PdfScanner &scanner);
    PdfValue readTableStream(qint64 position);
    void mention(int number);
    void add(int number, const Entry &entry);
    bool isUsed(int number) const;

    void checkEncryption() const;
    PdfCipher readCipher(const QByteArray &password) const;

    Object readObject(qint64 position) const;
    std::optional<Object> find(int number) const;
    QByteArrayView streamData(const Object &object) const;
    void checkStream(const Object &object) const;
    void checkStrings(const PdfValue &value) const;
    QByteArray decryptedString(const PdfValue &string) const;
    QByteArray readStream(const Object &object) const;
    const ObjectStream &objectStream(int number) const;
    ObjectStream readObjectStream(int number) const;
    PdfScanner packedObject(int number, const Entry &entry) const;

    const QByteArray m_pdf;
    qint64 m_lastSection = 0;
    int m_sections = 0; ///< how many have been read
    bool m_usesTableStreams = false;
    bool m_isForNewPrograms = false; ///< what is being read right now
    PdfValue m_trailer;
    std::vector<PdfValue> m_allTrailers;
    std::optional<PdfCipher> m_cipher; ///< if the document is encrypted
    std::vector<Entry> m_entries; ///< the index is the object's number

    mutable std::map<int, ObjectStream> m_objectStreams;
    mutable PdfLimits m_limits;
    mutable int m_openStreams = 0; ///< that are being read right now
};

} // namespace vtoken::sign
