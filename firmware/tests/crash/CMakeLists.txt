cmake_minimum_required(VERSION 3.20.0)

find_package(
    Zephyr
    REQUIRED
    HINTS
    $ENV{ZEPHYR_BASE}
)

project(
    hs_test_crash
    LANGUAGES C
)

target_include_directories(
    app
    PRIVATE
    ../../src
)

target_sources(
    app
    PRIVATE
    src/main.c
    ../../src/crash/crash.c
    ../../src/crash/crash_log.c
    ../../src/crash/crash_report.c
    ../../src/storage/record.c
)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../cmake/warnings.cmake)
