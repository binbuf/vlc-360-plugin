# Architecture

## Goal

Play raw dual-lens 360 recordings (Insta360 X4 `.insv` and GoPro MAX `.360`)
directly in VLC 3.x, with VLC's existing spherical renderer providing
interactive viewpoint control, zoom, seeking and audio.

## Implemented pipeline

```text
.insv / .360 file
  -> VLC input/access (file)
  -> insv360 demux module
       -> FFmpeg libavformat (MP4/MOV demux)
       -> FFmpeg libavcodec HEVC decoders (D3D11VA on Windows, software elsewhere)
       -> frame pairing by PTS, camera metadata validation
       -> projection / calibration / seam / horizon
       -> D3D11 GPU stitcher on Windows (or CPU fallback; CPU only on macOS/Linux)
       -> limited-range BT.709 NV12 equirectangular block_t
       -> stereo AAC packets passed through as a second ES
  -> VLC rawvideo decoder (pass-through) and AAC decoder
  -> VLC spherical vout (Direct3D11 or OpenGL) + audio output
```

The video elementary stream is declared as `VLC_CODEC_NV12` with
`PROJECTION_MODE_EQUIRECTANGULAR`, so VLC 3.0's built-in 360 renderer and
gesture handling apply without custom navigation code.

For both formats, `Open` sets `vfmt.video.pose.fov` before `es_out_Add()`.
The `--insv360-fov` option defaults to 110° horizontally and is clamped to
VLC's 20–150° range. Yaw, pitch and roll keep VLC's defaults. This initial
pose is stream metadata and leaves the stitched panorama unchanged.
VLC handles mouse dragging, arrow keys and Page Up/Down. The demuxer
does not reapply the starting pose on seek or pause/resume.

## Module layout

- `src/plugin.cpp`: VLC module descriptor, file validation, FFmpeg
  demux/decode, lens pairing, audio passthrough, seeking, PCR and timing,
  option handling, FFmpeg runtime loading.
- `src/projection.h`: camera projection, X4 unified lens model, GoPro MAX
  EAC mapping, seam field interpolation and seam matcher (ported from
  vr-theater-360).
- `src/recording.h`: Insta360 X4 tail-directory/protobuf parsing, gyro
  smoothing, GoPro GPMF gravity parsing (ported from vr-theater-360).
- `src/stitcher.h`: CPU sampling, seam profile extraction, X4 pose
  refinement, and multithreaded NV12 equirectangular stitching.
- `src/gpu_stitch.{h,cpp}`: Windows D3D11 HLSL port of the projection/seam
  math, sampling hardware NV12 frames and downloading limited-range NV12
  output. Non-Windows builds compile a stub and always use CPU stitching.
- `src/compat.h`: MSVC/VLC 3.0 header portability shims and POSIX includes.

## Input validation

The module accepts only local `.insv` / `.360` files whose signature matches
`ftypavc1` / `ftypmp41` respectively. It rejects (returning `VLC_EGENERIC`
so VLC can fall back to its MP4 demuxer):

- Insta360: anything other than two 3840x3840 HEVC tracks at 30000/1001 fps,
  stereo AAC, and X4 V3 metadata (model, sensor, layout, calibration and
  motion timing checks from `Recording::parse_x4`).
- GoPro MAX: anything other than two 4096x1344 HEVC tracks at 30000/1001 fps,
  stereo AAC, H19 firmware metadata, and a GPMF gravity stream.

## Timing and seeking

- Both lens decoders are drained after each packet; decoded frames are
  paired by `best_effort_timestamp` within half a frame. Mismatched older
  frames are dropped; unmatched tail frames at EOF are discarded (the MAX
  fixture has one extra frame in one track).
- Output timestamps are offset by `VLC_TS_0`; PCR is sent with emitted
  block PTS and never moves backwards.
- Audio packets are cloned and sent as `VLC_CODEC_MP4A` blocks with
  `AudioSpecificConfig` extradata from FFmpeg.
- `DEMUX_SET_TIME` / `DEMUX_SET_POSITION` flush both decoders, clear queues,
  reset the seam matcher, seek to the target with `AVSEEK_FLAG_BACKWARD`,
  drop pre-target frames, and decode forward to the first complete pair.
- `DEMUX_GET_TIME`, `DEMUX_GET_LENGTH`, `DEMUX_GET_POSITION`,
  `DEMUX_CAN_SEEK`, `DEMUX_CAN_PAUSE`, `DEMUX_CAN_CONTROL_PACE` and
  `DEMUX_GET_PTS_DELAY` are implemented.

