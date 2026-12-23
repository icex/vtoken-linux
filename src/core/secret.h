// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QString>

#include <openssl/crypto.h>

#include <utility>

namespace vtoken {

/// Overwrites a QByteArray or QString in place, not in a private copy, so that
/// it is gone from everything that shares it, such as a finished upload.
/// Therefore not for literals.
template<typename Text>
void wipe(Text &text)
{
    OPENSSL_cleanse(const_cast<typename Text::value_type *>(text.constData()),
                    size_t(text.size()) * sizeof(typename Text::value_type));
    text.clear();
}

/// A copy that has nothing to do with the original, so that wipe() on one of them
/// does not reach the other.
inline QByteArray detached(const QByteArray &bytes)
{
    return QByteArray(bytes.constData(), bytes.size());
}

/// Holds a token or a code as long as it is needed, then overwrites it. Copies
/// in Qt's own buffers are out of reach.
class Secret
{
public:
    Secret() = default;
    explicit Secret(QByteArray bytes) : m_bytes(std::move(bytes)) {}
    Secret(Secret &&other) noexcept : m_bytes(std::exchange(other.m_bytes, {})) {}
    Secret &operator=(Secret &&other) noexcept
    {
        if (this != &other) {
            wipe(m_bytes);
            m_bytes = std::exchange(other.m_bytes, {});
        }
        return *this;
    }
    ~Secret() { wipe(m_bytes); }

    const QByteArray &bytes() const { return m_bytes; }
    bool isEmpty() const { return m_bytes.isEmpty(); }

private:
    QByteArray m_bytes;
};

} // namespace vtoken
