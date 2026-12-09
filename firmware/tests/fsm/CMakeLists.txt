cmake_minimum_required(VERSION 3.20.0)

find_package(
    Zephyr
    REQUIRED
    HINTS
    $ENV{ZEPHYR_BASE}
)

project(
    hs_test_fsm
    LANGUAGES C
)

target_include_directories(
    app
    PRIVATE
    ../../src
)

file(GLOB fsm_sources CONFIGURE_DEPENDS ../../src/fsm/*.c)
target_sources(
    app
    PRIVATE
    src/main.c
    src/fakes.c
    ${fsm_sources}
    ../../src/uplink/uplink.c
    ../../src/ble/packet.c
    ../../src/common/enum_to_string.c
)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../cmake/warnings.cmake)
