# Use the pinned vcpkg submodule; do not modify global VS integration.
set(VCPKG_DIR "${CMAKE_CURRENT_SOURCE_DIR}/external/vcpkg")

function(run_vcpkg)
    execute_process(COMMAND ${ARGV}
        WORKING_DIRECTORY "${VCPKG_DIR}"
        RESULT_VARIABLE status)
    if(NOT status STREQUAL "0")
        message(FATAL_ERROR "vcpkg command failed (${status}): ${ARGV}")
    endif()
endfunction()

if(NOT EXISTS "${VCPKG_DIR}/vcpkg.exe")
    message(STATUS "Bootstrapping vcpkg on Windows...")
    run_vcpkg(cmd /c bootstrap-vcpkg.bat -disableMetrics)
endif()

set(packages lz4:x64-windows-static nlohmann-json:x64-windows-static
    zstd:x64-windows-static openssl:x64-windows-static curl:x64-windows-static)
if(ENABLE_GUI)
    list(APPEND packages wxwidgets:x64-windows-static)
else()
    list(APPEND packages cli11:x64-windows-static)
endif()
run_vcpkg("${VCPKG_DIR}/vcpkg.exe" install ${packages} --disable-metrics)
