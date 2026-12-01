cmake_minimum_required(VERSION 3.25)
project(cerfcore VERSION 1.0.0 LANGUAGES CXX)

set(CERFCORE_ENGINE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/libCerfEngine"
    CACHE PATH "The libCerfEngine checkout that the core builds against")
if(NOT TARGET cerfengine::cerfengine)
    add_subdirectory("${CERFCORE_ENGINE_DIR}" cerfengine EXCLUDE_FROM_ALL)
endif()

option(CERFCORE_DEV_MODE "Build the developer configuration (CERF_DEV_MODE=1)" ON)
option(CERFCORE_DEVICE_TRACES "Build the per-device trace files under src/tracing/<bundle>/"
       ${CERFCORE_DEV_MODE})

function(cerfcore_find_library var)
    if(DEFINED VCPKG_INSTALLED_DIR AND DEFINED VCPKG_TARGET_TRIPLET)
        set(triplet_dir "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}")
        find_library(${var}_RELEASE NAMES ${ARGN} PATHS "${triplet_dir}/lib" NO_DEFAULT_PATH REQUIRED)
        set(debug_names)
        foreach(name IN LISTS ARGN)
            list(APPEND debug_names ${name} ${name}d)
        endforeach()
        find_library(${var}_DEBUG NAMES ${debug_names} PATHS "${triplet_dir}/debug/lib" NO_DEFAULT_PATH)
        if(${var}_DEBUG)
            set(${var} "$<IF:$<CONFIG:Debug>,${${var}_DEBUG},${${var}_RELEASE}>" PARENT_SCOPE)
        else()
            set(${var} "${${var}_RELEASE}" PARENT_SCOPE)
        endif()
    else()
        find_library(${var} NAMES ${ARGN} REQUIRED)
    endif()
endfunction()

find_package(nlohmann_json CONFIG REQUIRED)
find_path(CERFCORE_SLIRP_INCLUDE_DIR slirp/libslirp.h REQUIRED)
cerfcore_find_library(CERFCORE_SLIRP_LIBRARY slirp)
file(STRINGS "${CERFCORE_SLIRP_INCLUDE_DIR}/slirp/libslirp-version.h" cerfcore_slirp_version
     REGEX "^#define SLIRP_(MAJOR|MINOR|MICRO)_VERSION [0-9]+")
string(REGEX REPLACE
       "^.*SLIRP_MAJOR_VERSION ([0-9]+).*SLIRP_MINOR_VERSION ([0-9]+).*SLIRP_MICRO_VERSION ([0-9]+).*$"
       "\\1.\\2.\\3" cerfcore_slirp_version "${cerfcore_slirp_version}")
if(cerfcore_slirp_version VERSION_LESS 4.9)
    message(FATAL_ERROR "libCerfCore needs libslirp 4.9 or newer, found ${cerfcore_slirp_version} "
                        "in ${CERFCORE_SLIRP_INCLUDE_DIR}")
endif()
set(cerfcore_slirp_libraries "${CERFCORE_SLIRP_LIBRARY}")
if(WIN32)
    cerfcore_find_library(CERFCORE_GLIB_LIBRARY glib-2.0)
    cerfcore_find_library(CERFCORE_INTL_LIBRARY intl)
    cerfcore_find_library(CERFCORE_ICONV_LIBRARY iconv)
    cerfcore_find_library(CERFCORE_PCRE2_LIBRARY pcre2-8)
    list(APPEND cerfcore_slirp_libraries "${CERFCORE_GLIB_LIBRARY}" "${CERFCORE_INTL_LIBRARY}"
                                         "${CERFCORE_ICONV_LIBRARY}" "${CERFCORE_PCRE2_LIBRARY}")
