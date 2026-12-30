cmake_minimum_required(VERSION 3.20)
project(vlc360_plugin CXX)

include(CTest)
option(VLC360_SANITIZE_TESTS "Run projection tests with address and undefined behavior sanitizers" OFF)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Link the MSVC runtime statically so the plugin does not need a matching
# VC++ redistributable on the target machine.
if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

set(FFMPEG_DIR "${CMAKE_SOURCE_DIR}/.deps/ffmpeg" CACHE PATH "FFmpeg shared development build root (Windows)")

add_library(insv360 MODULE
    src/plugin.cpp
    src/gpu_stitch.cpp
)

target_include_directories(insv360 PRIVATE src)
if(WIN32 OR APPLE)
    target_include_directories(insv360 PRIVATE third_party/vlc/include)
endif()

target_compile_definitions(insv360 PRIVATE
    MODULE_STRING=\"insv360\"
)

if(WIN32)
    target_include_directories(insv360 PRIVATE "${FFMPEG_DIR}/include")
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
    set(PLUGIN_SUFFIX ".dll")
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET libavcodec libavformat libavutil)
    find_package(Threads REQUIRED)
    target_link_libraries(insv360 PRIVATE PkgConfig::FFMPEG Threads::Threads)
    if(APPLE)
        target_link_options(insv360 PRIVATE "-Wl,-undefined,dynamic_lookup")
        set(PLUGIN_SUFFIX ".dylib")
    else()
        # Use the distribution's plugin ABI, including its time64 suffix.
        pkg_check_modules(VLC REQUIRED IMPORTED_TARGET vlc-plugin>=3 vlc-plugin<4)
        target_link_libraries(insv360 PRIVATE PkgConfig::VLC)
        target_link_options(insv360 PRIVATE "-Wl,-z,defs")
        set(PLUGIN_SUFFIX ".so")
    endif()
endif()

set_target_properties(insv360 PROPERTIES
    PREFIX "lib"
    OUTPUT_NAME "vlc360_plugin"
    SUFFIX "${PLUGIN_SUFFIX}"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)

if(BUILD_TESTING)
    add_executable(projection_tests tests/projection.cpp)
    target_include_directories(projection_tests PRIVATE src)
    if(MSVC)
        target_compile_definitions(projection_tests PRIVATE $<$<CONFIG:Release>:_ITERATOR_DEBUG_LEVEL=1>)
    else()
        target_compile_definitions(projection_tests PRIVATE _GLIBCXX_ASSERTIONS)
    endif()
    if(VLC360_SANITIZE_TESTS)
        target_compile_options(projection_tests PRIVATE -fsanitize=address,undefined
                               -fno-sanitize-recover=all -fno-omit-frame-pointer)
        target_link_options(projection_tests PRIVATE -fsanitize=address,undefined)
    endif()
    add_test(NAME projection COMMAND projection_tests)
endif()



