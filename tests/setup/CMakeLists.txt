# SPDX-License-Identifier: GPL-3.0-or-later
# Any PKCS#11 library that loads can stand in for ours.
pkg_get_variable(p11_kit_modules p11-kit-1 p11_module_path)
find_library(VTOKEN_TEST_MODULE NAMES p11-kit-client.so PATHS "${p11_kit_modules}" NO_DEFAULT_PATH REQUIRED)

add_test(NAME setup COMMAND "${VTOKEN_PYTHON}" "${CMAKE_CURRENT_SOURCE_DIR}/test_setup.py")
set(environment PYTHONDONTWRITEBYTECODE=1 "VTOKEN_SETUP=$<TARGET_FILE:vtoken-setup>"
    "VTOKEN_TEST_MODULE=${VTOKEN_TEST_MODULE}")
if(TARGET vtoken-headless)
    list(APPEND environment "VTOKEN_HEADLESS=$<TARGET_FILE:vtoken-headless>")
endif()
set_tests_properties(setup PROPERTIES TIMEOUT 120 ENVIRONMENT "${environment}")

# Runs install.sh, which builds a copy of its own.
add_test(NAME packaging COMMAND "${VTOKEN_PYTHON}" "${CMAKE_CURRENT_SOURCE_DIR}/test_packaging.py")
set_tests_properties(packaging PROPERTIES TIMEOUT 600 ENVIRONMENT PYTHONDONTWRITEBYTECODE=1)