elseif(ANDROID)
    cerfcore_find_library(CERFCORE_GLIB_LIBRARY glib-2.0)
    cerfcore_find_library(CERFCORE_INTL_LIBRARY intl)
    cerfcore_find_library(CERFCORE_PCRE2_LIBRARY pcre2-8)
    list(APPEND cerfcore_slirp_libraries "${CERFCORE_GLIB_LIBRARY}" "${CERFCORE_INTL_LIBRARY}"
                                         "${CERFCORE_PCRE2_LIBRARY}" atomic m)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CERFCORE_SLIRP_LIBRARY MATCHES "\\.a$")
    cerfcore_find_library(CERFCORE_GLIB_LIBRARY glib-2.0)
    cerfcore_find_library(CERFCORE_PCRE2_LIBRARY pcre2-8)
    list(APPEND cerfcore_slirp_libraries "${CERFCORE_GLIB_LIBRARY}" "${CERFCORE_PCRE2_LIBRARY}" m)
    set(cerfcore_hidden_archives "")
    foreach(cerfcore_archive IN ITEMS "${CERFCORE_SLIRP_LIBRARY}" "${CERFCORE_GLIB_LIBRARY}"
                                      "${CERFCORE_PCRE2_LIBRARY}")
        get_filename_component(cerfcore_archive_name "${cerfcore_archive}" NAME)
        list(APPEND cerfcore_hidden_archives "${cerfcore_archive_name}")
    endforeach()
    list(JOIN cerfcore_hidden_archives ":" cerfcore_hidden_archives)
elseif(APPLE AND CERFCORE_SLIRP_LIBRARY MATCHES "\\.a$")
    cerfcore_find_library(CERFCORE_GLIB_LIBRARY glib-2.0)
    cerfcore_find_library(CERFCORE_INTL_LIBRARY intl)
    cerfcore_find_library(CERFCORE_PCRE2_LIBRARY pcre2-8)
    list(APPEND cerfcore_slirp_libraries "${CERFCORE_GLIB_LIBRARY}" "${CERFCORE_INTL_LIBRARY}"
                                         "${CERFCORE_PCRE2_LIBRARY}" resolv iconv m
                                         "-framework Foundation" "-framework CoreFoundation"
                                         "-framework AppKit" "-framework Carbon")
endif()

find_path(CERFCORE_AVCODEC_INCLUDE_DIR libavcodec/avcodec.h REQUIRED)
cerfcore_find_library(CERFCORE_AVCODEC_LIBRARY avcodec)
cerfcore_find_library(CERFCORE_SWRESAMPLE_LIBRARY swresample)
cerfcore_find_library(CERFCORE_AVUTIL_LIBRARY avutil)
set(cerfcore_ffmpeg_libraries "${CERFCORE_AVCODEC_LIBRARY}" "${CERFCORE_SWRESAMPLE_LIBRARY}"
                              "${CERFCORE_AVUTIL_LIBRARY}")
if(WIN32)
    list(APPEND cerfcore_ffmpeg_libraries mfuuid ole32 strmiids user32 bcrypt)
elseif(ANDROID)
    list(APPEND cerfcore_ffmpeg_libraries m atomic android mediandk)
elseif(APPLE)
    list(APPEND cerfcore_ffmpeg_libraries m "-framework AudioToolbox" "-framework VideoToolbox"
                                          "-framework CoreFoundation" "-framework CoreMedia"
                                          "-framework CoreVideo" "-framework CoreServices")
else()
    find_package(Threads REQUIRED)
    list(APPEND cerfcore_ffmpeg_libraries Threads::Threads m)
