# SPDX-License-Identifier: GPL-3.0-or-later
#
# The app's translations; those of the signing page and of the extension are in
# src/sign/web/texts.js and src/browser/extension/_locales. extract-messages.sh
# brings the files here up to date with the source.

file(GLOB catalogues CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*.po")
foreach(catalogue IN LISTS catalogues)
    get_filename_component(language "${catalogue}" NAME_WE)
    # KI18n needs these directories; tests/app reads the files from here.
    set(compiled "${CMAKE_CURRENT_BINARY_DIR}/locale/${language}/LC_MESSAGES/vtoken.mo")
    add_custom_command(OUTPUT "${compiled}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/locale/${language}/LC_MESSAGES"
        COMMAND "${GETTEXT_MSGFMT_EXECUTABLE}" --check -o "${compiled}" "${catalogue}"
        DEPENDS "${catalogue}" VERBATIM)
    list(APPEND all_compiled "${compiled}")
    install(FILES "${compiled}" DESTINATION "${CMAKE_INSTALL_LOCALEDIR}/${language}/LC_MESSAGES")
endforeach()
add_custom_target(translations ALL DEPENDS ${all_compiled})

if(BUILD_TESTING)
    add_test(NAME translations-complete COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/extract-messages.sh" --check)
endif()
