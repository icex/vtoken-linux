# SPDX-License-Identifier: GPL-3.0-or-later

# What vtoken-sign needs as well.
add_library(vtokenlog STATIC
    displaytext.cpp
    log.cpp
    logfile.cpp
    privatefiles.cpp
)
target_include_directories(vtokenlog PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(vtokenlog PUBLIC Qt6::Core)

add_library(vtokencore STATIC
    agent.h
    caller.cpp
    certificatefiles.cpp
    coreagent.cpp
    httpclient.cpp
    issuerfinder.cpp
    jsonfields.cpp
    keychainstore.cpp
    requester.cpp
    settings.cpp
    signaturejob.cpp
    signdata.cpp
    signin.cpp
    signingqueue.cpp
    socketserver.cpp
    startup.cpp
    token.cpp
    visitors.cpp
    wallet.cpp
    websign.cpp
    wire.cpp
    x509certificate.cpp
)
target_include_directories(vtokencore PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(vtokencore PUBLIC Qt6::Core vtokenlog PRIVATE
    Qt6::Network KF6::ConfigCore OpenSSL::Crypto Qt6Keychain::Qt6Keychain)
