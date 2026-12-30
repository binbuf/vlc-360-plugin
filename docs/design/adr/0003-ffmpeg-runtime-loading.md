# ADR 0003 · FFmpeg runtime loading outside VLC plugin paths

## Status

Accepted and implemented.

## Context

The plugin needs FFmpeg's libavformat/libavcodec/libavutil (and their
transitive DLLs). VLC 3.0 on Windows loads modules with
`LoadLibraryExW(..., LOAD_LIBRARY_SEARCH_SYSTEM32)` and recursively scans
every DLL under its plugin directories as a candidate VLC module. During
development:

- Placing FFmpeg DLLs in `VLC_PLUGIN_PATH` caused VLC to try to load them as
  plugins and crash.
- Static imports of FFmpeg DLLs failed to resolve because the plugin's
  dependency search did not include the FFmpeg directory.
- Link-time `#pragma comment(linker, "/DELAYLOAD:...")` was ignored by the
  MSVC linker; CMake `target_link_options(/DELAYLOAD:...)` with MSVC-format
  import libraries works.

## Decision

- Link FFmpeg imports as delay-loaded DLLs (`/DELAYLOAD:avcodec-63.dll`,
  `avformat-63.dll`, `avutil-61.dll`), with MSVC import libraries generated
  from the FFmpeg `.def` files.
- Before the first FFmpeg call in `Open`, locate and load the FFmpeg runtime
  DLLs explicitly with `LoadLibraryExW(..., LOAD_WITH_ALTERED_SEARCH_PATH)`
  from, in order:
  1. `INSV360_FFMPEG_DIR`
  2. the directory containing `vlc.exe`
  3. the directory containing the plugin DLL
- Install FFmpeg DLLs beside `vlc.exe` (or point `INSV360_FFMPEG_DIR` at
  `.deps\ffmpeg\bin` in development), never inside a VLC plugin scan
  directory.
- Fetch FFmpeg at build time (`tools/fetch-ffmpeg.ps1`) instead of vendoring
  large binaries; pin the FFmpeg-Builds autobuild URL and generate the
  MSVC import libraries from its `.def` files.

## Consequences

- VLC does not attempt to load FFmpeg DLLs as VLC plugins.
- The plugin is self-contained at runtime once the five FFmpeg DLLs are
  beside `vlc.exe` (or `INSV360_FFMPEG_DIR` is set).
- FFmpeg sonames are tied to the pinned build (`avcodec-63`, `avformat-63`,
  `avutil-61`, `swresample-7`, `swscale-10`); updating FFmpeg requires
  updating the delay-load names and import library generation.
- Building requires network access unless `.deps\ffmpeg` is already present.
