# SPDX-License-Identifier: GPL-3.0-or-later
#
# The signing page of src/sign/web in a headless browser, with a fake of
# vtoken-sign behind it. Without a browser of the Chromium family the tests are
# skipped.
foreach(topic opening viewing placing signing texts background)
    add_test(NAME web-${topic}
        COMMAND "${VTOKEN_PYTHON}" "${CMAKE_CURRENT_SOURCE_DIR}/test_${topic}.py")
    set_tests_properties(web-${topic} PROPERTIES
        ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1"
        SKIP_REGULAR_EXPRESSION "OK \\(skipped"
        TIMEOUT 300)
endforeach()
# A browser slows down a hidden page only once the computer is quiet.
set_tests_properties(web-background PROPERTIES RUN_SERIAL TRUE)
