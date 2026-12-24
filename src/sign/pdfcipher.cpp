// SPDX-License-Identifier: GPL-3.0-or-later
#include "pdfcipher.h"

#include <QCryptographicHash>

#include <algorithm>
#include <limits>
#include <memory>
#include <numeric>

#include <pk11pub.h>

namespace vtoken::sign {

namespace {

constexpr qsizetype BlockSize = 16; // of AES

/// Fills passwords up to 32 bytes.
const QByteArray Padding =
    QByteArray::fromHex("28bf4e5e4e758a4164004e56fffa01082e2e00b6d0683e802f0ca9fe6453697a");

enum class Direction { Encrypt, Decrypt };

/// One call of NSS. The result is as long as the data.
QByteArray run(CK_MECHANISM_TYPE mechanism, Direction direction, const QByteArray &key, QByteArrayView data,
               QByteArrayView start = {})
{
    const auto toItem = [](QByteArrayView bytes) {
        return SECItem{siBuffer, reinterpret_cast<unsigned char *>(const_cast<char *>(bytes.data())),
                       static_cast<unsigned int>(bytes.size())};
    };
    if (data.isEmpty())
        return {};
    if (data.size() > std::numeric_limits<int>::max())
        throw UnreadablePdf("too much to decrypt");

    const bool encrypts = direction == Direction::Encrypt;
    SECItem keyItem = toItem(key);
    SECItem startItem = toItem(start);
    const std::unique_ptr<PK11SlotInfo, decltype(&PK11_FreeSlot)> slot(PK11_GetInternalSlot(), PK11_FreeSlot);
    const std::unique_ptr<PK11SymKey, decltype(&PK11_FreeSymKey)> imported(
        slot ? PK11_ImportSymKey(slot.get(), mechanism, PK11_OriginUnwrap, encrypts ? CKA_ENCRYPT : CKA_DECRYPT,
                                 &keyItem, nullptr)
             : nullptr,
        PK11_FreeSymKey);
    QByteArray result(data.size(), Qt::Uninitialized);
    const auto size = static_cast<unsigned int>(data.size());
    unsigned int written = 0;
    if (!imported
        || (encrypts ? PK11_Encrypt : PK11_Decrypt)(
               imported.get(), mechanism, start.isEmpty() ? nullptr : &startItem,
               reinterpret_cast<unsigned char *>(result.data()), &written, size,
               reinterpret_cast<const unsigned char *>(data.data()), size)
            != SECSuccess
        || written != size)
        throw UnreadablePdf("NSS cannot decrypt this");
    return result;
}

/// Encrypts and decrypts.
QByteArray rc4(const QByteArray &key, QByteArrayView data)
{
    return run(CKM_RC4, Direction::Encrypt, key, data);
}

QByteArray hash(QCryptographicHash::Algorithm algorithm, const QByteArray &data)
{
    return QCryptographicHash::hash(data, algorithm);
}

std::optional<qint64> readLength(const PdfValue &dictionary)
{
    const PdfValue &value = dictionary["Length"];
    return value.isNull() ? std::nullopt : std::optional(value.toInteger());
}

/// Up to PDF 1.7. Both passwords lead to the same key: with the owner's one can
/// decrypt the user's, and only from there it goes on.
class OldPasswords
{
public:
    OldPasswords(const PdfValue &encryption, const QByteArray &documentId)
        : m_revision(encryption["R"].toInteger()),
          m_keySize(m_revision == 4 ? 16 : readLength(encryption).value_or(40) / 8),
          m_owner(encryption["O"].toBytes()), m_user(encryption["U"].toBytes()), m_documentId(documentId)
    {
        const qint64 permissions = encryption["P"].toInteger();
        if (m_owner.size() != Padding.size() || m_user.size() != Padding.size()
            || permissions < std::numeric_limits<qint32>::min() || permissions > std::numeric_limits<quint32>::max())
            throw UnreadablePdf("an encryption with unusual values");
        for (int shift = 0; shift < 32; shift += 8)
            m_more += char(permissions >> shift);
        m_more += documentId;
        if (m_revision == 4 && encryption["EncryptMetadata"].text == "false")
            m_more += QByteArray(4, '\xff');
    }

    /// Nothing if this is not the user's password.
    std::optional<QByteArray> keyOfUser(const QByteArray &password) const
    {
        const QByteArray key = stretched(padded(password) + m_owner + m_more);
        const QByteArray proof =
            layered(key, m_revision == 2 ? Padding : hash(QCryptographicHash::Md5, Padding + m_documentId));
        return m_user.startsWith(proof) ? std::optional(key) : std::nullopt;
    }

    std::optional<QByteArray> keyOfOwner(const QByteArray &password) const
    {
        return keyOfUser(layered(stretched(padded(password)), m_owner));
    }

private:
    static QByteArray padded(const QByteArray &password) { return (password + Padding).first(Padding.size()); }

