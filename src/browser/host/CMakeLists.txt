# SPDX-License-Identifier: GPL-3.0-or-later

add_executable(vtoken-browser-host main.cpp conversation.cpp signing_page.cpp)
target_link_libraries(vtoken-browser-host PRIVATE Qt6::Core)
install(TARGETS vtoken-browser-host RUNTIME DESTINATION "${VTOKEN_LIBDIR}")

# The browser loads this folder as it is, without a build step.
install(DIRECTORY ../extension DESTINATION "${VTOKEN_DATADIR}")
