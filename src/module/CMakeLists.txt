# SPDX-License-Identifier: GPL-3.0-or-later

# Only the header with the PKCS#11 definitions comes from p11-kit.
pkg_check_modules(P11KIT REQUIRED p11-kit-1)

add_library(vtoken-pkcs11 MODULE agent.c module.c objects.c token.c wire.c)
target_include_directories(vtoken-pkcs11 PRIVATE ${P11KIT_INCLUDE_DIRS})
target_compile_definitions(vtoken-pkcs11 PRIVATE _GNU_SOURCE
    VTOKEN_VERSION_MAJOR=${PROJECT_VERSION_MAJOR} VTOKEN_VERSION_MINOR=${PROJECT_VERSION_MINOR})
target_link_libraries(vtoken-pkcs11 PRIVATE Threads::Threads)
# NSS unloads the module right after C_Finalize, which can release a thread from
# C_Sign that has yet to run the last instructions there.
target_link_options(vtoken-pkcs11 PRIVATE -Wl,-z,nodelete)
# AUTOMOC would add a C++ file, and with it the C++ runtime.
set_target_properties(vtoken-pkcs11 PROPERTIES C_VISIBILITY_PRESET hidden AUTOMOC OFF AUTORCC OFF)
install(TARGETS vtoken-pkcs11 LIBRARY DESTINATION "${VTOKEN_LIBDIR}")
