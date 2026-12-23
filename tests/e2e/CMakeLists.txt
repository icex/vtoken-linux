# See README.md. They are independent of each other and can run at the same time.
foreach(name bench software_certificate module.BraveTest module.FirefoxTest pdf_signing windows)
    add_test(NAME e2e-${name} COMMAND "${VTOKEN_PYTHON}" "${CMAKE_CURRENT_SOURCE_DIR}/run.py"
        --build "${CMAKE_BINARY_DIR}" test_${name})
    set_tests_properties(e2e-${name} PROPERTIES
        ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1" LABELS e2e TIMEOUT 900 SKIP_RETURN_CODE 77)
endforeach()
