# SPDX-License-Identifier: GPL-3.0-or-later
add_executable(vtoken-headless headless.cpp)
target_link_libraries(vtoken-headless PRIVATE vtokencore Qt6::Network KF6::ConfigCore)

add_executable(core-fakeprogram fakeprogram.c)

add_library(coretesting STATIC mockserver.cpp moduleclient.cpp oddserver.cpp sandbox.cpp testapp.cpp)
target_link_libraries(coretesting PUBLIC vtokencore Qt6::Network Qt6::Test KF6::ConfigCore)
target_compile_definitions(coretesting PUBLIC
    TEST_PYTHON="${VTOKEN_PYTHON}"
    TEST_MOCK="${CMAKE_SOURCE_DIR}/tests/mock/websign_mock.py"
    TEST_PKI="${CMAKE_SOURCE_DIR}/tests/mock/pki.py"
    TEST_FAKE_PROGRAM="$<TARGET_FILE:core-fakeprogram>"
)

function(add_core_test name)
    add_executable(core-${name} test_${name}.cpp)
    target_link_libraries(core-${name} PRIVATE coretesting ${ARGN})
    add_test(NAME core-${name} COMMAND core-${name})
    set_tests_properties(core-${name} PROPERTIES ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1" TIMEOUT 180)
endfunction()

add_core_test(certificates OpenSSL::Crypto)
add_core_test(oddserver OpenSSL::Crypto)
add_core_test(queue)
add_core_test(session)
add_core_test(signin)
add_core_test(signing OpenSSL::Crypto)
add_core_test(socket OpenSSL::Crypto)
add_core_test(startup)
add_core_test(text)
add_core_test(visitors)

# On Arch this belongs to the package gnome-keyring, and elsewhere, too.
find_program(GNOME_KEYRING gnome-keyring-daemon)
if(GNOME_KEYRING)
    add_core_test(keychain Qt6Keychain::Qt6Keychain)
    target_compile_definitions(core-keychain PRIVATE TEST_KEYRING="${GNOME_KEYRING}")
endif()

add_test(NAME core-headless
    COMMAND "${VTOKEN_PYTHON}" "${CMAKE_CURRENT_SOURCE_DIR}/test_headless.py" "$<TARGET_FILE:vtoken-headless>"
        "$<TARGET_FILE:core-fakeprogram>")
set_tests_properties(core-headless PROPERTIES ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1" TIMEOUT 180)
