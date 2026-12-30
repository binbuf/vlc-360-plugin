cmake_minimum_required(VERSION 3.20)
project(vlc360_plugin CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Link the MSVC runtime statically so the plugin does not need a matching
# VC++ redistributable on the target machine.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

set(FFMPEG_DIR "${CMAKE_SOURCE_DIR}/.deps/ffmpeg" CACHE PATH "FFmpeg shared development build root")

add_library(insv360 MODULE
    src/plugin.cpp
    src/gpu_stitch.cpp
)

target_include_directories(insv360 PRIVATE
    src
    third_party/vlc/include
    "${FFMPEG_DIR}/include"
)

target_compile_definitions(insv360 PRIVATE
    MODULE_STRING=\"insv360\"
)

if(MSVC)
    target_link_options(insv360 PRIVATE
        /DELAYLOAD:avcodec-63.dll
        /DELAYLOAD:avformat-63.dll
        /DELAYLOAD:avutil-61.dll
    )
    target_compile_options(insv360 PRIVATE /utf-8 /EHsc /W3)
endif()

target_link_libraries(insv360 PRIVATE
    delayimp
    d3d11
    d3dcompiler
    dxgi
    "${CMAKE_SOURCE_DIR}/third_party/vlc/lib/libvlccore.lib"
    "${FFMPEG_DIR}/lib/msvc/avcodec.lib"
    "${FFMPEG_DIR}/lib/msvc/avformat.lib"
    "${FFMPEG_DIR}/lib/msvc/avutil.lib"
)

set_target_properties(insv360 PROPERTIES
    PREFIX "lib"
    OUTPUT_NAME "vlc360_plugin"
    SUFFIX ".dll"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)



