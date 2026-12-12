cmake_minimum_required(VERSION 3.15)

option(ENABLE_GUI "Enable GUI" ON)

if (WIN32)
    set(VCPKG_DIR ${CMAKE_CURRENT_SOURCE_DIR}/external/vcpkg)
    include (${CMAKE_SOURCE_DIR}/cmake/setup_vcpkg.cmake)
    set(CMAKE_TOOLCHAIN_FILE ${VCPKG_DIR}/scripts/buildsystems/vcpkg.cmake CACHE STRING "Vcpkg toolchain file")
    set(VCPKG_TARGET_TRIPLET x64-windows-static CACHE STRING "Vcpkg target triplet")
endif()

project(XGDTool)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED True)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Choose the type of build (Debug or Release)" FORCE)
endif()

message(STATUS "Build type: ${CMAKE_BUILD_TYPE}")

if(MSVC)
    set(CMAKE_CXX_FLAGS_DEBUG "/Zi /Od /MTd")
    set(CMAKE_CXX_FLAGS_RELEASE "/O2 /GL /MT")
    set(CMAKE_EXE_LINKER_FLAGS_RELEASE "/LTCG /INCREMENTAL:NO")
    set(CMAKE_SHARED_LINKER_FLAGS_RELEASE "/LTCG /INCREMENTAL:NO")
    set(CMAKE_MODULE_LINKER_FLAGS_RELEASE "/LTCG /INCREMENTAL:NO")
