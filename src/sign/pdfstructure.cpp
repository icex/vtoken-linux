// SPDX-License-Identifier: GPL-3.0-or-later
#include "pdfstructure.h"

#include <QScopeGuard>
#include <QScopedValueRollback>

#include <algorithm>
#include <cstdlib>
#include <ranges>
#include <set>
#include <utility>

#include <zlib.h>

namespace vtoken::sign {

namespace {

constexpr qint64 HighestObjectNumber = 8'388'607; // the limit in the PDF standard
constexpr int MostOpenStreams = 100;

/// The short names are for pictures in the contents of a page, but programs also
/// know them elsewhere.
constexpr const char *UsualFilters[] = {
    "ASCII85Decode", "ASCIIHexDecode", "CCITTFaxDecode", "DCTDecode",   "FlateDecode",
    "JBIG2Decode",   "JPXDecode",      "LZWDecode",      "RunLengthDecode",
    "A85",           "AHx",            "CCF",            "DCT",         "Fl",
    "LZW",           "RL",
};

/// Short names, too, but for keys. If there are both, it depends on the program
/// which one counts. "F" can also mean that the data is in another file.
constexpr const char *ShortKeys[] = {"BPC", "CS", "D", "DP", "F", "H", "I", "IM", "W"};

int toObjectNumber(qint64 number)
{
    if (number < 0 || number > HighestObjectNumber)
        throw UnreadablePdf("an impossible object number");
    return int(number);
}

int toGeneration(qint64 number)
{
    constexpr qint64 Highest = 65535;
    if (number < 0 || number > Highest)
        throw UnreadablePdf("an impossible generation");
    return int(number);
}

/// A position in the file, which is a plain number.
qint64 toPosition(const PdfValue &value)
{
    if (!std::ranges::all_of(value.text, isPdfDigit))
        throw UnreadablePdf("no position where it should be");
    return value.toInteger();
}

/// Such as "0000000017 00000 n". Many programs calculate where a row is, so
/// this has to have the right size.
struct TableRow {
    qint64 position;
    qint64 generation;
    bool isUsed;
};

TableRow readRow(QByteArrayView text)
{
    constexpr QByteArrayView pattern("0000000000 00000 n");
    const auto fits = [](char character, char expected) {
        return expected == '0' ? isPdfDigit(character)
            : expected == 'n'  ? character == 'n' || character == 'f'
                               : character == expected;
    };
    if (text.size() != pattern.size() || !std::ranges::equal(text, pattern, fits))
        throw UnreadablePdf("a damaged cross-reference table");
    return {text.first(10).toLongLong(), text.sliced(11, 5).toLongLong(), text.endsWith('n')};
}

QByteArray inflated(QByteArrayView data, PdfLimits &limits)
{
    z_stream stream{};
    if (inflateInit(&stream) != Z_OK)
        throw UnreadablePdf("zlib cannot be used");
    const auto end = qScopeGuard([&stream] { inflateEnd(&stream); });
    stream.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(data.data()));
    stream.avail_in = uInt(data.size());

