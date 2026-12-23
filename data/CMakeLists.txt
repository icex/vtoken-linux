# SPDX-License-Identifier: GPL-3.0-or-later
install(FILES icons/vtoken.svg
    DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps")
install(FILES icons/vtoken-symbolic.svg icons/vtoken-off-symbolic.svg icons/vtoken-attention-symbolic.svg
    DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/symbolic/apps")
install(FILES vtoken.notifyrc
    DESTINATION "${CMAKE_INSTALL_DATADIR}/knotifications6")

# The desktop files name programs by their path, and "cmake --install --prefix"
# can still change the prefix, so they are written when installing.
install(CODE "
    set(source_dir \"${CMAKE_CURRENT_SOURCE_DIR}\")
    set(binary_dir \"${CMAKE_CURRENT_BINARY_DIR}\")
    set(bindir \"${CMAKE_INSTALL_BINDIR}\")
    set(datadir \"${CMAKE_INSTALL_DATADIR}\")")
install(SCRIPT install-desktop-files.cmake)
