find_package(Qt6 6.5 REQUIRED COMPONENTS Test)

function(studioflow_add_test target_name source_file)
    add_executable(${target_name} ${source_file})
    target_link_libraries(${target_name} PRIVATE ${ARGN} Qt6::Test)
    if(MSVC)
        target_compile_options(${target_name} PRIVATE /W4 /permissive- /utf-8)
    else()
        target_compile_options(${target_name} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME ${target_name} COMMAND ${target_name} -o -,txt)
endfunction()

studioflow_add_test(test_app_config test_app_config.cpp studioflow_core)
studioflow_add_test(test_time test_time.cpp studioflow_time)
studioflow_add_test(test_timeline test_timeline.cpp studioflow_timeline)
studioflow_add_test(test_commands test_commands.cpp studioflow_commands)
studioflow_add_test(test_project test_project.cpp studioflow_project studioflow_commands)
studioflow_add_test(test_media_core test_media_core.cpp studioflow_media)
studioflow_add_test(test_media_cache test_media_cache.cpp studioflow_media)
studioflow_add_test(test_media_pipeline test_media_pipeline.cpp studioflow_media)
studioflow_add_test(test_media_relink test_media_relink.cpp studioflow_media)

if(STUDIOFLOW_ENABLE_FFMPEG)
    studioflow_add_test(test_media_ffmpeg test_media_ffmpeg.cpp studioflow_media_ffmpeg)

    foreach(_sf_dll IN LISTS STUDIOFLOW_FFMPEG_RUNTIME_DLLS)
        add_custom_command(TARGET test_media_ffmpeg POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${_sf_dll}"
                "$<TARGET_FILE_DIR:test_media_ffmpeg>"
            COMMENT "Copying FFmpeg runtime DLL ${_sf_dll} next to test_media_ffmpeg"
        )
    endforeach()

    if(EXISTS "${STUDIOFLOW_FFMPEG_BIN_PATH}")
        set_tests_properties(test_media_ffmpeg PROPERTIES
            ENVIRONMENT "STUDIOFLOW_FFMPEG_BIN=${STUDIOFLOW_FFMPEG_BIN_PATH}"
        )
    endif()
endif()
