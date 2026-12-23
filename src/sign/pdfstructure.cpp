// SPDX-License-Identifier: GPL-3.0-or-later
#include "pdfstructure.h"

#include <QScopeGuard>
#include <QScopedValueRollback>
#include <QStringDecoder>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <set>

#include <zlib.h>

namespace vtoken::sign {

namespace {

// No real document comes close to any of these.
constexpr int MostValues = 3'000'000;
constexpr qsizetype MostUnpacked = 256 * 1024 * 1024;
constexpr int DeepestNesting = 100;
constexpr qint64 HighestObjectNumber = 8'388'607; // the limit in the PDF standard

/// How far from the end Poppler looks for the last cross-reference section.
constexpr qsizetype TailSize = 1024;

bool isSpace(char character)
{
    return character == ' ' || character == '\n' || character == '\r' || character == '\t' || character == '\f'
        || character == '\0';
}

bool isRegular(char character)
{
    return !isSpace(character) && !std::strchr("()<>[]{}/%", character);
}

bool isDigit(char character)
{
    return character >= '0' && character <= '9';
}

/// Such as 12, -0.5, +3. or .25.
bool isNumber(QByteArrayView word)
{
    if (word.startsWith('+') || word.startsWith('-'))
        word = word.sliced(1);
    const auto digits = std::ranges::count_if(word, isDigit);
    return digits > 0 && word.size() - digits == word.count('.') && word.count('.') <= 1;
}

/// Reads values and words from a text.
class Scanner
{
public:
    Scanner(QByteArrayView text, qsizetype position, int &valuesLeft)
        : m_text(text), m_position(position), m_valuesLeft(valuesLeft)
    {
    }

    qsizetype position() const { return m_position; }

    /// Skips this word if it comes next.
    bool accept(QByteArrayView word)
    {
        const qsizetype start = m_position;
        if (readWord() == word)
            return true;
        m_position = start;
        return false;
    }

    void expect(QByteArrayView word)
    {
        if (!accept(word))
            throw UnreadablePdf("no \"" + word.toByteArray().toStdString() + "\" where it should be");
    }

    qint64 readInteger()
    {
        bool isValid = false;
        const qint64 number = readWord().toLongLong(&isValid);
        if (!isValid)
            throw UnreadablePdf("no number where it should be");
        return number;
    }

    PdfValue readValue(int depth = 0)
    {
        if (--m_valuesLeft < 0 || depth > DeepestNesting)
            throw UnreadablePdf("too much to read");
        skipSpace();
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
        } else if (rest().startsWith('(') || rest().startsWith('<')) {
            value.kind = PdfValue::Kind::String;
            skipString();
        } else {
            readSimpleValue(value);
        }
        value.text = m_text.sliced(start, m_position - start);
        return value;
    }

private:
    QByteArrayView rest() const { return m_text.sliced(m_position); }

    /// Spaces, line ends and comments.
    void skipSpace()
    {
        bool inComment = false;
        for (; m_position < m_text.size(); ++m_position) {
            const char character = m_text[m_position];
            if (inComment)
                inComment = character != '\n' && character != '\r';
            else if (character == '%')
                inComment = true;
            else if (!isSpace(character))
                break;
        }
    }

    QByteArrayView readWord()
    {
        skipSpace();
        const qsizetype start = m_position;
        while (m_position < m_text.size() && isRegular(m_text[m_position]))
            ++m_position;
        return m_text.sliced(start, m_position - start);
    }

    /// Brackets need no space around them.
    bool acceptSign(QByteArrayView sign)
    {
        skipSpace();
        if (!rest().startsWith(sign))
            return false;
        m_position += sign.size();
        return true;
    }

    /// Returns it without the slash, and with "#20" and the like replaced.
    QByteArray readName()
    {
        if (!acceptSign("/"))
            throw UnreadablePdf("no name where it should be");
        // Directly after the slash: a name can be empty.
        const qsizetype start = m_position;
        while (m_position < m_text.size() && isRegular(m_text[m_position]))
            ++m_position;
        return QByteArray::fromPercentEncoding(m_text.sliced(start, m_position - start).toByteArray(), '#');
    }

