# SPDX-License-Identifier: GPL-3.0-or-later

# The windows, the tray icon and the notifications. They work on top of the
# abstract vtoken::Agent, so tests can use them without the real core.
add_library(vtokenui STATIC
    aboutwindow.cpp
    browsersdialog.cpp
    busyoverlay.cpp
    codefield.cpp
    codewindow.cpp
    commandline.cpp
    contentsize.cpp
    dialogs.cpp
    language.cpp
    logging.cpp
    loginwindow.cpp
    openpage.cpp
    setuptool.cpp
    straykeyguard.cpp
    tofront.cpp
    trayicon.cpp
    userinterface.cpp
    widgets.cpp
)
target_compile_definitions(vtokenui PUBLIC TRANSLATION_DOMAIN="vtoken")
target_include_directories(vtokenui PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_SOURCE_DIR}/src/core")
target_link_libraries(vtokenui
    PUBLIC
        Qt6::Widgets
        KF6::ColorScheme
        KF6::I18n
    PRIVATE
        Qt6::DBus
        KF6::ConfigCore
        KF6::GuiAddons
        KF6::IconThemes
        KF6::Notifications
        KF6::StatusNotifierItem
        KF6::WidgetsAddons
        KF6::WindowSystem
)

if(TARGET vtokencore)
    add_executable(vtoken main.cpp)
    target_link_libraries(vtoken PRIVATE vtokenui vtokencore Qt6::DBus KF6::DBusAddons KF6::IconThemes
        KF6::WidgetsAddons)
    install(TARGETS vtoken RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
else()
    message(STATUS "The program vtoken is left out, because it needs src/core")
endif()
