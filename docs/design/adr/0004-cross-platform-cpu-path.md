# ADR 0004 · Cross-platform CPU path for macOS and Linux

## Status

Accepted and implemented. [ADR 0006](0006-native-packages.md) supersedes
the release packaging, Linux SDK and CI verification decisions.

## Context

The projection, recording metadata, seam matching and CPU stitching code is
portable C++20. The Windows-specific pieces are D3D11VA hardware HEVC
decoding, D3D11 shader stitching, delay-loaded FFmpeg runtime DLLs and the
Windows import library. VLC 3.x supports dynamically loaded modules on
Windows, macOS and Linux.

## Decision

- Guard D3D11VA decoding and GPU stitching behind `_WIN32`; compile the
  existing non-Windows `GpuStitcher` stub on macOS and Linux.
- Use FFmpeg's software HEVC decoder and the CPU stitcher on macOS and Linux.
- Keep the Windows build path unchanged (MSVC delay-loaded FFmpeg runtime and
  bundled DLLs). On macOS and Linux, link against system FFmpeg libraries via
  `pkg-config` and use the vendored VLC 3.0.24 headers, producing
  `libvlc360_plugin.dylib` and `libvlc360_plugin.so` respectively.
- Keep the `insv360` module identifier, options, file validation and metadata
  behavior unchanged across platforms.
- Add a CI build matrix covering Windows, Linux and macOS.

## Consequences

- macOS and Linux currently use CPU-only playback (roughly 50-60 ms/frame at
  3840x1920 on the development machine), until platform hardware decode and
  GPU stitching paths are implemented.
- macOS and Linux binaries depend on system FFmpeg shared libraries; Windows
  remains self-contained with the installer-bundled FFmpeg DLLs.
- CI verifies compilation on all three platforms; runtime playback on macOS
  and Linux still requires manual validation against VLC 3.x.
