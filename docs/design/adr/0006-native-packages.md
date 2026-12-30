# ADR 0006 · Package and exercise the installed VLC module

## Status

Accepted. Supersedes the macOS distribution, Linux SDK and CI portions of
[ADR 0004](0004-cross-platform-cpu-path.md).

## Context

A plugin can compile and export the upstream entry point yet fail to load.
Recent Debian and Ubuntu VLC packages use the time64 suffix
`vlc_entry__3_0_0ft64`. A Homebrew-linked macOS module also depends on the
specific library versions installed on the build machine. Modifying an
existing VLC.app would change its signed contents.

## Decision

- Build Linux modules against the distribution's VLC 3 plugin SDK and
  FFmpeg libraries. Generate one amd64 package per tested release with
  native dependencies and install in the VLC directory monitored by the
  distribution's plugin cache trigger. Build locally on other distributions.
- Ship an Apple silicon launcher that adds its bundled module to
  `VLC_PLUGIN_PATH` and executes the original VLC. Link the minimal LGPL
  FFmpeg build statically. Publish its exact source alongside the plugin.
  The module and launcher use ad hoc signatures. Developer ID signing and
  notarization require Apple credentials and remain pending.
- Keep the Windows installer and its bundled FFmpeg runtime. Produce each
  installer on its own build host. Verify the installed module, exercise a
  reinstall, run the VLC demux path and check removal before uploading.
  Publish those exact artifacts only after the complete matrix passes.

## Consequences

macOS users launch VLC 360 for camera playback. The original application
and its normal plugin cache are untouched. Linux package users receive
automatic dependency resolution. Manually installed modules rely on
VLC discovery at startup. The integration fixture reaches FFmpeg using a
truncated camera file. It cannot establish decoding quality, frame rate or
interactive navigation on real footage.
