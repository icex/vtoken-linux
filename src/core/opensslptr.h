// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <memory>

namespace vtoken {

template<auto Free>
struct OpenSslDeleter {
    template<typename T>
    void operator()(T *object) const
    {
        Free(object);
    }
};

/// Owns an OpenSSL object, e.g. OpenSslPtr<X509, X509_free>.
template<typename T, auto Free>
using OpenSslPtr = std::unique_ptr<T, OpenSslDeleter<Free>>;

} // namespace vtoken
