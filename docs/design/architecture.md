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
2. Estimate alignment from luma profiles and sample chroma at the resulting cut
   using 384 ring points for X4 or four independent 96-row tiles for MAX.
3. Look up gyro/GPMF gravity for the frame and build the horizon rotation.
4. Project each equirectangular output pixel to lens coordinates, blend the
   seam overlap, apply seam exposure correction, convert full-range camera
   YUV to limited-range BT.709, and write NV12.

The matcher samples 33 values per profile including both endpoints.
Interpolation returns the endpoint directly at either limit. The CPU
matcher estimates an additive luma bias and separate U and V offsets.
Three samples around each aligned cut contribute less as the corrected
luma mismatch grows from 8 to 24 code values. Each chroma difference is
limited to 12 code values, smoothed over seven rows and updated with a
25% weight per frame. Both renderers apply opposing half corrections,
weighted by the blend and tapered to zero outside the seam region, before
range conversion. There is no multiplicative gain stage.

The matcher starts with empty history. Seek and decoder fallback reset it.
Before matching, the plugin samples a central 20 by 12 grid on each track.
A cut requires both a large histogram change and a large change in
mean-subtracted luma on **both** tracks. A pause preserves the field.
This conservative detector can miss edits between similar scenes.
See [ADR 0005](adr/0005-seam-correction.md).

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
GPU/hardware decoding is unavailable or disabled. Each CPU worker selects
a specialized sampler for NV12 pairs or the general sampler for other
layouts. MAX pixels beyond the 128-pixel correction radius use the
corresponding single copy directly.

VLC 3.x demuxers can only emit CPU `block_t` frames, so the GPU path still
performs a GPU-to-CPU readback. Seam analysis samples Y and UV from the
same pair of hardware frame downloads. Chroma correction requires no additional transfer.

## Measured behavior

On the development machine (Ryzen 9 7900X3D, RTX 4080, VLC 3.0.24) with
3840x1920 output:

- Ten seconds of headless GPU playback produced 301 X4 frames and 300 MAX
  frames. Neither run reported PCR errors or decoder fallback.
- X4 averaged 3.0 ms for GPU stitching, 2.6 ms for seam analysis and
  10.2 ms for the analysis download per frame.
- MAX averaged 3.4 ms for GPU stitching, 1.3 ms for seam analysis and
  5.1 ms for the analysis download per frame.
- With hardware decode and 16 CPU stitch threads, stitching took about
  70 ms per X4 frame and 52 ms per MAX frame. CPU fallback remains
  slower than real time.
- GPU and CPU outputs agreed at 60 to 64 dB whole-frame PSNR.

## Limitations and future work

- No zero-copy GPU-to-VLC-vout transport; VLC 3.x lacks the filter/vout
  hooks needed without writing a custom `vout_display` module.
- GPU seam matching or sparse luma and chroma sampling could reduce the
  per-frame download.
- Older split Insta360 files, other camera models and DJI Osmo `.osv` are
  not integrated.
- Windows x64, Linux and macOS are supported with VLC 3.x. D3D11VA hardware
  decoding and GPU stitching are Windows-only; macOS and Linux use software
  HEVC decoding and CPU stitching. Only Windows x64 has been playback-tested;
  CI tests package installation and demuxer activation on all platforms.

## Packaging and release

- `tools/install.ps1` installs the plugin into `plugins\\demux`, copies the
  five FFmpeg runtime DLLs beside `vlc.exe` (not into the plugin scan path)
  and runs `vlc-cache-gen.exe`.
- `installer/vlc360.iss` is an Inno Setup 6 installer that bundles the plugin,
  FFmpeg runtime and documentation, validates that `vlc.exe` exists in the
  selected directory, and refreshes the VLC plugin cache.
- `tools/make-installer.ps1` compiles the installer to
  `dist\\vlc360-plugin-<version>-setup.exe`.
- Linux builds use the native VLC 3 plugin SDK and FFmpeg development
  libraries. The Ubuntu 24.04, Ubuntu 26.04 and Debian 13 amd64 jobs check
  the time64 entry point and package the module in the multiarch VLC
  directory. `dpkg-shlibdeps` resolves ABI dependencies. Other native
  installations can build from the portable Linux source archive.
- The macOS package installs a separate VLC 360 launcher. It passes a
  process-local `VLC_PLUGIN_PATH` to the original Apple silicon VLC 3 binary.
  The plugin includes a static subset of FFmpeg. See
  [ADR 0006](adr/0006-native-packages.md).
- `.github/workflows/build.yml` builds each target, checks the VLC 3 entry
  point and runs projection, calibration and seam tests. Linux and macOS
  also run those tests with address and undefined behavior sanitizers.
  Each job installs its package twice, verifies the installed binary,
  launches VLC with a truncated recording and checks removal.
  The expected FFmpeg rejection confirms demuxer activation, leaving
  successful playback and visual correctness to recording-based tests.
- On a version tag, `.github/workflows/release.yml` requires all five jobs
  to pass. It verifies the release inventory and publishes the tested
  assets and SHA-256 checksums without rebuilding installers.