    QByteArray result;
    std::vector<char> piece(64 * 1024);
    int status = Z_OK;
    while (status == Z_OK) {
        stream.next_out = reinterpret_cast<Bytef *>(piece.data());
        stream.avail_out = uInt(piece.size());
        status = inflate(&stream, Z_NO_FLUSH);
        const auto size = qsizetype(piece.size() - stream.avail_out);
        limits.countUnpacked(size);
        result.append(piece.data(), size);
    }
    if (status != Z_STREAM_END)
        throw UnreadablePdf("compressed data are damaged");
    return result;
}

/// Undoes what makes tables easier to compress: each row, of so many bytes,
/// only has the differences from the bytes to its left and above it.
QByteArray withoutPngFilter(const QByteArray &data, qsizetype rowSize)
{
    if (rowSize < 1 || rowSize >= data.size() || data.size() % (rowSize + 1) != 0)
        throw UnreadablePdf("a table of impossible size");
    QByteArray result;
    result.reserve(data.size());
    QByteArray above(rowSize, '\0');
    for (qsizetype start = 0; start < data.size(); start += rowSize + 1) {
        const char filter = data[start];
        QByteArray row = data.sliced(start + 1, rowSize);
        for (qsizetype index = 0; index < rowSize; ++index) {
            const auto left = index > 0 ? uchar(row[index - 1]) : 0;
            const auto up = uchar(above[index]);
            const auto corner = index > 0 ? uchar(above[index - 1]) : 0;
            int expected = 0;
            switch (filter) {
            case 0:
                break;
            case 1:
                expected = left;
                break;
            case 2:
                expected = up;
                break;
            case 3:
                expected = (left + up) / 2;
                break;
            case 4: {
                const int toLeft = std::abs(up - corner);
                const int toUp = std::abs(left - corner);
                const int toCorner = std::abs(left + up - 2 * corner);
                expected = toLeft <= toUp && toLeft <= toCorner ? left : toUp <= toCorner ? up : corner;
                break;
            }
            default:
                throw UnreadablePdf("a table of unknown kind");
            }
            row[index] = char(uchar(row[index]) + expected);
        }
        result += row;
        above = row;
    }
    return result;
}

/// Calls the function for every string in the value, in their order.
template <typename Value, typename Function>
void forEachString(Value &value, const Function &function)
{
    if (value.kind == PdfValue::Kind::String)
        function(value);
    for (Value &item : value.items)
        forEachString(item, function);
}

bool hasReference(const PdfValue &value)
{
    return value.kind == PdfValue::Kind::Reference || std::ranges::any_of(value.items, hasReference);
}

/// The text of the value with other strings.
template <typename Function>
QByteArray withStrings(const PdfValue &value, const Function &convert)
{
    QByteArray result;
    const char *end = value.text.begin();
    forEachString(value, [&](const PdfValue &string) {
        result.append(end, string.text.begin() - end);
        result += '<' + convert(string).toHex() + '>';
        end = string.text.end();
    });
    return result.append(end, value.text.end() - end);
}

/// Signatures are not encrypted, but it depends on the program what it takes
/// for one.
void checkForSignatures(const PdfValue &value)
{
    if (value["Contents"].kind == PdfValue::Kind::String)
        throw UnreadablePdf("a string that could be encrypted or not");
    std::ranges::for_each(value.items, checkForSignatures);
}

/// The first string at /ID, which belongs to the key.
QByteArray firstId(const PdfValue &trailer)
{
    const PdfValue &id = trailer["ID"];
    if (id.isNull())
        return {};
    if (id.kind != PdfValue::Kind::Array || id.items.empty() || id.items.front().kind != PdfValue::Kind::String)
        throw UnreadablePdf("an unusual identifier of the document");
    return id.items.front().toBytes();
}

} // namespace

PdfStructure::PdfStructure(const QByteArray &pdf, const QByteArray &password, Extent extent) : m_pdf(pdf)
{
    constexpr QByteArrayView start("startxref");
    const qsizetype found = m_pdf.lastIndexOf(start);
    if (found < 0)
        throw UnreadablePdf("no cross-reference section");
    m_lastSection = scannerAt(found + start.size()).readDigits();

    m_trailer = readSection(m_lastSection);
    const qint64 size = m_trailer["Size"].toInteger();
    if (size < 0 || size > HighestObjectNumber + 1)
        throw UnreadablePdf("an impossible number of objects");
    if (extent == Extent::LastRevision)
        return;

    // Programs do not look further for an object if the last section says that
    // there are not so many. But they would after signing.
    const size_t known = std::max(size_t(size), m_entries.size());
    std::set<qint64> seen{m_lastSection};
    for (PdfValue trailer = m_trailer; !trailer["Prev"].isNull();) {
        const qint64 position = toPosition(trailer["Prev"]);
        if (!seen.insert(position).second)
            throw UnreadablePdf("cross-reference sections in a circle");
        trailer = readSection(position);
    }
    for (size_t number = known; number < m_entries.size(); ++number) {
        if (isUsed(int(number)))
            throw UnreadablePdf("more objects than the last section knows of");
    }
    checkEncryption();
    if (isEncrypted())
        m_cipher.emplace(readCipher(password));
}

