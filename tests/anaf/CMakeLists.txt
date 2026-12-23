# The app itself needs only libcrypto.
find_package(OpenSSL 3.0 REQUIRED COMPONENTS SSL)

add_executable(anaf-simulator anaf_simulator.c)
target_link_libraries(anaf-simulator PRIVATE OpenSSL::SSL OpenSSL::Crypto Threads::Threads)

add_test(NAME anaf COMMAND "${VTOKEN_PYTHON}" "${CMAKE_CURRENT_SOURCE_DIR}/test_simulator.py"
    $<TARGET_FILE:anaf-simulator>)
set_tests_properties(anaf PROPERTIES ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1" TIMEOUT 120)