elseif(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    set(CMAKE_CXX_FLAGS_DEBUG "-g -O0")
    set(CMAKE_CXX_FLAGS_RELEASE "-O2 -flto")
    set(CMAKE_EXE_LINKER_FLAGS_RELEASE "-flto")
    set(CMAKE_SHARED_LINKER_FLAGS_RELEASE "-flto")
    set(CMAKE_MODULE_LINKER_FLAGS_RELEASE "-flto")
endif()


include(${CMAKE_SOURCE_DIR}/cmake/embed_resources.cmake)

add_subdirectory(${CMAKE_SOURCE_DIR}/external/ZArchive)

set(SRC_DIR ${CMAKE_SOURCE_DIR}/src)

include_directories(
    ${SRC_DIR} 
)

set(SRC 
    ${SRC_DIR}/main.cpp
    
    ${SRC_DIR}/XGDLog.cpp
    ${SRC_DIR}/XGDException.cpp

    ${SRC_DIR}/InputHelper/InputHelper.cpp
    ${SRC_DIR}/InputHelper/InputHelper_FS.cpp

    ${SRC_DIR}/ImageReader/ImageReader.cpp
    ${SRC_DIR}/ImageReader/XisoReader/XisoReader.cpp
    ${SRC_DIR}/ImageReader/GoDReader/GoDReader.cpp
    ${SRC_DIR}/ImageReader/CCIReader/CCIReader.cpp
    ${SRC_DIR}/ImageReader/CSOReader/CSOReader.cpp

    ${SRC_DIR}/ImageWriter/ImageWriter.cpp
    ${SRC_DIR}/ImageWriter/XisoWriter/XisoWriter.cpp
    ${SRC_DIR}/ImageWriter/GoDWriter/GoDWriter.cpp
    ${SRC_DIR}/ImageWriter/CCIWriter/CCIWriter.cpp
    ${SRC_DIR}/ImageWriter/ZARWriter/ZARWriter.cpp
    ${SRC_DIR}/ImageWriter/CSOWriter/CSOWriter.cpp

    ${SRC_DIR}/ImageExtractor/ImageExtractor.cpp

    ${SRC_DIR}/ZARExtractor/ZARExtractor.cpp

    ${SRC_DIR}/Executable/ExeTool.cpp
    ${SRC_DIR}/Executable/AttachXbeTool.cpp

    ${SRC_DIR}/TitleHelper/TitleHelper.cpp
    ${SRC_DIR}/TitleHelper/TitleDatabase.cpp

    ${SRC_DIR}/AvlTree/AvlTree.cpp
    ${SRC_DIR}/AvlTree/AvlTree_Calculate.cpp
    ${SRC_DIR}/AvlTree/AvlTree_Traverse.cpp
    ${SRC_DIR}/AvlTree/AvlTree_Create.cpp
    ${SRC_DIR}/AvlTree/AvlIterator.cpp

    ${SRC_DIR}/SplitFStream/SplitIFStream.cpp
    ${SRC_DIR}/SplitFStream/SplitOFStream.cpp

    ${SRC_DIR}/Utils/EndianUtils.cpp
    ${SRC_DIR}/Utils/StringUtils.cpp

    ${SRC_DIR}/Formats/Xiso.cpp
)

if (ENABLE_GUI)

    list(APPEND SRC
        ${SRC_DIR}/GUI/MainFrame.cpp
        ${SRC_DIR}/GUI/MainFrame_Create.cpp
        ${SRC_DIR}/GUI/MainFrame_Log.cpp
    )

    add_definitions(-DENABLE_GUI)

    if (WIN32)
        add_executable(${PROJECT_NAME} WIN32 ${SRC} resources/resource.rc)
    elseif(UNIX)
        add_executable(${PROJECT_NAME} ${SRC})
    endif()

else()

    add_executable(${PROJECT_NAME} ${SRC})

endif()

if (WIN32)

    find_package(lz4 CONFIG REQUIRED)
    find_package(zstd CONFIG REQUIRED)
    find_package(nlohmann_json CONFIG REQUIRED)
    if(NOT ENABLE_GUI)
        find_package(CLI11 CONFIG REQUIRED)
        target_link_libraries(${PROJECT_NAME} PRIVATE CLI11::CLI11)
    endif()
    find_package(OpenSSL CONFIG REQUIRED)
    find_package(CURL REQUIRED)
    if(ENABLE_GUI)
        find_package(wxWidgets CONFIG REQUIRED)
        target_link_libraries(${PROJECT_NAME} PRIVATE wx::core wx::base)
    endif()

    target_link_libraries(${PROJECT_NAME} PRIVATE
        zarchive

        lz4::lz4
        zstd::libzstd
        nlohmann_json::nlohmann_json
        OpenSSL::SSL 
        OpenSSL::Crypto
        CURL::libcurl
    )

    if(MSVC)
        target_compile_options(zarchive PRIVATE /wd4244)
    endif()

elseif(UNIX)

    set(JSON_HPP_URL "https://github.com/nlohmann/json/releases/download/v3.11.2/json.hpp")
    set(JSON_DIR "${CMAKE_SOURCE_DIR}/external/nlohmann")
    set(JSON_HPP_PATH "${JSON_DIR}/json.hpp")

    set(CLI11_URL "https://github.com/CLIUtils/CLI11/releases/download/v2.4.2/CLI11.hpp")
    set(CLI11_DIR "${CMAKE_SOURCE_DIR}/external/CLI")
    set(CLI11_HEADER "${CLI11_DIR}/CLI.hpp")

    file(MAKE_DIRECTORY ${JSON_DIR})
    file(MAKE_DIRECTORY ${CLI11_DIR})

    # Publish downloaded headers only after a successful HTTPS transfer.
    function(fetch_header url destination)
        if(EXISTS "${destination}")
            file(SIZE "${destination}" header_size)
            if(header_size GREATER 0)
                return()
            endif()
        endif()
        message(STATUS "Downloading ${url}")
        file(DOWNLOAD "${url}" "${destination}.tmp"
            TLS_VERIFY ON TIMEOUT 120 STATUS download_status)
        list(GET download_status 0 status_code)
        if(NOT status_code EQUAL 0)
            file(REMOVE "${destination}.tmp")
            message(FATAL_ERROR "Header download failed: ${download_status}")
        endif()
        file(SIZE "${destination}.tmp" header_size)
        if(header_size EQUAL 0)
            file(REMOVE "${destination}.tmp")
            message(FATAL_ERROR "Downloaded an empty header: ${url}")
        endif()
        file(RENAME "${destination}.tmp" "${destination}")
    endfunction()

    fetch_header("${JSON_HPP_URL}" "${JSON_HPP_PATH}")
    if(NOT ENABLE_GUI)
        fetch_header("${CLI11_URL}" "${CLI11_HEADER}")
    endif()

    find_package(PkgConfig REQUIRED)
    set(ENV{PKG_CONFIG_PATH} "/usr/local/lib/pkgconfig:$ENV{PKG_CONFIG_PATH}")

    pkg_check_modules(LZ4 REQUIRED liblz4)
    pkg_check_modules(ZSTD REQUIRED libzstd)
    find_package(OpenSSL REQUIRED)
    find_package(CURL REQUIRED)
    if(ENABLE_GUI)
        find_package(wxWidgets REQUIRED COMPONENTS core base)
        include(${wxWidgets_USE_FILE})
        target_link_libraries(${PROJECT_NAME} PRIVATE ${wxWidgets_LIBRARIES})
    endif()

    include_directories(
        ${CMAKE_SOURCE_DIR}/external
        ${LZ4_INCLUDE_DIRS} 
        ${ZSTD_INCLUDE_DIRS} 
        ${OPENSSL_INCLUDE_DIR} 
        ${CURL_INCLUDE_DIRS} 
    )

    link_directories(
        ${LZ4_LIBRARY_DIRS} 
        ${ZSTD_LIBRARY_DIRS} 
        ${OPENSSL_LIBRARIES} 
        ${CURL_LIBRARIES} 
    )

    target_link_libraries(${PROJECT_NAME} PRIVATE 
        zarchive 
        ${LZ4_LIBRARIES} 
        ${ZSTD_LIBRARIES} 
        ${OPENSSL_LIBRARIES} 
        ${CURL_LIBRARIES} 
    )

else()

    message(FATAL_ERROR "Unsupported system: ${CMAKE_SYSTEM_NAME}")

endif()



# Optional, network-free metadata unit tests (same JSON dependency as XGDTool).
option(XGDTOOL_BUILD_TESTS "Build XGDTool unit tests" OFF)
if(XGDTOOL_BUILD_TESTS)
    enable_testing()
    add_executable(test_title_database
        tests/test_title_database.cpp
        ${SRC_DIR}/TitleHelper/TitleDatabase.cpp
    )
    target_include_directories(test_title_database PRIVATE ${SRC_DIR})
    if(WIN32)
        target_link_libraries(test_title_database PRIVATE nlohmann_json::nlohmann_json)
    else()
        target_include_directories(test_title_database PRIVATE ${CMAKE_SOURCE_DIR}/external)
    endif()
    add_test(NAME title_database
        COMMAND test_title_database "${CMAKE_CURRENT_BINARY_DIR}")
    add_executable(test_unity_response tests/test_unity_response.cpp)
    target_include_directories(test_unity_response PRIVATE ${SRC_DIR})
    if(WIN32)
        target_link_libraries(test_unity_response PRIVATE nlohmann_json::nlohmann_json)
    else()
        target_include_directories(test_unity_response PRIVATE ${CMAKE_SOURCE_DIR}/external)
    endif()
    add_test(NAME unity_response COMMAND test_unity_response)
    add_executable(test_output_stage
        tests/test_output_stage.cpp
        ${SRC_DIR}/SplitFStream/SplitOFStream.cpp
    )
    target_include_directories(test_output_stage PRIVATE ${SRC_DIR})
    add_test(NAME output_stage COMMAND test_output_stage "${CMAKE_CURRENT_BINARY_DIR}")
    find_package(Threads REQUIRED)
    add_executable(test_processing_control tests/test_processing_control.cpp)
    target_include_directories(test_processing_control PRIVATE ${SRC_DIR})
    target_link_libraries(test_processing_control PRIVATE Threads::Threads)
    add_test(NAME processing_control COMMAND test_processing_control "${CMAKE_CURRENT_BINARY_DIR}")
    set_tests_properties(processing_control PROPERTIES TIMEOUT 20)
    add_executable(test_extraction_paths tests/test_extraction_paths.cpp)
    target_include_directories(test_extraction_paths PRIVATE ${SRC_DIR})
    add_test(NAME extraction_paths COMMAND test_extraction_paths "${CMAKE_CURRENT_BINARY_DIR}")
    add_executable(test_game_list_csv tests/test_game_list_csv.cpp)
    target_include_directories(test_game_list_csv PRIVATE ${SRC_DIR})
    add_test(NAME game_list_csv COMMAND test_game_list_csv)
    add_executable(test_queue_selection tests/test_queue_selection.cpp)
    target_include_directories(test_queue_selection PRIVATE ${SRC_DIR})
    add_test(NAME queue_selection COMMAND test_queue_selection)
endif()