/// Throws unless all revisions are encrypted in the same way, if at all.
void PdfStructure::checkEncryption() const
{
    const auto isSame = [](const PdfValue &one, const PdfValue &other) {
        return one.kind == other.kind && one.reference == other.reference
            && (one.isNull() || one.kind == PdfValue::Kind::Reference || one.text == other.text);
    };
    for (const PdfValue &trailer : m_allTrailers) {
        const PdfValue &encryption = trailer["Encrypt"];
        // In files for the web the older section can be without all of this.
        const bool isIncomplete = trailer["Root"].isNull();
        if (!(isIncomplete && encryption.isNull()) && !isSame(encryption, m_trailer["Encrypt"]))
            throw UnreadablePdf("revisions with different encryption");
        if (isEncrypted() && !(isIncomplete && trailer["ID"].isNull()) && firstId(trailer) != firstId(m_trailer))
            throw UnreadablePdf("revisions with different identifiers");
    }
}

PdfCipher PdfStructure::readCipher(const QByteArray &password) const
{
    const PdfValue &place = m_trailer["Encrypt"];
    if (place.kind == PdfValue::Kind::Reference)
        checkedObject(place.reference);
    const PdfValue encryption = resolve(place);
    // Some programs would read what is there without decrypting it, and then
    // use it like that wherever else it is needed.
    if (hasReference(encryption))
        throw UnreadablePdf("an encryption that is described in several objects");
    return PdfCipher(encryption, firstId(m_trailer), password);
}

/// Adds the objects of a section of the cross-reference, and returns its
/// trailer.
PdfValue PdfStructure::readSection(qint64 position)
{
    ++m_sections;
    PdfScanner scanner = scannerAt(position);
    const bool isTable = scanner.accept("xref");
    if (position == m_lastSection)
        m_usesTableStreams = !isTable;
    return isTable ? readTable(scanner) : readTableStream(position);
}

PdfValue PdfStructure::readTable(PdfScanner &scanner)
{
    std::vector<int> freeNumbers;
    while (!scanner.accept("trailer")) {
        const int first = toObjectNumber(scanner.readDigits());
        const qint64 count = scanner.readDigits();
        scanner.skipLineEnd();
        for (qint64 index = 0; index < count; ++index) {
            m_limits.countValue();
            const int number = toObjectNumber(first + index);
            const TableRow row = readRow(scanner.take(18));
            const bool isLast = index + 1 == count;
            const QByteArrayView end = scanner.take(isLast ? 1 : 2);
            if (isLast ? end.isEmpty() || !isPdfSpace(end[0]) : end != " \n" && end != " \r" && end != "\r\n")
                throw UnreadablePdf("a cross-reference table with rows of the wrong size");
            mention(number);
            // Some programs start to count with 1, and some readers know that.
            constexpr qint64 AlwaysFree = 65535;
            if (first == 1 && index == 0 && !row.isUsed && row.generation == AlwaysFree)
                throw UnreadablePdf("a cross-reference table that starts with the wrong number");
            // Nothing can be at the beginning of the file.
            if (row.isUsed && row.position > 0)
                add(number, {.kind = Entry::InFile, .detail = toGeneration(row.generation), .position = row.position});
            else
                freeNumbers.push_back(number);
        }
    }
    const PdfValue trailer = scanner.readValue();
    if (trailer.kind != PdfValue::Kind::Dictionary)
        throw UnreadablePdf("no trailer");
    m_allTrailers.push_back(trailer);
    // What is free here can be in this stream.
    if (const PdfValue &stream = trailer["XRefStm"]; !stream.isNull()) {
        const QScopedValueRollback audience(m_isForNewPrograms, true);
        ++m_sections;
        readTableStream(toPosition(stream));
    }
    for (const int number : freeNumbers)
        add(number, {.kind = Entry::Free});
    return trailer;
}

