cmake_minimum_required(VERSION 3.22)
project(vtoken VERSION 0.1.1 LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "" FORCE)
endif()

include(CheckPIESupported)
include(GNUInstallDirs)
include(CTest)

option(VTOKEN_SANITIZE "Build with AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(VTOKEN_WERROR "Treat compiler warnings as errors" OFF)
set(VTOKEN_COMPONENTS "" CACHE STRING
    "Build only these directories, e.g. src/module;tests/module; empty means all")

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Network DBus)
if(BUILD_TESTING)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    # The first python3 in PATH. find_package(Python3) prefers the newest-named
    # interpreter it can find anywhere, which may lack the modules we need.
    find_program(VTOKEN_PYTHON python3 REQUIRED)
    foreach(module aiohttp cryptography dbus gi PIL)
        execute_process(COMMAND "${VTOKEN_PYTHON}" -c "import ${module}"
            RESULT_VARIABLE missing OUTPUT_QUIET ERROR_QUIET)
        if(missing)
            message(FATAL_ERROR "The tests need the Python module '${module}' for ${VTOKEN_PYTHON}. "
                "Install it, or configure with -DBUILD_TESTING=OFF.")
        endif()
    endforeach()
endif()
foreach(module StatusNotifierItem Notifications I18n CoreAddons Config DBusAddons
               WidgetsAddons WindowSystem IconThemes ColorScheme GuiAddons)
    # 6.19 has KWaylandExtras::xdgActivationToken(): browsers may come to the front.
    find_package(KF6${module} 6.19 REQUIRED)
endforeach()
find_package(Qt6Keychain REQUIRED)
find_package(Gettext REQUIRED)
find_package(OpenSSL 3.0 REQUIRED COMPONENTS Crypto)
find_package(Threads REQUIRED)
find_package(ZLIB REQUIRED)
find_package(PkgConfig REQUIRED)
# 26.09 lets us choose between the two kinds of signatures.
pkg_check_modules(POPPLER_QT6 REQUIRED IMPORTED_TARGET poppler-qt6>=26.09)
pkg_check_modules(POPPLER_CPP REQUIRED IMPORTED_TARGET poppler-cpp)
pkg_check_modules(NSS REQUIRED IMPORTED_TARGET nss)
pkg_check_modules(MICROHTTPD REQUIRED IMPORTED_TARGET libmicrohttpd)

# Directories only this app uses.
set(VTOKEN_LIBDIR "${CMAKE_INSTALL_LIBDIR}/vtoken")

# Everything that talks about paths or versions includes this header.
configure_file(cmake/vtoken_config.h.in "${CMAKE_BINARY_DIR}/generated/vtoken_config.h" @ONLY)
include_directories("${CMAKE_BINARY_DIR}/generated" "${CMAKE_SOURCE_DIR}/src/common")

add_compile_options(-Wall -Wextra -Wformat=2 -Wno-unused-parameter
    -fstack-protector-strong -fstack-clash-protection)
if(VTOKEN_WERROR)
    add_compile_options(-Werror)
endif()
if(NOT CMAKE_BUILD_TYPE STREQUAL "Debug" AND NOT VTOKEN_SANITIZE)
    add_compile_options(-U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=3)
endif()
add_link_options(-Wl,-z,relro,-z,now)
# Programs get a random address. Not every compiler sees to that by itself.
check_pie_supported()
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
if(VTOKEN_SANITIZE)
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
endif()
add_compile_definitions($<$<COMPILE_LANGUAGE:CXX>:QT_NO_CAST_FROM_ASCII>
    $<$<COMPILE_LANGUAGE:CXX>:QT_NO_CAST_TO_ASCII>
    $<$<COMPILE_LANGUAGE:CXX>:QT_NO_KEYWORDS>)

# Order matters: a component may use the targets of those before it.
set(components src/module src/core src/app src/sign src/setup data po
    tests/tools tests/mock tests/module tests/core tests/app tests/sign tests/web tests/setup
    tests/anaf tests/e2e)
foreach(component IN LISTS components)
    if(component MATCHES "^tests/" AND NOT BUILD_TESTING)
        continue()
    endif()
    if(VTOKEN_COMPONENTS AND NOT component IN_LIST VTOKEN_COMPONENTS)
        continue()
    endif()
    if(EXISTS "${CMAKE_SOURCE_DIR}/${component}/CMakeLists.txt")
        add_subdirectory(${component})
    endif()
endforeach()
