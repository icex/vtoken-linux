# SPDX-License-Identifier: GPL-3.0-or-later

set(host "$<TARGET_FILE:vtoken-browser-host>")
add_test(NAME browser-files
    COMMAND "${VTOKEN_PYTHON}" "${CMAKE_CURRENT_SOURCE_DIR}/test_files.py" "${PROJECT_VERSION}"
        "${CMAKE_BINARY_DIR}/src/browser/host/extension")
add_test(NAME browser-host
    COMMAND "${VTOKEN_PYTHON}" "${CMAKE_CURRENT_SOURCE_DIR}/test_host.py" "${host}")

# With the real Brave; skipped where it is not installed.
set(contained "${CMAKE_CURRENT_SOURCE_DIR}/contained.sh" "${CMAKE_BINARY_DIR}")
add_test(NAME browser-extension
    COMMAND ${contained} "${VTOKEN_PYTHON}" "${CMAKE_CURRENT_SOURCE_DIR}/test_extension.py" "${host}")
# Accessibility starts a bus of its own. By default that is dbus-broker, which
# needs systemd.
add_test(NAME browser-buttons
    COMMAND ${contained} env VTOKEN_TEST_ENV=ATSPI_DBUS_IMPLEMENTATION=dbus-daemon
        "${CMAKE_SOURCE_DIR}/tests/tools/private-session.sh" /tmp/session
        "${VTOKEN_PYTHON}" "${CMAKE_CURRENT_SOURCE_DIR}/test_buttons.py" "${host}")

set_tests_properties(browser-files browser-host browser-extension browser-buttons PROPERTIES
    ENVIRONMENT PYTHONDONTWRITEBYTECODE=1 TIMEOUT 300)
set_tests_properties(browser-extension browser-buttons PROPERTIES SKIP_RETURN_CODE 77)
