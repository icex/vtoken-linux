find_package(Python3 REQUIRED COMPONENTS Interpreter)
add_test(NAME mock COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/test_mock.py")
set_tests_properties(mock PROPERTIES ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1" TIMEOUT 120)
