find_package(Git QUIET)
set(hs_git_version "unknown")
if(GIT_FOUND)
    execute_process(
        COMMAND ${GIT_EXECUTABLE} describe --always --dirty --tags
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        OUTPUT_VARIABLE hs_git_describe
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET
        RESULT_VARIABLE hs_git_result
    )
    if(hs_git_result EQUAL 0 AND NOT hs_git_describe STREQUAL "")
        set(hs_git_version ${hs_git_describe})
    endif()
endif()

target_compile_definitions(
    app
    PRIVATE
    HS_GIT_VERSION="${hs_git_version}"
)

zephyr_ld_options(-Wl,--build-id=sha1)
zephyr_linker_sources(ROM_SECTIONS ${CMAKE_CURRENT_LIST_DIR}/build_id.ld)
