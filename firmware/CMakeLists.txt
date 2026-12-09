cmake_minimum_required(VERSION 3.20.0)

find_package(
    Zephyr
    REQUIRED
    HINTS
    $ENV{ZEPHYR_BASE}
)

project(
    hydration_sensor
    LANGUAGES C
)

target_include_directories(
    app
    PRIVATE
    src
)

file(GLOB_RECURSE app_sources CONFIGURE_DEPENDS src/*.c)
if(NOT CONFIG_CRASH_REPORT)
    list(FILTER app_sources EXCLUDE REGEX "/src/crash/")
elseif(NOT CONFIG_CPU_CORTEX_M)
    list(FILTER app_sources EXCLUDE REGEX "/src/crash/crash_fatal\.c$")
endif()
target_sources(
    app
    PRIVATE
    ${app_sources}
)

if(CONFIG_CRASH_REPORT)
    include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/crash_report.cmake)
endif()

include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/warnings.cmake)