## Stitching and rendering

For each synchronized pair:

1. On the first pair (X4 only, optional) refine the factory lens pose from
   the frame pair's luma (`refine_x4`).
2. Estimate the per-frame seam field (`SeamMatcher`) from luma profiles:
   384 ring points for X4, four 96-row tiles for MAX.
3. Look up gyro/GPMF gravity for the frame and build the horizon rotation.
4. Project each equirectangular output pixel to lens coordinates, blend the
   seam overlap, apply seam exposure correction, convert full-range camera
   YUV to limited-range BT.709, and write NV12.

The matcher samples 33 values per profile including both endpoints.
Interpolation returns the endpoint directly at either limit. X4 also
estimates a floating-point log gain grid with exact unity for matching
inputs. Both renderers currently use only the additive luma bias.

For MAX, the matcher measures the remaining luma difference at the cut
and its two neighbours after alignment and bias correction. It smooths
the result within each tile and over time. Where the lenses still disagree,
the CPU and D3D11 renderers widen the 2.5-pixel half-blend by up to 18
source pixels, subject to the cut position, disparity and chroma margin
inside the duplicated 64-column strip. A reset discards the previous width.

The D3D11 path samples hardware-decoded NV12 textures directly with a
full-screen shader (two passes: full-resolution Y target, half-resolution
UV target) and reads the result back through staging textures into the VLC
`block_t`. Texture dimensions are passed separately from visible dimensions
because D3D11VA allocates MAX textures at 4096x1408 while the visible frame is
4096x1344. The CPU path uses `std::thread` row partitioning and is used when
GPU/hardware decoding is unavailable or disabled.

VLC 3.x demuxers can only emit CPU `block_t` frames, so the GPU path still
performs a GPU-to-CPU readback. The seam matcher also needs CPU luma, so
hardware frames are downloaded for seam analysis when seam correction is
enabled.

## Measured behavior

On the development machine (Ryzen 9 7900X3D, RTX 4080, VLC 3.0.24) with
3840x1920 output:

- Insta360 X4 GPU path: ~2.3 ms/frame GPU stitch, ~2.4 ms/frame seam,
  ~10 ms/frame analysis download; 5 s headless playback produced 151 frames
  in ~6 s wall time with no PCR errors.
- GoPro MAX GPU path: ~2.2 ms/frame GPU stitch, ~0.9 ms/frame seam,
  ~4 ms/frame analysis download.
- CPU fallback: ~50-60 ms/frame at 3840x1920 (roughly 17 fps) with 16-24
  threads; default is GPU when available.
- GPU and CPU outputs agree at ~60 dB PSNR on both sample formats.

## Limitations and future work

- No zero-copy GPU-to-VLC-vout transport; VLC 3.x lacks the filter/vout
  hooks needed without writing a custom `vout_display` module.
- Seam matching could be moved to GPU or run on a reduced luma set to remove
  the per-frame hardware download.
- Older split Insta360 files, other camera models and DJI Osmo `.osv` are
  not integrated.
- Windows x64, Linux and macOS are supported with VLC 3.x. D3D11VA hardware
  decoding and GPU stitching are Windows-only; macOS and Linux use software
  HEVC decoding and CPU stitching. Only Windows x64 has been playback-tested;
  macOS and Linux are build-checked in CI.

## Packaging and release

- `tools/install.ps1` installs the plugin into `plugins\\demux`, copies the
  five FFmpeg runtime DLLs beside `vlc.exe` (not into the plugin scan path)
  and runs `vlc-cache-gen.exe`.
- `installer/vlc360.iss` is an Inno Setup 6 installer that bundles the plugin,
  FFmpeg runtime and documentation, validates that `vlc.exe` exists in the
  selected directory, and refreshes the VLC plugin cache.
- `tools/make-installer.ps1` compiles the installer to
  `dist\\vlc360-plugin-<version>-setup.exe`.
- `.github/workflows/release.yml` runs on `v*` tag pushes: it fetches
  FFmpeg, builds the Windows plugin, compiles the installer with Inno Setup and
  attaches it to the GitHub Release.
- `.github/workflows/build.yml` builds the plugin and runs synthetic CTest
  checks on Windows, Linux and macOS. Linux and macOS run the projection
  tests with address and undefined behavior sanitizers. The tests require
  no media or VLC process.