PdfValue PdfStructure::readTableStream(qint64 position)
{
    const Object object = readObject(position);
    const PdfValue &trailer = object.value;
    if (!trailer["Type"].isName("XRef"))
        throw UnreadablePdf("no cross-reference section where it should be");
    m_allTrailers.push_back(trailer);
    const QByteArray data = readStream(object);

    qsizetype widths[3];
    if (trailer["W"].items.size() != std::size(widths))
        throw UnreadablePdf("a cross-reference stream without the usual widths");
    for (size_t field = 0; field < std::size(widths); ++field) {
        widths[field] = trailer["W"].items[field].toInteger();
        if (widths[field] < 0 || widths[field] > 8)
            throw UnreadablePdf("a cross-reference stream with impossible widths");
    }

    std::vector<qint64> ranges;
    for (const PdfValue &limit : trailer["Index"].items)
        ranges.push_back(limit.toInteger());
    if (ranges.empty())
        ranges = {0, trailer["Size"].toInteger()};
    if (ranges.size() % 2 != 0)
        throw UnreadablePdf("a cross-reference stream with half a range");

    QByteArrayView rest = data;
    const auto readField = [&](size_t field, qint64 preset) {
        if (widths[field] == 0)
            return preset;
        quint64 value = 0;
        for (const char byte : rest.first(widths[field]))
            value = value << 8 | uchar(byte);
        rest = rest.sliced(widths[field]);
        return qint64(value);
    };
    const qsizetype entrySize = widths[0] + widths[1] + widths[2];
    for (size_t range = 0; range < ranges.size(); range += 2) {
        const int first = toObjectNumber(ranges[range]);
        for (qint64 index = 0; index < ranges[range + 1]; ++index) {
            m_limits.countValue();
            const int number = toObjectNumber(first + index);
            if (rest.size() < entrySize)
                throw UnreadablePdf("a cross-reference stream that is too short");
            const qint64 kind = readField(0, 1);
            const qint64 second = readField(1, 0);
            const qint64 third = readField(2, 0);
            mention(number);
            if (kind == 1 && second != 0)
                add(number, {.kind = Entry::InFile, .detail = toGeneration(third), .position = second});
            else if (kind == 2)
                add(number,
                    {.kind = Entry::InStream, .detail = toObjectNumber(third), .position = toObjectNumber(second)});
            else if (kind == 0 || kind == 1)
                add(number, {.kind = Entry::Free});
            else
                throw UnreadablePdf("a cross-reference stream with an entry of unknown kind");
        }
    }
    return trailer;
}

/// Programs take either the first or the last of two entries in one section.
void PdfStructure::mention(int number)
{
    if (size_t(number) >= m_entries.size())
        m_entries.resize(size_t(number) + 1);
    if (std::exchange(m_entries[size_t(number)].section, m_sections) == m_sections)
        throw UnreadablePdf("an object that a cross-reference section has twice");
}

/// Newer sections come first, and what they say counts.
void PdfStructure::add(int number, const Entry &entry)
{
    Entry &known = m_entries[size_t(number)];
    if (known.kind == Entry::Unknown) {
        const int section = known.section;
        known = entry;
        known.section = section;
        known.audience = m_isForNewPrograms ? Entry::Undecided : Entry::Everybody;
    } else if (known.audience == Entry::Undecided && !m_isForNewPrograms) {
        // This is what old programs go by.
        const bool isSame =
            known.kind == entry.kind && known.position == entry.position && known.detail == entry.detail;
        known.audience = isSame ? Entry::Everybody : Entry::NewPrograms;
    }
}

bool PdfStructure::isUsed(int number) const
{
    const Entry::Kind kind = m_entries[size_t(number)].kind;
    return kind == Entry::InFile || kind == Entry::InStream;
}

std::vector<PdfReference> PdfStructure::unpackedObjects() const
{
    std::vector<PdfReference> result;
    for (size_t number = 0; number < m_entries.size(); ++number) {
        if (m_entries[number].kind == Entry::InFile)
            result.push_back({int(number), m_entries[number].detail});
    }
    return result;
}

bool PdfStructure::isPacket(int number) const
{
    return std::ranges::any_of(m_entries, [number](const Entry &entry) {
        return entry.kind == Entry::InStream && entry.position == number;
    });
}

PdfValue PdfStructure::resolve(const PdfValue &value) const
{
    if (value.kind != PdfValue::Kind::Reference)
        return value;
    const PdfValue found = object(value.reference);
    if (found.kind == PdfValue::Kind::Reference)
        throw UnreadablePdf("a reference to a reference");
    return found;
}

PdfValue PdfStructure::object(PdfReference wanted) const
{
    const std::optional<Object> found = find(wanted.number);
    if (!found || found->id != wanted)
        return {};
    if (found->data >= 0)
        throw UnreadablePdf("a stream where it should not be");
    return found->value;
}

void PdfStructure::checkPlaces() const
{
    for (size_t number = 0; number < m_entries.size(); ++number) {
        const Entry &entry = m_entries[number];
        if (entry.kind == Entry::InStream)
            packedObject(int(number), entry);
        if (entry.kind != Entry::InFile)
            continue;
        PdfScanner scanner = scannerAt(entry.position);
        if (scanner.readDigits() != qint64(number) || scanner.readDigits() != entry.detail)
            throw UnreadablePdf("an object is not where it should be");
        scanner.expect("obj");
    }
}

