// SPDX-License-Identifier: GPL-3.0-or-later
#include "token.h"

#include "certificatename.h"
#include "vtoken_ipc.h"

#include <QCryptographicHash>
#include <QFile>

#include <dlfcn.h>
#include <stdexcept>

#include <poppler-form.h>
#include <prerror.h>
#include <secmod.h>
#include <secport.h>

namespace vtoken::sign {

namespace {

/// Quotes a value for a module specification.
QByteArray quoted(QByteArray value)
{
    return '"' + value.replace('\\', "\\\\").replace('"', "\\\"") + '"';
}

template <typename Function>
Function *findFunction(void *library, const char *name)
{
    void *address = dlsym(library, name);
    if (!address)
        throw std::runtime_error(std::string("the PKCS#11 module has no function ") + name);
    return reinterpret_cast<Function *>(address);
}

} // namespace

TokenControls loadToken(const QString &modulePath)
{
    const QByteArray path = QFile::encodeName(modulePath);
    QByteArray specification = "library=" + quoted(path) + " name=\"vTOKEN\"";
    // NSS keeps the module until the process ends, so the reference that is
    // returned here is not needed.
    SECMODModule *module = SECMOD_LoadUserModule(specification.data(), nullptr, PR_FALSE);
    const bool loaded = module && module->loaded;
    if (module)
        SECMOD_DestroyModule(module);
    if (!loaded)
        throw std::runtime_error("cannot load " + modulePath.toStdString() + ": "
                                 + PORT_ErrorToString(PORT_GetError()));

    void *library = dlopen(path.constData(), RTLD_NOW | RTLD_NOLOAD);
    if (!library)
        throw std::runtime_error(dlerror());
    return {findFunction<void(const char *)>(library, "vtoken_set_document"),
            findFunction<void()>(library, "vtoken_cancel_pending")};
}

QList<Certificate> listCertificates()
{
    QList<Certificate> result;
    for (const Poppler::CertificateInfo &info : Poppler::getAvailableSigningCertificates()) {
        result.append(Certificate{
            .id = QCryptographicHash::hash(info.certificateData(), QCryptographicHash::Sha256),
            .nickname = info.nickName(),
            .label = info.nickName().sliced(info.nickName().indexOf(QLatin1Char(':')) + 1),
            .name = withoutEscapes(info.subjectInfo(Poppler::CertificateInfo::CommonName)),
            .issuer = withoutEscapes(info.issuerInfo(Poppler::CertificateInfo::CommonName)),
            .notAfter = info.validityEnd(),
        });
    }
    return result;
}

} // namespace vtoken::sign