    void skipString()
    {
        if (acceptSign("<")) {
            while (m_position < m_text.size()
                   && (isSpace(m_text[m_position]) || std::isxdigit(uchar(m_text[m_position]))))
                ++m_position;
            if (!acceptSign(">"))
                throw UnreadablePdf("a damaged string");
            return;
        }
        int open = 0;
        do {
            if (m_position >= m_text.size())
                throw UnreadablePdf("a string without end");
            const char character = m_text[m_position++];
            if (character == '\\')
                ++m_position;
            else if (character == '(')
                ++open;
            else if (character == ')')
                --open;
        } while (open > 0);
    }

    void readSimpleValue(PdfValue &value)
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
        const QByteArrayView next = readWord();
        if (!next.isEmpty() && std::ranges::all_of(word, isDigit) && std::ranges::all_of(next, isDigit) && accept("R")) {
            bool isValid[2];
            value.kind = PdfValue::Kind::Reference;
            value.reference = {word.toInt(&isValid[0]), next.toInt(&isValid[1])};
            if (!isValid[0] || !isValid[1])
                throw UnreadablePdf("a reference to an impossible object");
        } else {
            m_position = end;
        }
    }

    const QByteArrayView m_text;
    qsizetype m_position;
    int &m_valuesLeft;
};

int toObjectNumber(qint64 number)
{
    if (number < 0 || number > HighestObjectNumber)
        throw UnreadablePdf("an impossible object number");
    return int(number);
}

QByteArray inflated(QByteArrayView data, qsizetype &sizeLeft)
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
        sizeLeft -= size;
        if (sizeLeft < 0)
            throw UnreadablePdf("too much to unpack");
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

