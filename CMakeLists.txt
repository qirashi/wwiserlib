cmake_minimum_required(VERSION 3.25)

project(wwiserlib
    VERSION 1.0.0
    DESCRIPTION "C++ port of the wwiser Wwise bank parser"
    LANGUAGES CXX)

option(WWISER_BUILD_TOOLS "Build wwiser-dump and wwiser-pck" ${PROJECT_IS_TOP_LEVEL})
option(WWISER_BUILD_TESTS "Build unit tests" ${PROJECT_IS_TOP_LEVEL})
option(WWISER_INSTALL "Generate install rules" ${PROJECT_IS_TOP_LEVEL})

add_library(wwiser_warnings INTERFACE)
if(MSVC)
    target_compile_options(wwiser_warnings INTERFACE /W4 /permissive- /utf-8)
else()
    target_compile_options(wwiser_warnings INTERFACE -Wall -Wextra -Wpedantic)
endif()

add_library(wwiser
    src/value.cpp
    src/format.cpp
    src/reader.cpp
    src/node.cpp
    src/encode.cpp
    src/writer.cpp
    src/bank_edit.cpp
    src/media_edit.cpp
    src/music_length.cpp
    src/references.cpp
    src/wem.cpp
    src/package.cpp
    src/finder.cpp
    src/hierarchy.cpp
    src/layout_check.cpp
    src/xml_dumper.cpp
    src/defs/defs.cpp
    src/defs/versions.cpp
    src/defs/luts.cpp
    src/names/fnv.cpp
    src/names/hash_name.cpp
    src/names/name_db.cpp
    src/names/name_files.cpp
    src/names/names.cpp
    src/names/soundbanks_info.cpp
    src/names/sqlite_file.cpp
    src/names/text.cpp
    src/parser/bank_parser.cpp
    src/parser/chunks.cpp
    src/parser/hirc.cpp
    src/parser/hirc/bus.cpp
    src/parser/hirc/classes.cpp
    src/parser/hirc/common.cpp
    src/parser/hirc/containers.cpp
    src/parser/hirc/effects.cpp
    src/parser/hirc/events.cpp
    src/parser/hirc/music.cpp
    src/parser/parser.cpp
    src/parser/plugin_params.cpp
    src/parser/plugins.cpp
    src/parser/settings.cpp
)
add_library(wwiser::wwiser ALIAS wwiser)

target_include_directories(wwiser PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>)
target_compile_features(wwiser PUBLIC cxx_std_20)
target_link_libraries(wwiser PRIVATE $<BUILD_INTERFACE:wwiser_warnings>)

set(WWISER_TOOLS wwiser-dump wwiser-pck)
if(WWISER_BUILD_TOOLS)
    foreach(tool IN LISTS WWISER_TOOLS)
        add_executable(${tool} apps/${tool}/main.cpp)
        target_link_libraries(${tool} PRIVATE wwiser::wwiser wwiser_warnings)
        if(WIN32 AND NOT MSVC)
            # wmain for Unicode paths; static runtime so the exe runs without GCC's DLLs.
            target_link_options(${tool} PRIVATE -municode -static)
        endif()
    endforeach()
endif()

if(WWISER_INSTALL)
    include(GNUInstallDirs)
    include(CMakePackageConfigHelpers)

    install(TARGETS wwiser EXPORT wwiser-targets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
    install(FILES LICENSE DESTINATION .)

    # find_package(wwiser) -> wwiser::wwiser
    set(config_dir ${CMAKE_INSTALL_LIBDIR}/cmake/wwiser)
    install(EXPORT wwiser-targets NAMESPACE wwiser:: DESTINATION ${config_dir})
    write_basic_package_version_file(${CMAKE_CURRENT_BINARY_DIR}/wwiser-config-version.cmake
        COMPATIBILITY SameMajorVersion)
    install(FILES cmake/wwiser-config.cmake ${CMAKE_CURRENT_BINARY_DIR}/wwiser-config-version.cmake
        DESTINATION ${config_dir})

    if(WWISER_BUILD_TOOLS)
        install(TARGETS ${WWISER_TOOLS} RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    endif()
endif()

if(WWISER_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