PdfValue PdfStructure::checkedObject(PdfReference wanted) const
{
    const std::optional<Object> found = find(wanted.number);
    if (!found || m_entries[size_t(wanted.number)].audience != Entry::Everybody)
        throw UnreadablePdf("a reference to an object that not all programs find");
    if (found->id != wanted)
        throw UnreadablePdf("a reference to another generation of an object");
    PdfValue value = found->value;
    value.isStream = found->data >= 0;
    if (value.isStream)
        checkStream(*found);
    if (m_cipher)
        checkStrings(value);
    return value;
}

PdfScanner PdfStructure::scannerAt(qint64 position) const
{
    if (position < 0 || position >= m_pdf.size())
        throw UnreadablePdf("a position outside of the file");
    return PdfScanner(m_pdf, position, m_limits);
}

PdfStructure::Object PdfStructure::readObject(qint64 position) const
{
    PdfScanner scanner = scannerAt(position);
    Object object;
    object.id.number = toObjectNumber(scanner.readDigits());
    object.id.generation = toGeneration(scanner.readDigits());
    scanner.expect("obj");
    object.value = scanner.readValue();
    if (scanner.accept("stream")) {
        scanner.skipLineEnd();
        object.data = scanner.position();
    } else {
        scanner.expect("endobj");
    }
    if (m_cipher)
        forEachString(object.value, [&object](PdfValue &string) { string.reference = object.id; });
    return object;
}

/// Whatever its generation is.
std::optional<PdfStructure::Object> PdfStructure::find(int number) const
{
    if (size_t(number) >= m_entries.size() || !isUsed(number))
        return {};
    const Entry entry = m_entries[size_t(number)];
    if (entry.kind == Entry::InStream)
        return Object{{number, 0}, packedObject(number, entry).readValue()};
    const Object object = readObject(entry.position);
    if (object.id != PdfReference{number, entry.detail})
        throw UnreadablePdf("an object is not where it should be");
    return object;
}

/// As it is in the file. Throws if the stream ends earlier or later than it says.
QByteArrayView PdfStructure::streamData(const Object &object) const
{
    const qint64 length = resolve(object.value["Length"]).toInteger();
    if (object.data < 0 || length < 0 || length > m_pdf.size() - object.data)
        throw UnreadablePdf("a stream of impossible length");
    PdfScanner scanner(m_pdf, object.data + length, m_limits);
    scanner.expect("endstream");
    scanner.expect("endobj");
    return QByteArrayView(m_pdf).sliced(object.data, length);
}

/// Throws unless all programs find the same data in the stream.
void PdfStructure::checkStream(const Object &object) const
{
    const auto isUsual = [this](const PdfValue &value) {
        const PdfValue filter = resolve(value);
        return std::ranges::any_of(UsualFilters, [&](const char *name) { return filter.isName(name); });
    };

    const QByteArrayView data = streamData(object);
    if (m_cipher) {
        const PdfValue type = resolve(object.value["Type"]);
        if (type.isName("XRef"))
            throw UnreadablePdf("a stream that could be encrypted or not");
        // This is often not encrypted.
        if (!type.isName("Metadata"))
            m_cipher->check(object.id, data);
    }
    const PdfValue filter = resolve(object.value["Filter"]);
    const bool areUsual = filter.kind == PdfValue::Kind::Array ? std::ranges::all_of(filter.items, isUsual)
                                                               : filter.isNull() || isUsual(filter);
    if (!areUsual)
        throw UnreadablePdf("a stream that not all programs can unpack");

    const PdfValue parameters = resolve(object.value["DecodeParms"]);
    const auto hasShortDepth = [this](const PdfValue &value) { return resolve(value).hasKey("BPC"); };
    if (std::ranges::any_of(ShortKeys, [&](const char *key) { return object.value.hasKey(key); })
        || hasShortDepth(parameters) || std::ranges::any_of(parameters.items, hasShortDepth))
        throw UnreadablePdf("a stream with keys that programs understand in different ways");
}

