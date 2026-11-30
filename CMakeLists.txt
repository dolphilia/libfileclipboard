cmake_minimum_required(VERSION 3.24)
project(fileclipboard VERSION 0.1.0 LANGUAGES C)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
include(CTest)

option(FILECLIPBOARD_BUILD_EXAMPLE "Build the paste example" ON)

set(fileclipboard_core_sources src/core.c src/result.c)

if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    enable_language(OBJC)
    set(fileclipboard_platform_sources src/macos.m)
    set(fileclipboard_platform_libraries
        "$<LINK_LIBRARY:FRAMEWORK,AppKit>"
        "$<LINK_LIBRARY:FRAMEWORK,CoreFoundation>"
    )
elseif(WIN32)
    set(fileclipboard_platform_sources src/windows.c)
    set(fileclipboard_platform_libraries user32 shell32)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(FILECLIPBOARD_LINUX REQUIRED IMPORTED_TARGET xcb xcb-xfixes wayland-client)
    set(fileclipboard_platform_sources src/linux.c src/x11.c src/wayland.c)
    set(fileclipboard_platform_libraries PkgConfig::FILECLIPBOARD_LINUX)
    if(NOT BUILD_SHARED_LIBS)
        set(fileclipboard_package_needs_pkgconfig TRUE)
    endif()
else()
    message(FATAL_ERROR "libfileclipboard supports macOS, Windows, and Linux.")
endif()

function(fileclipboard_configure_target target)
    set_target_properties(${target} PROPERTIES
        C_STANDARD 17
        C_STANDARD_REQUIRED YES
        C_EXTENSIONS NO
        OBJC_STANDARD 17
        OBJC_STANDARD_REQUIRED YES
        OBJC_EXTENSIONS NO
    )
    target_compile_options(${target} PRIVATE
        "$<$<COMPILE_LANGUAGE:OBJC>:-fobjc-arc>"
        "$<$<C_COMPILER_ID:MSVC>:/utf-8>"
    )
endfunction()

add_library(fileclipboard ${fileclipboard_core_sources} ${fileclipboard_platform_sources})
add_library(fileclipboard::fileclipboard ALIAS fileclipboard)
fileclipboard_configure_target(fileclipboard)
set_target_properties(fileclipboard PROPERTIES
    C_VISIBILITY_PRESET hidden
    OBJC_VISIBILITY_PRESET hidden
    VERSION ${PROJECT_VERSION}
    SOVERSION ${PROJECT_VERSION_MAJOR}
)
target_include_directories(fileclipboard PUBLIC
    "$<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>"
    "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>"
)
target_link_libraries(fileclipboard PRIVATE ${fileclipboard_platform_libraries})
if(WIN32 AND BUILD_SHARED_LIBS)
    target_compile_definitions(fileclipboard PRIVATE FILECLIPBOARD_BUILDING_DLL
        INTERFACE FILECLIPBOARD_USING_DLL)
endif()

if(FILECLIPBOARD_BUILD_EXAMPLE AND CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    add_executable(fileclipboard_example MACOSX_BUNDLE examples/macos.m)
    fileclipboard_configure_target(fileclipboard_example)
    set_target_properties(fileclipboard_example PROPERTIES
        MACOSX_BUNDLE_BUNDLE_NAME "libfileclipboard Example"
        MACOSX_BUNDLE_GUI_IDENTIFIER "org.libfileclipboard.example"
        MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
    )
    target_link_libraries(fileclipboard_example PRIVATE
        fileclipboard::fileclipboard ${fileclipboard_platform_libraries}
    )
elseif(FILECLIPBOARD_BUILD_EXAMPLE)
    add_executable(fileclipboard_example examples/read.c)
    fileclipboard_configure_target(fileclipboard_example)
    target_link_libraries(fileclipboard_example PRIVATE fileclipboard::fileclipboard)
endif()

set(fileclipboard_cmake_dir "${CMAKE_INSTALL_LIBDIR}/cmake/fileclipboard")
install(TARGETS fileclipboard EXPORT fileclipboard-targets
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
)
install(FILES include/fileclipboard/fileclipboard.h DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/fileclipboard")
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    install(FILES include/fileclipboard/x11.h include/fileclipboard/wayland.h
        DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/fileclipboard")
endif()
install(EXPORT fileclipboard-targets FILE fileclipboard-targets.cmake
    NAMESPACE fileclipboard:: DESTINATION "${fileclipboard_cmake_dir}"
)
configure_package_config_file(cmake/fileclipboard-config.cmake.in
    "${CMAKE_CURRENT_BINARY_DIR}/fileclipboard-config.cmake"
    INSTALL_DESTINATION "${fileclipboard_cmake_dir}"
)
write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/fileclipboard-config-version.cmake"
    COMPATIBILITY SameMinorVersion
)
install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/fileclipboard-config.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/fileclipboard-config-version.cmake"
    DESTINATION "${fileclipboard_cmake_dir}"
)

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
