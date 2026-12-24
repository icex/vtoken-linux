// SPDX-License-Identifier: GPL-3.0-or-later
//
// NSS keeps one object for each certificate, no matter how many documents
// contain it. Poppler up to version 26.12 lends it the memory of a signature
// for that, and frees this memory although NSS may still have the object. This
// function takes the place of the one in NSS, for Poppler, too, and makes NSS
// keep a copy.
#include <cert.h>
#include <dlfcn.h>
#include <secerr.h>
#include <secport.h>

extern "C" [[gnu::visibility("default")]] CERTCertificate *
CERT_NewTempCertificate(CERTCertDBHandle *handle, SECItem *derCert, char *nickname, PRBool isperm, PRBool /*copyDER*/)
{
    static const auto original =
        reinterpret_cast<decltype(&CERT_NewTempCertificate)>(dlsym(RTLD_NEXT, "CERT_NewTempCertificate"));
    if (!original) {
        PORT_SetError(SEC_ERROR_LIBRARY_FAILURE);
        return nullptr;
    }
    return original(handle, derCert, nickname, isperm, PR_TRUE);
}
