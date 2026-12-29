# Optional LGPL FFmpeg media backend (M2b).
# Included ONLY when STUDIOFLOW_ENABLE_FFMPEG=ON.
# Keeps all FFmpeg headers strictly PRIVATE to studioflow_media_ffmpeg.

set(FFMPEG_DIR "" CACHE PATH "Root directory of extracted FFmpeg win64-lgpl-shared archive (containing include/, lib/, bin/)")

set(_sf_ffmpeg_root "${FFMPEG_DIR}")
if(NOT _sf_ffmpeg_root AND DEFINED ENV{FFMPEG_DIR})
    set(_sf_ffmpeg_root "$ENV{FFMPEG_DIR}")
endif()

if(NOT _sf_ffmpeg_root)
    foreach(_prefix IN LISTS CMAKE_PREFIX_PATH)
        if(EXISTS "${_prefix}/include/libavformat/avformat.h")
            set(_sf_ffmpeg_root "${_prefix}")
            break()
        endif()
    endforeach()
endif()

if(NOT _sf_ffmpeg_root OR NOT EXISTS "${_sf_ffmpeg_root}/include/libavformat/avformat.h")
    message(FATAL_ERROR
        "STUDIOFLOW_ENABLE_FFMPEG=ON requires FFMPEG_DIR (or CMAKE_PREFIX_PATH) pointing to the "
        "extracted pinned FFmpeg lgpl-shared directory containing include/, lib/, and bin/."
    )
endif()

function(_sf_add_ffmpeg_imported target_name base_name dll_glob)
    find_library(_sf_lib_${base_name}
        NAMES ${base_name}
        PATHS "${_sf_ffmpeg_root}/lib"
        NO_DEFAULT_PATH
        REQUIRED
    )
    file(GLOB _sf_dlls "${_sf_ffmpeg_root}/bin/${dll_glob}")
    list(LENGTH _sf_dlls _sf_dll_count)
    if(NOT _sf_dll_count EQUAL 1)
        message(FATAL_ERROR "Expected exactly 1 DLL matching ${_sf_ffmpeg_root}/bin/${dll_glob}, found ${_sf_dll_count}: ${_sf_dlls}")
    endif()
    list(GET _sf_dlls 0 _sf_dll)

    add_library(${target_name} SHARED IMPORTED GLOBAL)
    set_target_properties(${target_name} PROPERTIES
        IMPORTED_IMPLIB "${_sf_lib_${base_name}}"
        IMPORTED_LOCATION "${_sf_dll}"
        INTERFACE_INCLUDE_DIRECTORIES "${_sf_ffmpeg_root}/include"
    )
    list(APPEND _SF_FFMPEG_RUNTIME_DLLS "${_sf_dll}")
    set(STUDIOFLOW_FFMPEG_RUNTIME_DLLS "${_SF_FFMPEG_RUNTIME_DLLS}" CACHE INTERNAL "FFmpeg runtime DLLs to deploy beside executables")
    set(_SF_FFMPEG_RUNTIME_DLLS "${_SF_FFMPEG_RUNTIME_DLLS}" PARENT_SCOPE)
endfunction()

set(_SF_FFMPEG_RUNTIME_DLLS "")
_sf_add_ffmpeg_imported(FFmpeg::avutil     avutil     "avutil-60.dll")
_sf_add_ffmpeg_imported(FFmpeg::swresample swresample "swresample-6.dll")
_sf_add_ffmpeg_imported(FFmpeg::swscale    swscale    "swscale-9.dll")
_sf_add_ffmpeg_imported(FFmpeg::avcodec    avcodec    "avcodec-62.dll")
_sf_add_ffmpeg_imported(FFmpeg::avformat   avformat   "avformat-62.dll")

set(STUDIOFLOW_FFMPEG_BIN_PATH "${_sf_ffmpeg_root}/bin/ffmpeg.exe" CACHE INTERNAL "Path to pinned ffmpeg.exe for integration tests")

add_library(studioflow_media_ffmpeg STATIC
    FFmpegRaii.h
    FFmpegCommon.h
    FFmpegCommon.cpp
    FFmpegProber.h
    FFmpegProber.cpp
    FFmpegThumbnailer.h
    FFmpegThumbnailer.cpp
    FFmpegWaveformer.h
    FFmpegWaveformer.cpp
)

target_include_directories(studioflow_media_ffmpeg
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/../..
)

target_include_directories(studioflow_media_ffmpeg SYSTEM
    PRIVATE
        "${_sf_ffmpeg_root}/include"
)

target_link_libraries(studioflow_media_ffmpeg
    PUBLIC
        studioflow_media
    PRIVATE
        FFmpeg::avformat
        FFmpeg::avcodec
        FFmpeg::avutil
        FFmpeg::swscale
        FFmpeg::swresample
)

studioflow_enable_warnings(studioflow_media_ffmpeg)
