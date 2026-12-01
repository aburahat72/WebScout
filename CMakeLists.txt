cmake_minimum_required(VERSION 3.20)

project(WebScout
    VERSION 0.1.0
    DESCRIPTION "A high-performance search engine built with C++20"
    LANGUAGES CXX
)

# ============================================================
# C++ Standard Configuration
# ============================================================

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# ============================================================
# Build Options
# ============================================================

option(WEBSCOUT_ENABLE_WARNINGS
    "Enable strict compiler warnings"
    ON
)

# ============================================================
# Compiler Warning Configuration
# ============================================================

function(webscout_set_warnings target_name)

    if(NOT WEBSCOUT_ENABLE_WARNINGS)
        return()
    endif()

    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")

        target_compile_options(${target_name} PRIVATE
            -Wall
            -Wextra
            -Wpedantic
            -Wconversion
            -Wshadow
        )

    elseif(MSVC)

        target_compile_options(${target_name} PRIVATE
            /W4
            /permissive-
        )

    endif()

endfunction()

# ============================================================
find_package(CURL REQUIRED)
find_package(LibXml2 REQUIRED)

# Core Library
# ============================================================

add_library(webscout_core STATIC
    src/core/application.cpp
    src/config/config.cpp
    src/crawler/crawler.cpp
    src/crawler/http_client.cpp
    src/crawler/html_parser.cpp
    src/crawler/robots_txt.cpp
    src/crawler/url.cpp
    src/crawler/url_frontier.cpp
    src/indexer/inverted_index.cpp
    src/indexer/tokenizer.cpp
    src/ranking/bm25.cpp
    src/search/query_engine.cpp
    src/storage/crawl_store.cpp
    src/storage/document_store.cpp
    src/utils/logger.cpp
    src/errors/error.cpp
)

add_library(WebScout::Core ALIAS webscout_core)

target_include_directories(webscout_core
    PUBLIC
        ${PROJECT_SOURCE_DIR}/include
)

target_link_libraries(webscout_core PUBLIC CURL::libcurl LibXml2::LibXml2)

webscout_set_warnings(webscout_core)

# ============================================================
# Main Executable
# ============================================================

add_executable(webscout
    src/main.cpp
)

target_link_libraries(webscout
    PRIVATE
        WebScout::Core
)

webscout_set_warnings(webscout)

# ============================================================
# Testing
# ============================================================

include(CTest)

if(BUILD_TESTING)
    find_package(GTest REQUIRED)

    add_subdirectory(tests/unit)
endif()

# ============================================================
# Build Information
# ============================================================

message(STATUS "====================================")
message(STATUS "          WebScout Build             ")
message(STATUS "====================================")
message(STATUS "Version:          ${PROJECT_VERSION}")
message(STATUS "C++ Standard:     C++${CMAKE_CXX_STANDARD}")
message(STATUS "Compiler:         ${CMAKE_CXX_COMPILER_ID}")
message(STATUS "Compiler Version: ${CMAKE_CXX_COMPILER_VERSION}")
message(STATUS "Build Type:       ${CMAKE_BUILD_TYPE}")
message(STATUS "Warnings:         ${WEBSCOUT_ENABLE_WARNINGS}")
message(STATUS "Testing:          ${BUILD_TESTING}")
message(STATUS "====================================")

# ============================================================
# HTTP Client Integration Tests
# ============================================================

if(BUILD_TESTING)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)

    add_executable(webscout_http_integration_tests
        tests/integration/test_http_client_integration.cpp
    )

    target_link_libraries(webscout_http_integration_tests
        PRIVATE
            WebScout::Core
            GTest::gtest_main
    )

    webscout_set_warnings(webscout_http_integration_tests)

    add_test(
        NAME HttpClientIntegration
        COMMAND
            ${Python3_EXECUTABLE}
            ${PROJECT_SOURCE_DIR}/tests/integration/http_test_server.py
            $<TARGET_FILE:webscout_http_integration_tests>
    )
endif()
