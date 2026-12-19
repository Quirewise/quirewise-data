cmake_minimum_required(VERSION 3.21)
project(QuirewiseData VERSION 0.9.0 LANGUAGES C)

# Data provider. The v0.3 data codec is absorbed into src/v03 and compiled
# under the qwdata_* namespace; the XML helpers no longer collide with core.

option(QUIREWISE_BUILD_SHARED "Build Quirewise libraries as shared libraries" OFF)
if(QUIREWISE_BUILD_SHARED)
    set(QW_LIBRARY_TYPE SHARED)
else()
    set(QW_LIBRARY_TYPE STATIC)
endif()

include(CTest)
include(GNUInstallDirs)

if(NOT TARGET Quirewise::Core)
    if(QUIREWISE_CORE_SOURCE_DIR)
        add_subdirectory("${QUIREWISE_CORE_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/quirewise-core")
    else()
        find_package(QuirewiseCore CONFIG REQUIRED)
    endif()
endif()
if(NOT TARGET Quirewise::Types)
    if(QUIREWISE_TYPES_SOURCE_DIR)
        add_subdirectory("${QUIREWISE_TYPES_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/quirewise-types")
    else()
        find_package(QuirewiseTypes CONFIG REQUIRED)
    endif()
endif()
if(NOT TARGET Quirewise::Charset)
    if(QUIREWISE_CHARSET_SOURCE_DIR)
        add_subdirectory("${QUIREWISE_CHARSET_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/quirewise-charset")
    else()
        find_package(QuirewiseCharset CONFIG REQUIRED)
    endif()
endif()

file(GLOB_RECURSE QW_DATA_ABSORBED CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/v03/*.c")

add_library(quirewise_data ${QW_LIBRARY_TYPE}
    src/data_provider.c
    src/data_reader.c
    ${QW_DATA_ABSORBED})
add_library(Quirewise::Data ALIAS quirewise_data)
set_target_properties(quirewise_data PROPERTIES
    EXPORT_NAME Data
    POSITION_INDEPENDENT_CODE ON
    C_STANDARD 11
    C_STANDARD_REQUIRED ON)
target_compile_features(quirewise_data PUBLIC c_std_11)
target_compile_definitions(quirewise_data PRIVATE
    QUIREWISE_DATA_NO_VCARD_TABLE=1
    QUIREWISE_DATA_DATA_NO_VCARD_TABLE=1)
target_include_directories(quirewise_data
    PUBLIC
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
        "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>"
    PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/v03/data/src"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/v03/data/src/core"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/v03/data/src/formats/text")
target_link_libraries(quirewise_data
    PUBLIC Quirewise::Core
    PUBLIC Quirewise::Types Quirewise::Charset)

if(MSVC)
    target_compile_options(quirewise_data PRIVATE /W4)
else()
    target_compile_options(quirewise_data PRIVATE -Wall -Wextra -Wpedantic
        -Wshadow -Wstrict-prototypes -Wmissing-prototypes)
endif()

include(CMakePackageConfigHelpers)
install(TARGETS quirewise_data EXPORT QuirewiseDataTargets
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
install(DIRECTORY include/ DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}"
    PATTERN "internal" EXCLUDE)
install(FILES LICENSE README.md
    DESTINATION "${CMAKE_INSTALL_DATADIR}/doc/QuirewiseData")
install(EXPORT QuirewiseDataTargets
    FILE QuirewiseDataTargets.cmake
    NAMESPACE Quirewise::
    DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/QuirewiseData")
configure_package_config_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/QuirewiseDataConfig.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/QuirewiseDataConfig.cmake"
    INSTALL_DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/QuirewiseData")
write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/QuirewiseDataConfigVersion.cmake"
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMajorVersion)
install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/QuirewiseDataConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/QuirewiseDataConfigVersion.cmake"
    DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/QuirewiseData")

if(BUILD_TESTING)
    function(qw_data_test name source)
        add_executable(${name} ${source})
        target_compile_features(${name} PRIVATE c_std_11)
        target_link_libraries(${name} PRIVATE Quirewise::Data)
        add_test(NAME ${name} COMMAND ${name})
    endfunction()

    qw_data_test(quirewise_data_test tests/data_test.c)
    qw_data_test(quirewise_data_fuzz_smoke tests/data_fuzz_smoke.c)
    qw_data_test(quirewise_data_status_class_test tests/data_status_class_test.c)
    qw_data_test(quirewise_data_write_test tests/data_write_test.c)
    qw_data_test(quirewise_data_xml_entity_test tests/xml_entity_test.c)
    qw_data_test(quirewise_data_yaml_anchor_test tests/yaml_anchor_test.c)
    qw_data_test(quirewise_data_yaml_tag_test tests/yaml_tag_test.c)
endif()