/// What is between the brackets of a string, without escapes.
QByteArray stringContent(QByteArrayView text)
{
    const QByteArrayView inner = text.sliced(1).chopped(1);
    // A last digit that is missing is 0.
    if (text.startsWith('<')) {
        QByteArray digits;
        std::ranges::copy_if(inner, std::back_inserter(digits), [](char character) { return !isSpace(character); });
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

const PdfValue &PdfValue::operator[](QByteArrayView key) const
{
    static const PdfValue none;
    const auto found = std::ranges::find(keys, key);
    if (found == keys.end())
        return none;
    if (std::ranges::count(keys, key) > 1)
        throw UnreadablePdf("a key that is there twice");
    return items[size_t(found - keys.begin())];
}

bool PdfValue::isName(QByteArrayView name) const
{
    return kind == Kind::Name && QByteArray::fromPercentEncoding(text.sliced(1).toByteArray(), '#') == name;
}

qint64 PdfValue::toInteger() const
{
    bool isValid = false;
    const qint64 number = kind == Kind::Number ? text.toLongLong(&isValid) : 0;
    if (!isValid)
        throw UnreadablePdf("no whole number where it should be");
    return number;
}

QString PdfValue::toString() const
{
    if (kind != Kind::String)
        return {};
    const QByteArray content = stringContent(text);
    if (content.startsWith("\xfe\xff"))
        return QStringDecoder(QStringDecoder::Utf16BE)(content.sliced(2));
    if (content.startsWith("\xef\xbb\xbf"))
        return QString::fromUtf8(content.sliced(3));
    QString result;
    for (const char character : content)
        result += fromPdfEncoding(character);
    return result;
}

PdfStructure::PdfStructure(const QByteArray &pdf, Extent extent)
    : m_pdf(pdf), m_valuesLeft(MostValues), m_unpackedLeft(MostUnpacked)
{
    constexpr QByteArrayView start("startxref");
    const qsizetype found = m_pdf.lastIndexOf(start);
    if (found < 0 || found < m_pdf.size() - TailSize)
        throw UnreadablePdf("no cross-reference section");
    m_lastSection = Scanner(m_pdf, found + start.size(), m_valuesLeft).readInteger();

    std::set<qint64> seen;
    for (qint64 position = m_lastSection;;) {
        if (!seen.insert(position).second)
            throw UnreadablePdf("cross-reference sections in a circle");
        const PdfValue trailer = readSection(position);
        if (m_trailer.text.isEmpty())
            m_trailer = trailer;
        if (extent == Extent::LastRevision || trailer["Prev"].isNull())
            break;
        position = trailer["Prev"].toInteger();
    }
}

/// Adds the objects of a section of the cross-reference, and returns its
/// trailer.
PdfValue PdfStructure::readSection(qint64 position)
{
    checkPosition(position);
    Scanner scanner(m_pdf, position, m_valuesLeft);
    const bool isTable = scanner.accept("xref");
    if (position == m_lastSection)
        m_usesTableStreams = !isTable;
    return isTable ? readTable(scanner.position()) : readTableStream(position);
}

PdfValue PdfStructure::readTable(qsizetype position)
{
    Scanner scanner(m_pdf, position, m_valuesLeft);
    std::vector<int> freeNumbers;
    while (!scanner.accept("trailer")) {
        const int first = toObjectNumber(scanner.readInteger());
        const qint64 count = scanner.readInteger();
        for (qint64 index = 0; index < count; ++index) {
            countValue();
            const int number = toObjectNumber(first + index);
            const qint64 position = scanner.readInteger();
            const int generation = int(scanner.readInteger());
            if (scanner.accept("n")) {
                add(number, {Entry::InFile, generation, position});
            } else {
                scanner.expect("f");
                freeNumbers.push_back(number);
            }
        }
    }
    const PdfValue trailer = scanner.readValue();
    if (trailer.kind != PdfValue::Kind::Dictionary)
        throw UnreadablePdf("no trailer");
    // Programs that do not know streams find the objects here marked as free
    // that others find with the help of this one.
    if (const PdfValue &stream = trailer["XRefStm"]; !stream.isNull())
        readTableStream(stream.toInteger());
    for (const int number : freeNumbers)
        add(number, {Entry::Free});
    return trailer;
}

PdfValue PdfStructure::readTableStream(qint64 position)
{
    const Object object = readObject(position);
    const PdfValue &trailer = object.value;
    if (!trailer["Type"].isName("XRef"))
        throw UnreadablePdf("no cross-reference section where it should be");
    const QByteArray data = readStream(object);

    qsizetype widths[3];
    if (trailer["W"].items.size() < std::size(widths))
        throw UnreadablePdf("a cross-reference stream without widths");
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
    for (size_t range = 0; range + 1 < ranges.size(); range += 2) {
        const int first = toObjectNumber(ranges[range]);
        for (qint64 index = 0; index < ranges[range + 1]; ++index) {
            countValue();
            const int number = toObjectNumber(first + index);
            if (rest.size() < entrySize)
                throw UnreadablePdf("a cross-reference stream that is too short");
            const qint64 kind = readField(0, 1);
            const qint64 second = readField(1, 0);
            const qint64 third = readField(2, 0);
            if (kind == 1)
                add(number, {Entry::InFile, int(third), second});
            else if (kind == 2)
                add(number, {Entry::InStream, int(third), second});
            else
                add(number, {Entry::Free});
        }
    }
    return trailer;
}

/// Newer sections come first, and what they say counts.
void PdfStructure::add(int number, const Entry &entry)
{
    if (size_t(number) >= m_entries.size())
        m_entries.resize(size_t(number) + 1);
    if (m_entries[size_t(number)].kind == Entry::Unknown)
        m_entries[size_t(number)] = entry;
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
    if (size_t(wanted.number) >= m_entries.size())
        return {};
    const Entry entry = m_entries[size_t(wanted.number)];
    switch (entry.kind) {
    case Entry::Unknown:
    case Entry::Free:
        break;
    case Entry::InFile: {
        const Object object = readObject(entry.position);
        if (object.id != PdfReference{wanted.number, entry.detail})
            throw UnreadablePdf("an object is not where it should be");
        if (object.data >= 0)
            throw UnreadablePdf("a stream where it should not be");
        if (object.id == wanted)
            return object.value;
        break;
    }
    case Entry::InStream: {
        const ObjectStream &stream = objectStream(int(entry.position));
        if (size_t(entry.detail) >= stream.objects.size()
            || stream.objects[size_t(entry.detail)].first != wanted.number)
            throw UnreadablePdf("an object is not in the stream where it should be");
        if (wanted.generation == 0)
            return Scanner(stream.data, stream.objects[size_t(entry.detail)].second, m_valuesLeft).readValue();
        break;
    }
    }
    return {};
}

void PdfStructure::checkPosition(qint64 position) const
{
    if (position < 0 || position >= m_pdf.size())
        throw UnreadablePdf("a position outside of the file");
}

void PdfStructure::countValue() const
{
    if (--m_valuesLeft < 0)
        throw UnreadablePdf("too much to read");
}

PdfStructure::Object PdfStructure::readObject(qint64 position) const
{
    checkPosition(position);
    Scanner scanner(m_pdf, position, m_valuesLeft);
    Object object;
    object.id.number = int(scanner.readInteger());
    object.id.generation = int(scanner.readInteger());
    scanner.expect("obj");
    object.value = scanner.readValue();
    if (scanner.accept("stream")) {
        object.data = scanner.position();
        for (const char end : {'\r', '\n'}) {
            if (QByteArrayView(m_pdf).sliced(object.data).startsWith(end))
                ++object.data;
        }
    } else {
        scanner.expect("endobj");
    }
    return object;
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

    const qint64 length = resolve(object.value["Length"]).toInteger();
    if (object.data < 0 || length < 0 || length > m_pdf.size() - object.data)
        throw UnreadablePdf("a stream of impossible length");
    Scanner(m_pdf, object.data + length, m_valuesLeft).expect("endstream");
    const QByteArrayView data = QByteArrayView(m_pdf).sliced(object.data, length);

    const PdfValue filter = onlyOne(object.value["Filter"]);
    if (filter.isNull()) {
        // Many streams can share the same part of the file.
        m_unpackedLeft -= data.size();
        if (m_unpackedLeft < 0)
            throw UnreadablePdf("too much to unpack");
        return data.toByteArray();
    }
    if (!filter.isName("FlateDecode"))
        throw UnreadablePdf("a stream with an unknown filter");
    const QByteArray content = inflated(data, m_unpackedLeft);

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
    ObjectStream &stream = position->second;
    if (!isNew) {
        // Either it could not be read before, or it is being read right now.
        if (stream.data.isEmpty())
            throw UnreadablePdf("an object stream that cannot be read");
        return stream;
    }
    if (isEncrypted())
        throw UnreadablePdf("an encrypted object stream");
    // What describes a stream can be in another one, and so on.
    const QScopedValueRollback nesting(m_openStreams, m_openStreams + 1);
    if (m_openStreams > DeepestNesting)
        throw UnreadablePdf("object streams that need too many others");
    if (number < 0 || size_t(number) >= m_entries.size() || m_entries[size_t(number)].kind != Entry::InFile)
        throw UnreadablePdf("an object stream that is not there");
    const Object object = readObject(m_entries[size_t(number)].position);
    if (object.id.number != number || !object.value["Type"].isName("ObjStm"))
        throw UnreadablePdf("no object stream where it should be");

    const QByteArray data = readStream(object);
    const qint64 count = resolve(object.value["N"]).toInteger();
    const qint64 first = resolve(object.value["First"]).toInteger();
    Scanner scanner(data, 0, m_valuesLeft);
    for (qint64 index = 0; index < count; ++index) {
        const int packed = toObjectNumber(scanner.readInteger());
        const qint64 offset = scanner.readInteger();
        if (first < 0 || first > data.size() || offset < 0 || offset >= data.size() - first)
            throw UnreadablePdf("a damaged object stream");
        stream.objects.emplace_back(packed, first + offset);
    }
    stream.data = data;
    return stream;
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
    result += id(object) + " obj\n" + value + "\nendobj\n";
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
        const PdfReference section{int(size), 0};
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
