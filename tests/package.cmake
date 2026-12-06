set(prefix "${work_dir}/install")
set(config_args)
set(ctest_config_args)
set(generator_args -G "${generator}")
if(config)
    list(APPEND config_args --config "${config}")
    list(APPEND ctest_config_args -C "${config}")
endif()
if(platform)
    list(APPEND generator_args -A "${platform}")
endif()
if(toolset)
    list(APPEND generator_args -T "${toolset}")
endif()

execute_process(
    COMMAND "${CMAKE_COMMAND}" --install "${library_build}" --prefix "${prefix}" ${config_args}
    COMMAND_ERROR_IS_FATAL ANY
)
execute_process(
    COMMAND "${CMAKE_COMMAND}" -S "${consumer_source}" -B "${work_dir}/build"
        ${generator_args} "-Dfileclipboard_DIR=${prefix}/${package_dir}"
        "-DCMAKE_PREFIX_PATH=${prefix}"
        "-Dlibcocoa_DIR=${libcocoa_dir}"
        "-DCMAKE_BUILD_TYPE=${config}"
    COMMAND_ERROR_IS_FATAL ANY
)
execute_process(
    COMMAND "${CMAKE_COMMAND}" --build "${work_dir}/build" ${config_args}
    COMMAND_ERROR_IS_FATAL ANY
)
if(CMAKE_HOST_WIN32)
    set(ENV{PATH} "${prefix}/${bin_dir};$ENV{PATH}")
endif()
execute_process(
    COMMAND "${CMAKE_CTEST_COMMAND}" --test-dir "${work_dir}/build" --output-on-failure
        ${ctest_config_args}
    COMMAND_ERROR_IS_FATAL ANY
)
