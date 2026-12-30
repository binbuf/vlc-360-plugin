# ADR 0001 · VLC 3.x demux module emitting equirectangular raw video

## Status

Accepted and implemented.

## Context

VLC 3.0.24 has a built-in spherical renderer in its Direct3D11 and OpenGL
video outputs, driven by `video_format_t::projection_mode`, and handles
viewpoint gestures itself. Its video filter API receives frames from one
elementary stream on CPU; a filter cannot access the second lens track, and
VLC 3.x has no GPU filter infrastructure. Raw `.insv` / `.360` files contain
two independent HEVC tracks that must be decoded and combined.

## Decision

Implement a native C++ `demux` module (`insv360`) that:

1. Opens the file with FFmpeg and decodes both HEVC tracks internally.
2. Parses camera metadata and synchronizes frame pairs.
3. Stitches each pair into an equirectangular NV12 frame on CPU or D3D11.
4. Emits a raw `VLC_CODEC_NV12` video elementary stream marked
   `PROJECTION_MODE_EQUIRECTANGULAR`, plus a stereo AAC passthrough stream.

VLC's rawvideo decoder passes the frames to its existing spherical video
output, so no custom navigation UI or vout module is needed.

## Consequences

- Works with stock VLC 3.0.24 and reuses its 360 renderer and controls.
- VLC sees a normal raw video stream; seeking, duration, position, pause and
  audio are handled through standard demux controls.
- The demuxer owns decode, synchronization and stitching work on the input
  thread; it must keep per-frame work bounded to maintain real-time pacing.
- VLC 3.x raw video ES requires CPU frames, so even the GPU path must read
  back NV12 before handing it to VLC. A zero-copy path would require a custom
  `vout_display` module or VLC 4's GPU filter APIs.
- Only one video stream is exposed; lens switching/selection is not exposed
  separately.
