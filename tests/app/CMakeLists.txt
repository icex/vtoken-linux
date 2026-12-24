# SPDX-License-Identifier: GPL-3.0-or-later
add_library(vtokenui_testing OBJECT
    "${CMAKE_SOURCE_DIR}/src/core/agent.h"
    fakeagent.cpp
    fakeinstallation.cpp
    openedpages.cpp
    states.cpp
)
target_compile_definitions(vtokenui_testing PRIVATE FAKE_SETUP="${CMAKE_CURRENT_SOURCE_DIR}/fake-setup.py")
target_include_directories(vtokenui_testing PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(vtokenui_testing PUBLIC vtokenui Qt6::Test)

add_executable(uidemo uidemo.cpp)
target_link_libraries(uidemo PRIVATE vtokenui_testing KF6::CoreAddons)

foreach(topic browsers codewindow commandline language layout loginwindow userinterface)
    add_executable(app-${topic} test_${topic}.cpp)
    target_link_libraries(app-${topic} PRIVATE vtokenui_testing KF6::WidgetsAddons)
    add_test(NAME app-${topic} COMMAND app-${topic})
    set_tests_properties(app-${topic} PROPERTIES TIMEOUT 120)
endforeach()

set(french "${CMAKE_CURRENT_BINARY_DIR}/locale/fr/LC_MESSAGES")
file(MAKE_DIRECTORY "${french}")
add_custom_command(OUTPUT "${french}/vtoken.mo"
    COMMAND "${GETTEXT_MSGFMT_EXECUTABLE}" --check-format -o "${french}/vtoken.mo" "${CMAKE_CURRENT_SOURCE_DIR}/fr.po"
    DEPENDS fr.po VERBATIM)
target_sources(app-language PRIVATE "${french}/vtoken.mo")
target_compile_definitions(app-language PRIVATE TEST_LOCALE_DIR="${CMAKE_CURRENT_BINARY_DIR}/locale")

target_compile_definitions(app-loginwindow PRIVATE DOCS_DIR="${CMAKE_SOURCE_DIR}/docs")

add_dependencies(app-layout translations)
target_compile_definitions(app-layout PRIVATE TRANSLATIONS_DIR="${CMAKE_BINARY_DIR}/po/locale")

# The real main(), without the real core.
add_executable(vtoken-fake "${CMAKE_SOURCE_DIR}/src/app/main.cpp" fakecore.cpp)
target_link_libraries(vtoken-fake PRIVATE vtokenui_testing Qt6::DBus KF6::DBusAddons KF6::IconThemes
    KF6::WidgetsAddons)
set(environment PYTHONDONTWRITEBYTECODE=1)
if(VTOKEN_SANITIZE)
    # The fast unwinder does not find out where in a library a leak comes from.
    set(asan ASAN_OPTIONS=fast_unwind_on_malloc=0)
    set(lsan "LSAN_OPTIONS=suppressions=${CMAKE_CURRENT_SOURCE_DIR}/leaks.supp:print_suppressions=0")
    list(APPEND environment "${asan}" "${lsan}" "VTOKEN_TEST_ENV=${asan} ${lsan}")
endif()
add_test(NAME app-program
    COMMAND "${VTOKEN_PYTHON}" "${CMAKE_CURRENT_SOURCE_DIR}/test_program.py" $<TARGET_FILE:vtoken-fake>)
set_tests_properties(app-program PROPERTIES TIMEOUT 180 ENVIRONMENT "${environment}")

add_executable(otherprogram otherprogram.cpp)
target_link_libraries(otherprogram PRIVATE Qt6::Widgets)
add_test(NAME app-desktop
    COMMAND "${VTOKEN_PYTHON}" "${CMAKE_CURRENT_SOURCE_DIR}/test_desktop.py"
        "${CMAKE_SOURCE_DIR}/tests/tools/private-session.sh" $<TARGET_FILE:vtoken-fake> $<TARGET_FILE:otherprogram>)
set_tests_properties(app-desktop PROPERTIES TIMEOUT 180 SKIP_RETURN_CODE 77 ENVIRONMENT "${environment}")
