// SPDX-License-Identifier: GPL-3.0-or-later
#include "startup.h"

#include "log.h"
#include "vtoken_config.h"

#include <openssl/crypto.h>

namespace vtoken {

void prepareProcess()
{
    startLog();
    qCInfo(lcCore, "vTOKEN %s, Qt %s, %s", VTOKEN_VERSION, qVersion(), OpenSSL_version(OPENSSL_VERSION));
}

} // namespace vtoken
