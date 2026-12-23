# SPDX-License-Identifier: GPL-3.0-or-later
add_library(vtokencore STATIC
    agent.h
    caller.cpp
    certificatefiles.cpp
    coreagent.cpp
    displaytext.cpp
    httpclient.cpp
    issuerfinder.cpp
    jsonfields.cpp
    log.cpp
    privatefiles.cpp
    requester.cpp
    settings.cpp
    signaturejob.cpp
    signdata.cpp
    signin.cpp
    signingqueue.cpp
    socketserver.cpp
    startup.cpp
    token.cpp
    wallet.cpp
    websign.cpp
    wire.cpp
    x509certificate.cpp
)
target_include_directories(vtokencore PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(vtokencore PUBLIC Qt6::Core PRIVATE Qt6::Network KF6::ConfigCore OpenSSL::Crypto)
