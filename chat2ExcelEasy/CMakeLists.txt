cmake_minimum_required(VERSION 3.15)
project(Chat2ExcelEasy LANGUAGES C CXX)

if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()

set(CHAT2EXCEL_LIB_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/../../libSource"
    CACHE PATH "Path to the OpenXLSX and cpp-microservice-scaffold source directories")

find_package(spdlog CONFIG REQUIRED)

set(OPENXLSX_CREATE_DOCS OFF CACHE BOOL "Build OpenXLSX documentation")
set(OPENXLSX_BUILD_SAMPLES OFF CACHE BOOL "Build OpenXLSX examples")
add_subdirectory("${CHAT2EXCEL_LIB_SOURCE}/OpenXLSX" openxlsx EXCLUDE_FROM_ALL)

# ExcelParser only needs the logger. The other scaffold modules have separate dependencies.
set(BITE_LOG_SOURCE "${CHAT2EXCEL_LIB_SOURCE}/cpp-microservice-scaffold/source")
add_library(chat2excel_bitelog STATIC "${BITE_LOG_SOURCE}/log.cc")
target_compile_features(chat2excel_bitelog PUBLIC cxx_std_17)
target_include_directories(chat2excel_bitelog PUBLIC "${BITE_LOG_SOURCE}")
target_link_libraries(chat2excel_bitelog PUBLIC spdlog::spdlog)

add_library(excel_parser STATIC source/execlParser.cc)
target_compile_features(excel_parser PUBLIC cxx_std_17)
target_include_directories(excel_parser PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/source")
target_link_libraries(excel_parser PRIVATE OpenXLSX::OpenXLSX chat2excel_bitelog)

include(CTest)
if(BUILD_TESTING)
    add_subdirectory(test/excelParserTest)
endif()

option(CHAT2EXCEL_BUILD_SERVER "Build the Chat2ExcelEasy web server" ON)
if(CHAT2EXCEL_BUILD_SERVER)
    include(FetchContent)
    find_package(CURL REQUIRED)
    find_package(OpenSSL REQUIRED)
    find_package(Threads REQUIRED)
    find_package(nlohmann_json 3.12 QUIET)
    find_package(httplib 0.72 QUIET)
    if(NOT TARGET nlohmann_json::nlohmann_json)
        FetchContent_Declare(json
            URL https://codeload.github.com/nlohmann/json/tar.gz/refs/tags/v3.12.0
            URL_HASH SHA256=4b92eb0c06d10683f7447ce9406cb97cd4b453be18d7279320f7b2f025c10187)
        FetchContent_MakeAvailable(json)
    endif()
    if(NOT TARGET httplib::httplib)
        FetchContent_Declare(httplib
            URL https://codeload.github.com/yhirose/cpp-httplib/tar.gz/refs/tags/v0.72.0
            URL_HASH SHA256=9de44ef21c61ed0ab09d2f3d3ee31fb3d51b7c2926c6da4623f409df8ba2f510)
        set(HTTPLIB_USE_OPENSSL_IF_AVAILABLE OFF)
        set(HTTPLIB_USE_ZLIB_IF_AVAILABLE OFF)
        set(HTTPLIB_USE_BROTLI_IF_AVAILABLE OFF)
        set(HTTPLIB_USE_ZSTD_IF_AVAILABLE OFF)
        set(HTTPLIB_USE_NON_BLOCKING_GETADDRINFO OFF)
        set(HTTPLIB_INSTALL OFF)
        FetchContent_MakeAvailable(httplib)
    endif()
    if(NOT TARGET miniz)
        find_package(miniz CONFIG REQUIRED)
        set(CHAT2EXCEL_MINIZ miniz::miniz)
    else()
        set(CHAT2EXCEL_MINIZ miniz)
    endif()

    add_executable(chat2excel_server source/server.cc source/model.cc)
    target_link_libraries(chat2excel_server PRIVATE excel_parser CURL::libcurl OpenSSL::Crypto
        Threads::Threads nlohmann_json::nlohmann_json httplib::httplib ${CHAT2EXCEL_MINIZ})
    set(CHAT2EXCEL_WEB_DIR "${CMAKE_CURRENT_SOURCE_DIR}/build/www")
    configure_file("${CHAT2EXCEL_WEB_DIR}/index.html" "${CMAKE_CURRENT_BINARY_DIR}/www/index.html" COPYONLY)
    foreach(asset IN ITEMS marked-18.4.2.umd.js purify-3.5.1.min.js
            marked-LICENSE dompurify-LICENSE dompurify-LICENSE-MPL)
        configure_file("${CHAT2EXCEL_WEB_DIR}/vendor/${asset}"
            "${CMAKE_CURRENT_BINARY_DIR}/www/vendor/${asset}" COPYONLY)
    endforeach()
    target_compile_definitions(chat2excel_server PRIVATE
        CHAT2EXCEL_WEB_DIR="${CMAKE_CURRENT_BINARY_DIR}/www")
endif()