/// Throws unless all programs can decrypt the strings and get the same.
void PdfStructure::checkStrings(const PdfValue &value) const
{
    if (value.kind == PdfValue::Kind::String && value.reference != PdfReference())
        m_cipher->checkString(value.reference, value.toBytes());
    // To some programs this is a part of what describes the encryption.
    if (value.hasKey("CF"))
        throw UnreadablePdf("a string that could be encrypted or not");
    // The contents of a signature are not encrypted.
    const bool isSignature = value.hasKey("ByteRange");
    for (size_t index = 0; index < value.items.size(); ++index) {
        const PdfValue &item = value.items[index];
        if (!isSignature || value.keys[index] != "Contents" || item.kind != PdfValue::Kind::String)
            checkStrings(item);
    }
}

QByteArray PdfStructure::decryptedString(const PdfValue &string) const
{
    const bool isEncrypted = string.reference != PdfReference();
    return isEncrypted ? m_cipher->decrypted(string.reference, string.toBytes()) : string.toBytes();
}

QString PdfStructure::toString(const PdfValue &string) const
{
    return fromPdfText(decryptedString(string));
}

QByteArray PdfStructure::decryptedText(const PdfValue &value) const
{
    if (!m_cipher)
        return value.text.toByteArray();
    checkForSignatures(value);
    return withStrings(value, [this](const PdfValue &string) { return decryptedString(string); });
}

QByteArray PdfStructure::readStream(const Object &object) const
{
    // Filters can be a list, usually with one item.
    const auto onlyOne = [this](const PdfValue &value) {
        const PdfValue resolved = resolve(value);
        if (resolved.kind != PdfValue::Kind::Array)
            return resolved;
        if (resolved.items.size() > 1)
            throw UnreadablePdf("a stream with several filters");
        return resolved.items.empty() ? PdfValue() : resolve(resolved.items.front());
    };

    // Some programs take the short names, too, or look for another file.
    if (object.value.hasKey("F") || object.value.hasKey("DP") || onlyOne(object.value["DecodeParms"]).hasKey("BPC"))
        throw UnreadablePdf("a stream with keys that programs understand in different ways");
    QByteArrayView data = streamData(object);
    QByteArray decrypted;
    if (m_cipher) {
        m_limits.countUnpacked(data.size());
        data = decrypted = m_cipher->decrypted(object.id, data);
    }
    const PdfValue filter = onlyOne(object.value["Filter"]);
    if (filter.isNull()) {
        // Many streams can share the same part of the file.
        m_limits.countUnpacked(data.size());
        return data.toByteArray();
    }
    if (!filter.isName("FlateDecode"))
        throw UnreadablePdf("a stream with an unknown filter");
    const QByteArray content = inflated(data, m_limits);

    const PdfValue parameters = onlyOne(object.value["DecodeParms"]);
    const auto parameter = [&](const char *name, qint64 preset) {
        const PdfValue value = resolve(parameters[name]);
        return value.isNull() ? preset : value.toInteger();
    };
    const qint64 predictor = parameter("Predictor", 1);
    if (predictor == 1)
        return content;
    if (predictor < 10 || parameter("Colors", 1) != 1 || parameter("BitsPerComponent", 8) != 8)
        throw UnreadablePdf("a stream with an unknown predictor");
    return withoutPngFilter(content, parameter("Columns", 1));
}

const PdfStructure::ObjectStream &PdfStructure::objectStream(int number) const
{
    const auto [position, isNew] = m_objectStreams.try_emplace(number);
    if (isNew) {
        // What describes a stream can be in another one, and so on.
        const QScopedValueRollback nesting(m_openStreams, m_openStreams + 1);
        if (m_openStreams > MostOpenStreams)
            throw UnreadablePdf("object streams that need too many others");
        position->second = readObjectStream(number);
    } else if (position->second.data.isEmpty()) {
        // Either it could not be read before, or it is being read right now.
        throw UnreadablePdf("an object stream that cannot be read");
    }
    return position->second;
}