    QByteArray stretched(const QByteArray &data) const
    {
        QByteArray key = hash(QCryptographicHash::Md5, data).first(m_keySize);
        for (int round = 0; m_revision > 2 && round < 50; ++round)
            key = hash(QCryptographicHash::Md5, key).first(m_keySize);
        return key;
    }

    /// As RC4 only flips bits, the order does not matter, and doing it again
    /// undoes it.
    QByteArray layered(const QByteArray &key, QByteArray data) const
    {
        for (int layer = 0; layer < (m_revision > 2 ? 20 : 1); ++layer) {
            QByteArray changed = key;
            for (char &byte : changed)
                byte = char(byte ^ layer);
            data = rc4(changed, data);
        }
        return data;
    }

    const qint64 m_revision;
    const qsizetype m_keySize;
    const QByteArray m_owner;
    const QByteArray m_user;
    const QByteArray m_documentId;
    QByteArray m_more; ///< what the key also depends on
};

/// With AES-256. Each password has a copy of the key, and nothing says that both
/// are the same.
class NewPasswords
{
public:
    explicit NewPasswords(const PdfValue &encryption)
        : m_isSlow(encryption["R"].toInteger() == 6), m_owner(readEntry(encryption["O"])),
          m_user(readEntry(encryption["U"])), m_ownersKey(encryption["OE"].toBytes()),
          m_usersKey(encryption["UE"].toBytes())
    {
        if (m_ownersKey.size() != KeySize || m_usersKey.size() != KeySize)
            throw UnreadablePdf("an encryption with unusual values");
    }

    std::optional<QByteArray> keyOfUser(const QByteArray &password) const
    {
        return unlocked(password, m_user, {}, m_usersKey);
    }

    std::optional<QByteArray> keyOfOwner(const QByteArray &password) const
    {
        return unlocked(password, m_owner, m_user, m_ownersKey);
    }

private:
    static constexpr qsizetype KeySize = 32;
    static constexpr qsizetype SaltSize = 8;
    static constexpr qsizetype EntrySize = KeySize + 2 * SaltSize;

    /// A hash and two salts. Some programs write zeros after them.
    static QByteArray readEntry(const PdfValue &value)
    {
        const QByteArray entry = value.toBytes();
        if (entry.size() < EntrySize)
            throw UnreadablePdf("an encryption with unusual values");
        return entry.first(EntrySize);
    }

    std::optional<QByteArray> unlocked(const QByteArray &password, const QByteArray &entry, const QByteArray &user,
                                       const QByteArray &lockedKey) const
    {
        constexpr qsizetype LongestPassword = 127;
        const QByteArray used = password.first(std::min(password.size(), LongestPassword));
        if (hashed(used, entry.sliced(KeySize, SaltSize), user) != entry.first(KeySize))
            return {};
        return run(CKM_AES_CBC, Direction::Decrypt, hashed(used, entry.last(SaltSize), user), lockedKey,
                   QByteArray(BlockSize, '\0'));
    }

    QByteArray hashed(const QByteArray &password, const QByteArray &salt, const QByteArray &user) const
    {
        QByteArray key = hash(QCryptographicHash::Sha256, password + salt + user);
        // This ends after 288 rounds at the latest, because a byte is no larger.
        for (int round = 1; m_isSlow; ++round) {
            constexpr QCryptographicHash::Algorithm Algorithms[] = {
                QCryptographicHash::Sha256, QCryptographicHash::Sha384, QCryptographicHash::Sha512};
            const QByteArray data = run(CKM_AES_CBC, Direction::Encrypt, key.first(BlockSize),
                                        (password + key + user).repeated(64), key.sliced(BlockSize, BlockSize));
            const auto add = [](int sum, char byte) { return sum + uchar(byte); };
            key = hash(Algorithms[std::accumulate(data.begin(), data.begin() + BlockSize, 0, add) % 3], data);
            if (round >= 64 && uchar(data.back()) <= round - 32)
                break;
        }
        return key.first(KeySize);
    }

