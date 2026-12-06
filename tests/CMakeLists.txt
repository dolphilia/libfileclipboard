set(core_sources ${fileclipboard_core_sources})
list(TRANSFORM core_sources PREPEND "${PROJECT_SOURCE_DIR}/")
set(platform_sources ${fileclipboard_platform_sources})
list(TRANSFORM platform_sources PREPEND "${PROJECT_SOURCE_DIR}/")

function(configure_library_test target)
    fileclipboard_configure_target(${target})
    target_include_directories(${target} PRIVATE
        "${PROJECT_SOURCE_DIR}/include" "${PROJECT_SOURCE_DIR}/src"
    )
endfunction()

add_executable(fileclipboard_core_test core.c ${core_sources})
configure_library_test(fileclipboard_core_test)
add_test(NAME fileclipboard.core COMMAND fileclipboard_core_test)
set_tests_properties(fileclipboard.core PROPERTIES LABELS core)

if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    add_executable(fileclipboard_macos_test macos.c ${core_sources} ${platform_sources})
    configure_library_test(fileclipboard_macos_test)
    target_link_libraries(fileclipboard_macos_test PRIVATE ${fileclipboard_platform_libraries})
    add_test(NAME fileclipboard.macos COMMAND fileclipboard_macos_test)
    set_tests_properties(fileclipboard.macos PROPERTIES LABELS macos)
elseif(WIN32)
    add_executable(fileclipboard_windows_test windows.c)
    configure_library_test(fileclipboard_windows_test)
    target_link_libraries(fileclipboard_windows_test PRIVATE
        fileclipboard::fileclipboard ${fileclipboard_platform_libraries}
    )
    option(FILECLIPBOARD_TEST_WINDOWS_CLIPBOARD "Test using the Windows session clipboard" OFF)
    if(FILECLIPBOARD_TEST_WINDOWS_CLIPBOARD)
        add_test(NAME fileclipboard.windows COMMAND fileclipboard_windows_test)
        set_tests_properties(fileclipboard.windows PROPERTIES LABELS windows RUN_SERIAL TRUE
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:fileclipboard>"
        )
    endif()
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_executable(fileclipboard_linux_test linux.c ${core_sources} ${platform_sources})
    configure_library_test(fileclipboard_linux_test)
    target_link_libraries(fileclipboard_linux_test PRIVATE ${fileclipboard_platform_libraries})
    add_test(NAME fileclipboard.linux COMMAND fileclipboard_linux_test)
    set_tests_properties(fileclipboard.linux PROPERTIES LABELS linux)

    add_executable(fileclipboard_x11_test x11.c)
    configure_library_test(fileclipboard_x11_test)
    target_link_libraries(fileclipboard_x11_test PRIVATE
        fileclipboard::fileclipboard ${fileclipboard_platform_libraries}
    )
    find_program(xvfb_run xvfb-run)
    if(xvfb_run)
        add_test(NAME fileclipboard.x11 COMMAND "${xvfb_run}" -a $<TARGET_FILE:fileclipboard_x11_test>)
        set_tests_properties(fileclipboard.x11 PROPERTIES LABELS x11 TIMEOUT 20)
    endif()

    pkg_check_modules(WAYLAND_SERVER QUIET IMPORTED_TARGET wayland-server)
    if(WAYLAND_SERVER_FOUND)
        add_executable(fileclipboard_wayland_test wayland.c)
        configure_library_test(fileclipboard_wayland_test)
        target_link_libraries(fileclipboard_wayland_test PRIVATE fileclipboard::fileclipboard
            ${fileclipboard_platform_libraries} PkgConfig::WAYLAND_SERVER
        )
        add_test(NAME fileclipboard.wayland COMMAND fileclipboard_wayland_test)
        set_tests_properties(fileclipboard.wayland PROPERTIES LABELS wayland TIMEOUT 20)
    endif()
endif()

if(NOT CMAKE_CROSSCOMPILING)
    set(package_build "${PROJECT_BINARY_DIR}")
    set(package_libcocoa_dir "${libcocoa_DIR}")
    if(fileclipboard_package_needs_libcocoa)
        get_target_property(libcocoa_imported libcocoa::libcocoa IMPORTED)
        if(NOT libcocoa_imported)
            # Install both libraries when the parent project builds libcocoa.
            set(package_build "${CMAKE_BINARY_DIR}")
            set(package_libcocoa_dir "")
        endif()
    endif()
    add_test(NAME fileclipboard.package COMMAND "${CMAKE_COMMAND}"
        "-Dlibrary_build=${package_build}"
        "-Dconsumer_source=${CMAKE_CURRENT_SOURCE_DIR}/consumer"
        "-Dwork_dir=${CMAKE_CURRENT_BINARY_DIR}/package"
        "-Dconfig=$<CONFIG>"
        "-Dgenerator=${CMAKE_GENERATOR}"
        "-Dplatform=${CMAKE_GENERATOR_PLATFORM}"
        "-Dtoolset=${CMAKE_GENERATOR_TOOLSET}"
        "-Dpackage_dir=${fileclipboard_cmake_dir}"
        "-Dbin_dir=${CMAKE_INSTALL_BINDIR}"
        "-Dlibcocoa_dir=${package_libcocoa_dir}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/package.cmake"
    )
    set_tests_properties(fileclipboard.package PROPERTIES LABELS package)
endif()