PdfStructure::ObjectStream PdfStructure::readObjectStream(int number) const
{
    if (isEncrypted() && !m_cipher)
        throw UnreadablePdf("an object stream that cannot be decrypted yet");
    if (size_t(number) >= m_entries.size() || m_entries[size_t(number)].kind != Entry::InFile)
        throw UnreadablePdf("an object stream that is not there");
    const std::optional<Object> object = find(number);
    if (!object || object->id.generation != 0 || !object->value["Type"].isName("ObjStm"))
        throw UnreadablePdf("no object stream where it should be");

    ObjectStream stream{readStream(*object), {}};
    const qint64 count = resolve(object->value["N"]).toInteger();
    const qint64 first = resolve(object->value["First"]).toInteger();
    if (first < 0 || first > stream.data.size())
        throw UnreadablePdf("an object stream that does not reach to its objects");
    // Some programs go by the numbers in this list, others by the order.
    PdfScanner list(stream.data, 0, m_limits);
    std::set<int> numbers;
    for (qint64 index = 0; index < count; ++index) {
        const int packed = toObjectNumber(list.readDigits());
        const qint64 position = list.readDigits();
        if (position >= stream.data.size() - first || !numbers.insert(packed).second)
            throw UnreadablePdf("a damaged object stream");
        stream.objects.emplace_back(packed, first + position);
    }
    // One object must not be a part of another.
    qsizetype end = list.position();
    for (const qsizetype start : stream.objects | std::views::values) {
        if (start < end)
            throw UnreadablePdf("an object stream with one object in another");
        PdfScanner scanner(stream.data, start, m_limits);
        scanner.readValue();
        end = scanner.position();
    }
    return stream;
}

/// Before the value of an object that is in a stream.
PdfScanner PdfStructure::packedObject(int number, const Entry &entry) const
{
    const ObjectStream &stream = objectStream(int(entry.position));
    if (size_t(entry.detail) >= stream.objects.size() || stream.objects[size_t(entry.detail)].first != number)
        throw UnreadablePdf("an object is not in the stream where it should be");
    return PdfScanner(stream.data, stream.objects[size_t(entry.detail)].second, m_limits);
}

QByteArray PdfStructure::withObject(PdfReference object, const QByteArray &value) const
{
    QByteArray result = m_pdf;
    if (!result.endsWith('\n') && !result.endsWith('\r'))
        result += '\n';
    const qsizetype objectPosition = result.size();
    const auto id = [](PdfReference reference) {
        return QByteArray::number(reference.number) + ' ' + QByteArray::number(reference.generation);
    };
    QByteArray text = value;
    if (m_cipher) {
        const PdfValue parsed = PdfScanner(value, 0, m_limits).readValue();
        text = withStrings(parsed,
                           [&](const PdfValue &string) { return m_cipher->encrypted(object, string.toBytes()); });
    }
    result += id(object) + " obj\n" + text + "\nendobj\n";
    const qsizetype sectionPosition = result.size();

    // As this section is of the same kind as the last one, it needs no new
    // version of the format.
    const auto size = std::max<qint64>(qint64(m_entries.size()), m_trailer["Size"].toInteger());
    QByteArray trailer = "/Prev " + QByteArray::number(m_lastSection);
    for (const QByteArrayView key : {"Root", "Info", "ID", "Encrypt"}) {
        if (const PdfValue &old = m_trailer[key]; !old.text.isEmpty())
            trailer += " /" + key.toByteArray() + ' ' + old.text.toByteArray();
    }
    if (m_usesTableStreams) {
        // The stream is an object, too, and in its own table.
        const PdfReference section{toObjectNumber(size), 0};
        QByteArray entries;
        for (const auto &[position, generation] :
             {std::pair(objectPosition, object.generation), std::pair(sectionPosition, 0)}) {
            entries += '\1';
            for (int shift = 24; shift >= 0; shift -= 8)
                entries += char(position >> shift);
            entries += char(generation >> 8);
            entries += char(generation);
        }
        result += id(section) + " obj\n<< /Type /XRef /Size " + QByteArray::number(size + 1) + " /W [1 4 2] /Index ["
            + QByteArray::number(object.number) + " 1 " + QByteArray::number(size) + " 1] " + trailer + " /Length "
            + QByteArray::number(entries.size()) + " >>\nstream\n" + entries + "\nendstream\nendobj\n";
    } else {
        result += "xref\n" + QByteArray::number(object.number) + " 1\n"
            + QByteArray::number(objectPosition).rightJustified(10, '0') + ' '
            + QByteArray::number(object.generation).rightJustified(5, '0') + " n \ntrailer\n<< /Size "
            + QByteArray::number(size) + ' ' + trailer + " >>\n";
    }
    result += "startxref\n" + QByteArray::number(sectionPosition) + "\n%%EOF\n";
    return result;
}

} // namespace vtoken::sign
