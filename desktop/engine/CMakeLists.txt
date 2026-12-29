# StudioFlow Engine Libraries
# Pure C++20 / Qt6::Core only — zero FFmpeg, GPU, playback, or GUI dependencies in M1/M2a.

function(studioflow_enable_warnings target_name)
    if(MSVC)
        target_compile_options(${target_name} PRIVATE /W4 /permissive- /utf-8)
    else()
        target_compile_options(${target_name} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endfunction()

# 0. Shared foundational types (EntityId, ErrorCode, EngineError, Result<T>)
add_library(studioflow_common STATIC
    common/CommonTypes.h
    common/CommonTypes.cpp
)
target_include_directories(studioflow_common PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(studioflow_common PUBLIC Qt6::Core)
studioflow_enable_warnings(studioflow_common)

# 1. Exact rational time math & SMPTE timecode formatting (pure standard C++20)
add_library(studioflow_time STATIC
    time/RationalTime.h
    time/RationalTime.cpp
    time/Timecode.h
    time/Timecode.cpp
)
target_include_directories(studioflow_time PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
studioflow_enable_warnings(studioflow_time)

# 2. Timeline data model, invariant validation, and immutable snapshots
add_library(studioflow_timeline STATIC
    timeline/Types.h
    timeline/Model.h
    timeline/Model.cpp
    timeline/Validation.h
    timeline/Validation.cpp
    timeline/Snapshot.h
    timeline/Snapshot.cpp
)
target_include_directories(studioflow_timeline PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(studioflow_timeline PUBLIC studioflow_common studioflow_time Qt6::Core)
studioflow_enable_warnings(studioflow_timeline)

# 3. Undo/redo command stack, transactions, and timeline editing commands
add_library(studioflow_commands STATIC
    commands/IEditCommand.h
    commands/CommandStack.h
    commands/CommandStack.cpp
    commands/TimelineCommands.h
    commands/TimelineCommands.cpp
)
target_include_directories(studioflow_commands PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(studioflow_commands PUBLIC studioflow_timeline)
studioflow_enable_warnings(studioflow_commands)

# 4. Versioned .sfproj JSON serialization, validation, migrations, atomic save, autosave & lockfile
add_library(studioflow_project STATIC
    project/ProjectSerializer.h
    project/ProjectSerializer.cpp
)
target_include_directories(studioflow_project PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(studioflow_project PUBLIC studioflow_timeline Qt6::Core)
studioflow_enable_warnings(studioflow_project)

# 5. M2a Media Ingestion Core (FFmpeg-free & timeline-independent)
add_library(studioflow_media STATIC
    media/MediaErrors.h
    media/MediaTypes.h
    media/Interfaces.h
    media/PathUtils.h
    media/PathUtils.cpp
    media/MediaValidator.h
    media/MediaValidator.cpp
    media/MediaHasher.h
    media/MediaHasher.cpp
    media/AssetRegistry.h
    media/AssetRegistry.cpp
    media/WaveformFormat.h
    media/WaveformFormat.cpp
    media/MediaCache.h
    media/MediaCache.cpp
    media/RelinkService.h
    media/RelinkService.cpp
    media/ImportPipeline.h
    media/ImportPipeline.cpp
)
target_include_directories(studioflow_media PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(studioflow_media PUBLIC studioflow_common studioflow_time Qt6::Core)
studioflow_enable_warnings(studioflow_media)

# 6. Optional M2b LGPL FFmpeg media backend (strictly isolated; OFF by default)
if(STUDIOFLOW_ENABLE_FFMPEG)
    add_subdirectory(media/ffmpeg)
endif()
