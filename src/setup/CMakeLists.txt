# SPDX-License-Identifier: GPL-3.0-or-later
add_executable(vtoken-setup
    autostart.cpp
    files.cpp
    hostmanifest.cpp
    main.cpp
    nssdatabase.cpp
    state.cpp
    targets.cpp
)
target_include_directories(vtoken-setup PRIVATE "${CMAKE_SOURCE_DIR}/src/browser/host")
target_link_libraries(vtoken-setup PRIVATE Qt6::Core)

install(TARGETS vtoken-setup RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
