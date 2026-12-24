# SPDX-License-Identifier: GPL-3.0-or-later

foreach(part parts structure cipher ambiguity looks)
    add_executable(sign-${part} test_${part}.cpp)
    target_link_libraries(sign-${part} PRIVATE vtoken-sign-parts Qt6::Test)
    add_test(NAME sign-${part} COMMAND sign-${part})
endforeach()

# These run the program with the real module and a fake app.
if(NOT TARGET vtoken-pkcs11)
    message(STATUS "Most tests of vtoken-sign need src/module, which is not being built")
    return()
endif()
set(environment "VTOKEN_BUILD=${CMAKE_BINARY_DIR}" PYTHONDONTWRITEBYTECODE=1)
if(VTOKEN_SANITIZE)
    # The fast unwinder does not find out where in a library a leak comes from.
    list(APPEND environment ASAN_OPTIONS=fast_unwind_on_malloc=0
        "LSAN_OPTIONS=suppressions=${CMAKE_CURRENT_SOURCE_DIR}/leaks.supp:print_suppressions=0")
endif()
foreach(topic protections documents signatures encryption app process)
    add_test(NAME sign-${topic}
        COMMAND "${VTOKEN_PYTHON}" "${CMAKE_CURRENT_SOURCE_DIR}/test_${topic}.py")
    set_tests_properties(sign-${topic} PROPERTIES TIMEOUT 900 ENVIRONMENT "${environment}")
endforeach()