endif()

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/cerfcore_host_sources.cmake")
file(GLOB_RECURSE cerfcore_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
cerfcore_select_host_sources(cerfcore_sources)
if(NOT CERFCORE_DEVICE_TRACES)
    list(FILTER cerfcore_sources EXCLUDE REGEX "/src/tracing/[^/]+/(.*/)?[^/]+\\.cpp$")
endif()

find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(cerfcore_sad_dir "${CMAKE_CURRENT_SOURCE_DIR}/sad")
set(cerfcore_db_dir "${CMAKE_CURRENT_SOURCE_DIR}/db")
set(cerfcore_install_layout_header "${CMAKE_CURRENT_SOURCE_DIR}/include/cerfcore/core/install_layout_text.h")
file(STRINGS "${cerfcore_install_layout_header}" cerfcore_db_json_define REGEX "^#define CERF_DB_JSON_NAME ")
string(REGEX REPLACE "^#define CERF_DB_JSON_NAME +\"([^\"]+)\".*$" "\\1" cerfcore_db_json_name
       "${cerfcore_db_json_define}")
set(CERFCORE_DB_JSON "${CMAKE_CURRENT_BINARY_DIR}/${cerfcore_db_json_name}" CACHE INTERNAL
    "The compiled board database")
file(GLOB_RECURSE cerfcore_db_inputs CONFIGURE_DEPENDS "${cerfcore_db_dir}/*" "${cerfcore_sad_dir}/sad/*.py")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${cerfcore_db_inputs}
                                                                "${cerfcore_install_layout_header}")
execute_process(COMMAND "${Python3_EXECUTABLE}" -B -m sad "${cerfcore_db_dir}" json "${CERFCORE_DB_JSON}"
                WORKING_DIRECTORY "${cerfcore_sad_dir}"
                RESULT_VARIABLE cerfcore_db_rc)
if(NOT cerfcore_db_rc EQUAL 0)
    message(FATAL_ERROR "sad could not compile ${cerfcore_db_dir} (${cerfcore_db_rc})")
endif()
set(cerfcore_db_check "${CMAKE_CURRENT_SOURCE_DIR}/cmake/check_board_database.py")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${cerfcore_db_check}")
execute_process(COMMAND "${Python3_EXECUTABLE}" -B "${cerfcore_db_check}" "${CERFCORE_DB_JSON}"
                RESULT_VARIABLE cerfcore_db_check_rc)
if(NOT cerfcore_db_check_rc EQUAL 0)
    message(FATAL_ERROR "${cerfcore_db_dir} breaks a rule of the board database")
endif()

add_library(cerfcore STATIC ${cerfcore_sources})
add_library(cerfcore::cerfcore ALIAS cerfcore)
target_include_directories(cerfcore PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include"
                                    PRIVATE "${CERFCORE_SLIRP_INCLUDE_DIR}" "${CERFCORE_AVCODEC_INCLUDE_DIR}")
target_compile_features(cerfcore PUBLIC cxx_std_20)
if(CERFCORE_DEV_MODE)
    target_compile_definitions(cerfcore PUBLIC CERF_DEV_MODE=1)
else()
    target_compile_definitions(cerfcore PUBLIC CERF_DEV_MODE=0)
endif()
target_link_libraries(cerfcore PUBLIC "$<LINK_LIBRARY:WHOLE_ARCHIVE,cerfengine::cerfengine>"
                                      nlohmann_json::nlohmann_json
                               PRIVATE ${cerfcore_slirp_libraries} ${cerfcore_ffmpeg_libraries})
if(cerfcore_hidden_archives)
    target_link_options(cerfcore INTERFACE "LINKER:--exclude-libs,${cerfcore_hidden_archives}")
endif()

if(WIN32)
    target_compile_definitions(cerfcore PUBLIC UNICODE _UNICODE)
    target_link_libraries(cerfcore PUBLIC ws2_32 iphlpapi psapi dbghelp user32 advapi32)
elseif(ANDROID)
    target_link_libraries(cerfcore PRIVATE android)
elseif(APPLE)
    target_link_libraries(cerfcore PUBLIC "-framework CoreFoundation" "-framework IOKit")
endif()

if(MSVC)
    target_compile_options(cerfcore PRIVATE /W4 /WX /permissive- /utf-8 /MP /Gy /Oi)
else()
    target_compile_options(cerfcore PRIVATE -Wall -Wextra -Werror)
endif()

if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
    set(cerfcore_is_top_level ON)
else()
    set(cerfcore_is_top_level OFF)
endif()
option(CERFCORE_BUILD_TESTS "Build the libCerfCore tests" ${cerfcore_is_top_level})

if(CERFCORE_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
