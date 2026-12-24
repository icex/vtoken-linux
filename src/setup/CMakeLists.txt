# SPDX-License-Identifier: GPL-3.0-or-later
add_executable(vtoken-setup
    autostart.cpp
    files.cpp
    main.cpp
    modulecopy.cpp
    nssdatabase.cpp
    snapfolder.cpp
    state.cpp
    targets.cpp
    "${CMAKE_SOURCE_DIR}/src/core/displaytext.cpp" # and nothing else of the app
)
target_include_directories(vtoken-setup PRIVATE "${CMAKE_SOURCE_DIR}/src/core")
target_link_libraries(vtoken-setup PRIVATE Qt6::Core)

install(TARGETS vtoken-setup RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
