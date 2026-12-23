# SPDX-License-Identifier: GPL-3.0-or-later
#
# Runs while installing, with source_dir, binary_dir, bindir and datadir set.

if(CMAKE_INSTALL_PREFIX STREQUAL "/usr")
    set(program_dir "")
else()
    # The desktop does not have ~/.local/bin in its PATH everywhere.
    set(program_dir "${CMAKE_INSTALL_PREFIX}/${bindir}/")
endif()
if(program_dir MATCHES "[\"`$\\%]")
    message(FATAL_ERROR "Desktop files cannot start programs in ${program_dir}: "
        "\", `, $, \\ and % have a special meaning there. Choose another prefix.")
endif()

set(VTOKEN "${program_dir}vtoken")
set(VTOKEN_SIGN "${program_dir}vtoken-sign")
if(program_dir MATCHES "[^A-Za-z0-9/._+-]")
    set(VTOKEN "\"${VTOKEN}\"")
    set(VTOKEN_SIGN "\"${VTOKEN_SIGN}\"")
endif()

foreach(file applications/vtoken.desktop applications/vtoken-sign.desktop servicemenus/vtoken-sign.desktop)
    configure_file("${source_dir}/${file}.in" "${binary_dir}/${file}" @ONLY)
endforeach()
file(INSTALL "${binary_dir}/applications/vtoken.desktop" "${binary_dir}/applications/vtoken-sign.desktop"
    DESTINATION "${CMAKE_INSTALL_PREFIX}/${datadir}/applications")
# Dolphin refuses to run what a service menu says unless the file is executable.
file(INSTALL "${binary_dir}/servicemenus/vtoken-sign.desktop"
    DESTINATION "${CMAKE_INSTALL_PREFIX}/${datadir}/kio/servicemenus"
    FILE_PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