    const bool m_isSlow;
    const QByteArray m_owner;
    const QByteArray m_user;
    const QByteArray m_ownersKey;
    const QByteArray m_usersKey;
};

template <typename Passwords>
QByteArray unlock(const Passwords &passwords, const QByteArray &password)
{
    const std::optional<QByteArray> ofUser = passwords.keyOfUser(password);
    const std::optional<QByteArray> ofOwner = passwords.keyOfOwner(password);
    if (!ofUser && !ofOwner)
        throw UnreadablePdf("another password");
    // Some programs take the password for the user's first, others for the owner's.
    if (ofUser && ofOwner && *ofUser != *ofOwner)
        throw UnreadablePdf("a password with two keys");
    return ofUser ? *ofUser : *ofOwner;
}

} // namespace

PdfCipher::PdfCipher(const PdfValue &encryption, const QByteArray &documentId, const QByteArray &password)
    : m_method(readMethod(encryption)),
      m_key(m_method == Method::Aes256 ? unlock(NewPasswords(encryption), password)
                                       : unlock(OldPasswords(encryption, documentId), password))
{
}

/// Throws unless all programs find the same method and the same size of the key.
PdfCipher::Method PdfCipher::readMethod(const PdfValue &encryption)
{
    if (!encryption["Filter"].isName("Standard"))
        throw UnreadablePdf("an encryption without passwords");
    const std::pair version(encryption["V"].toInteger(), encryption["R"].toInteger());
    const std::optional<qint64> bits = readLength(encryption);
    if (version == std::pair(1LL, 2LL) && bits.value_or(40) == 40)
        return Method::Rc4;
    if (version == std::pair(2LL, 3LL) && (!bits || (*bits >= 40 && *bits <= 128 && *bits % 8 == 0)))
        return Method::Rc4;

    const bool isNew = version == std::pair(5LL, 5LL) || version == std::pair(5LL, 6LL);
    if (!isNew && version != std::pair(4LL, 4LL))
        throw UnreadablePdf("an unknown kind of encryption");
    const QByteArray name = encryption["StmF"].toName();
    // Some programs use this for everything that says it is an attachment.
    const PdfValue &attachments = encryption["EFF"];
    if (name.isEmpty() || name == "Identity" || !encryption["StrF"].isName(name)
        || !(attachments.isNull() || attachments.isName(name)))
        throw UnreadablePdf("a document that is only partly encrypted");
    // The size can also be in the filter: in bytes, says the standard, but many
    // programs write bits. Without any, programs assume different ones.
    const PdfValue &filter = encryption["CF"][name];
    const qint64 expected = isNew ? 256 : 128;
    const std::optional<qint64> own = readLength(filter);
    if (bits.value_or(expected) != expected || (own && *own != expected && *own != expected / 8) || (!bits && !own))
        throw UnreadablePdf("an encryption with an unusual size of the key");
    const PdfValue &method = filter["CFM"];
    if (isNew && method.isName("AESV3"))
        return Method::Aes256;
    if (!isNew && method.isName("AESV2"))
        return Method::Aes128;
    if (!isNew && method.isName("V2"))
        return Method::Rc4;
    throw UnreadablePdf("an unknown kind of encryption");
}

QByteArray PdfCipher::keyOf(PdfReference object) const
{
    if (m_method == Method::Aes256)
        return m_key;
    QByteArray data = m_key;
    for (const int shift : {0, 8, 16})
        data += char(object.number >> shift);
    for (const int shift : {0, 8})
        data += char(object.generation >> shift);
    if (m_method == Method::Aes128)
        data += "sAlT";
    return hash(QCryptographicHash::Md5, data).first(std::min<qsizetype>(m_key.size() + 5, 16));
}

QByteArray PdfCipher::decrypted(PdfReference object, QByteArrayView data) const
{
    if (m_method == Method::Rc4)
        return rc4(keyOf(object), data);
    // For something empty many programs write nothing, or only the first block,
    // and all can read that.
    if (data.isEmpty() || data.size() == BlockSize)
        return {};
    if (data.size() % BlockSize != 0)
        throw UnreadablePdf("encrypted data of impossible length");
    const QByteArray padded = run(CKM_AES_CBC, Direction::Decrypt, keyOf(object), data.sliced(BlockSize),
                                  data.first(BlockSize));
    const char size = padded.back();
    if (size < 1 || size > BlockSize || !padded.endsWith(QByteArray(size, size)))
        throw UnreadablePdf("encrypted data with a damaged end");
    return padded.chopped(size);
}

QByteArray PdfCipher::encrypted(PdfReference object, const QByteArray &data) const
{
    if (m_method == Method::Rc4)
        return rc4(keyOf(object), data);
    QByteArray start(BlockSize, Qt::Uninitialized);
    if (PK11_GenerateRandom(reinterpret_cast<unsigned char *>(start.data()), int(start.size())) != SECSuccess)
        throw UnreadablePdf("NSS has no random numbers");
    const char size = char(BlockSize - data.size() % BlockSize);
    return start + run(CKM_AES_CBC, Direction::Encrypt, keyOf(object), data + QByteArray(size, size), start);
}

void PdfCipher::check(PdfReference object, QByteArrayView data) const
{
    if (m_method == Method::Rc4)
        return;
    // Each block only depends on the one before it.
    const qsizetype more = data.size() % BlockSize;
    decrypted(object, data.last(std::min(data.size(), 2 * BlockSize + more)));
}

void PdfCipher::checkString(PdfReference object, QByteArrayView data) const
{
    if (m_method != Method::Rc4 && data.size() == BlockSize)
        throw UnreadablePdf("an encrypted string that is too short");
    check(object, data);
}

} // namespace vtoken::sign
