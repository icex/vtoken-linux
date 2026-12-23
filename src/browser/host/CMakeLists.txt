# SPDX-License-Identifier: GPL-3.0-or-later

add_executable(vtoken-browser-host main.cpp conversation.cpp signing_page.cpp)
target_link_libraries(vtoken-browser-host PRIVATE Qt6::Core)
install(TARGETS vtoken-browser-host RUNTIME DESTINATION "${VTOKEN_LIBDIR}")

# The browser loads this folder as it is. It would go on with its copies of old
# files as long as the version is the same, so that gets a fourth part, which
# follows from the content of all files. See the check in worker.js.
set(source "${CMAKE_CURRENT_SOURCE_DIR}/../extension")
set(extension "${CMAKE_CURRENT_BINARY_DIR}/extension")
file(REMOVE_RECURSE "${extension}")
file(COPY "${source}" DESTINATION "${CMAKE_CURRENT_BINARY_DIR}")
file(GLOB_RECURSE files RELATIVE "${source}" CONFIGURE_DEPENDS "${source}/*")
list(SORT files)
set(digests "")
foreach(file IN LISTS files)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${source}/${file}")
    file(SHA256 "${source}/${file}" digest)
    string(APPEND digests "${file} ${digest}\n")
endforeach()
string(SHA256 digest "${digests}")
string(SUBSTRING "${digest}" 0 8 digest)
math(EXPR number "0x${digest} % 65535 + 1") # the browser allows 1 to 65535
function(replace_in file old new)
    file(READ "${extension}/${file}" content)
    string(REPLACE "${old}" "${new}" content "${content}")
    file(WRITE "${extension}/${file}" "${content}")
endfunction()
set(version "${PROJECT_VERSION}")
replace_in(manifest.json "\"version\": \"${version}\""
    "\"version\": \"${version}.${number}\",\n  \"version_name\": \"${version}\"")
replace_in(worker.js "VERSION = '${version}'" "VERSION = '${version}.${number}'")
install(DIRECTORY "${extension}" DESTINATION "${VTOKEN_DATADIR}")
