# SPDX-License-Identifier: GPL-3.0-or-later

# In a library, so that the tests can get at the parts.
add_library(vtoken-sign-parts STATIC
    accessguard.cpp
    ambiguity.cpp
    api.cpp
    app.cpp
    background.cpp
    certificatename.cpp
    commandline.cpp
    documentstore.cpp
    filenames.cpp
    httpserver.cpp
    json.cpp
    launch.cpp
    lifetime.cpp
    logging.cpp
    looks.cpp
    pdf.cpp
    pdfcipher.cpp
    pdfform.cpp
    pdfstructure.cpp
    pdfvalue.cpp
    peer.cpp
    settings.cpp
    signer.cpp
    signingdesk.cpp
    token.cpp
    webfiles.cpp
    worker.cpp
)
target_include_directories(vtoken-sign-parts PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(vtoken-sign-parts PUBLIC
    vtokenlog Qt6::Core Qt6::Gui PkgConfig::POPPLER_QT6 PkgConfig::POPPLER_CPP PkgConfig::NSS PkgConfig::MICROHTTPD
    Threads::Threads ZLIB::ZLIB)

# One function of NSS is replaced, and the libraries have to find ours first.
add_executable(vtoken-sign main.cpp certificatecopies.cpp web/web.qrc)
target_link_libraries(vtoken-sign PRIVATE vtoken-sign-parts ${CMAKE_DL_LIBS})
target_link_options(vtoken-sign PRIVATE -Wl,--export-dynamic-symbol=CERT_NewTempCertificate)
install(TARGETS vtoken-sign RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
