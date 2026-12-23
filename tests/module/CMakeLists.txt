# SPDX-License-Identifier: GPL-3.0-or-later

include(CheckCSourceCompiles)

set(CMAKE_AUTOMOC OFF)
set(CMAKE_AUTORCC OFF)

# The certificates are made once for all tests.
set(pki "${CMAKE_CURRENT_BINARY_DIR}/pki")
add_test(NAME module-pki COMMAND "${VTOKEN_PYTHON}" -B "${CMAKE_SOURCE_DIR}/tests/mock/pki.py" "${pki}")
set_tests_properties(module-pki PROPERTIES FIXTURES_SETUP module-pki)

function(add_module_test name)
    add_test(NAME ${name} COMMAND ${ARGN})
    set_tests_properties(${name} PROPERTIES
        FIXTURES_REQUIRED module-pki TIMEOUT 120 ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1")
endfunction()

# What the programs below have in common: checks and the fake app.
add_library(module-testing INTERFACE)
target_sources(module-testing INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/testing.c")
target_compile_definitions(module-testing INTERFACE _GNU_SOURCE
    TEST_PYTHON="${VTOKEN_PYTHON}" TEST_FAKE_APP="${CMAKE_CURRENT_SOURCE_DIR}/fake_app.py")
target_link_libraries(module-testing INTERFACE OpenSSL::Crypto Threads::Threads)

add_library(module-harness INTERFACE)
target_sources(module-harness INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/harness.c")
target_include_directories(module-harness INTERFACE ${P11KIT_INCLUDE_DIRS})
target_link_libraries(module-harness INTERFACE module-testing ${CMAKE_DL_LIBS})

foreach(topic presence sessions objects signing threads)
    add_executable(module-${topic} test_${topic}.c)
    target_link_libraries(module-${topic} PRIVATE module-harness)
    add_module_test(module-${topic} module-${topic} $<TARGET_FILE:vtoken-pkcs11> "${pki}")
endforeach()

add_executable(module-nss test_nss.c)
target_link_libraries(module-nss PRIVATE module-testing PkgConfig::NSS)
add_module_test(module-nss module-nss $<TARGET_FILE:vtoken-pkcs11> "${pki}")

# p11tool knows nothing of AddressSanitizer, so with a module that uses it the
# runtime has to be loaded first. That works with GCC, where it is a library.
find_program(P11TOOL p11tool)
if(P11TOOL AND (NOT VTOKEN_SANITIZE OR CMAKE_C_COMPILER_ID STREQUAL "GNU"))
    add_module_test(module-p11tool "${VTOKEN_PYTHON}" "${CMAKE_CURRENT_SOURCE_DIR}/test_p11tool.py"
        "${P11TOOL}" $<TARGET_FILE:vtoken-pkcs11> "${pki}")
    if(VTOKEN_SANITIZE)
        execute_process(COMMAND "${CMAKE_C_COMPILER}" -print-file-name=libasan.so
            OUTPUT_VARIABLE runtime OUTPUT_STRIP_TRAILING_WHITESPACE)
        set_property(TEST module-p11tool APPEND PROPERTY
            ENVIRONMENT "LD_PRELOAD=${runtime}" "ASAN_OPTIONS=detect_leaks=0")
    endif()
endif()

if(NOT VTOKEN_SANITIZE)
    add_module_test(module-exports "${VTOKEN_PYTHON}" "${CMAKE_CURRENT_SOURCE_DIR}/test_exports.py"
        "${CMAKE_NM}" "${CMAKE_READELF}" $<TARGET_FILE:vtoken-pkcs11>)
endif()

# The module's sources once more, for programs that need them built differently.
get_target_property(module_sources vtoken-pkcs11 SOURCES)
list(TRANSFORM module_sources PREPEND "${CMAKE_SOURCE_DIR}/src/module/")
add_library(module-sources INTERFACE)
target_sources(module-sources INTERFACE ${module_sources})
target_include_directories(module-sources INTERFACE $<TARGET_PROPERTY:vtoken-pkcs11,INCLUDE_DIRECTORIES>)
target_compile_definitions(module-sources INTERFACE $<TARGET_PROPERTY:vtoken-pkcs11,COMPILE_DEFINITIONS>)
target_link_options(module-sources INTERFACE $<TARGET_PROPERTY:vtoken-pkcs11,LINK_OPTIONS>)

set(address -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
set(CMAKE_REQUIRED_FLAGS "-fsanitize=address,undefined")
check_c_source_compiles("int main(void) { return 0; }" VTOKEN_HAVE_ASAN)
if(VTOKEN_HAVE_ASAN)
    add_executable(module-mutations test_mutations.c)
    target_compile_options(module-mutations PRIVATE ${address})
    target_link_options(module-mutations PRIVATE ${address})
    target_link_libraries(module-mutations PRIVATE module-testing module-sources)
    add_module_test(module-mutations module-mutations)
endif()

# ThreadSanitizer does not go together with the ones of VTOKEN_SANITIZE.
set(CMAKE_REQUIRED_FLAGS "-fsanitize=thread")
check_c_source_compiles("int main(void) { return 0; }" VTOKEN_HAVE_TSAN)
if(VTOKEN_HAVE_TSAN AND NOT VTOKEN_SANITIZE)
    add_library(module-tsan MODULE)
    target_link_libraries(module-tsan PRIVATE module-sources Threads::Threads)
    add_executable(module-threads-tsan test_threads.c)
    target_link_libraries(module-threads-tsan PRIVATE module-harness)
    foreach(target module-tsan module-threads-tsan)
        target_compile_options(${target} PRIVATE -fsanitize=thread)
        target_link_options(${target} PRIVATE -fsanitize=thread)
    endforeach()
    add_module_test(module-threads-tsan module-threads-tsan $<TARGET_FILE:module-tsan> "${pki}")
endif()
