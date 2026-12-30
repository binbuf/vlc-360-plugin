# ADR 0002 · D3D11 shader stitching with CPU fallback

## Status

Accepted and implemented.

## Context

At 3840x1920 output, the ported CPU stitcher measured roughly 50-60 ms per
frame on a Ryzen 9 7900X3D using 16-24 threads, which is below the 30 fps
source rate. The plugin already creates an FFmpeg D3D11VA device for hardware
HEVC decoding, and FFmpeg's D3D11VA frames expose NV12 texture arrays that
can be sampled directly by a shader. VLC 3.x has no GPU filter API, so any
GPU result must still return to a CPU `block_t`.

## Decision

When D3D11VA decoding is active and the GPU supports R8_UNORM and R8G8_UNORM
render targets, stitch on the GPU:

- Share FFmpeg's `ID3D11Device` / immediate context (with FFmpeg's lock
  callbacks).
- Compile HLSL 5.0 shaders at runtime with `D3DCompile`.
- Port the X4 unified lens projection, MAX EAC projection, seam alignment,
  blending and exposure correction from `projection.h` / `stitcher.h`.
- Render Y to a full-resolution R8_UNORM target and UV to a half-resolution
  R8G8_UNORM target, copy to staging textures, and copy rows into a VLC NV12
  `block_t`.
- Pass actual texture dimensions separately from visible frame dimensions;
  D3D11VA pads the MAX 4096x1344 frame to a 4096x1408 texture.
- Keep the CPU stitcher as a fallback when GPU init, shader compilation,
  render target support or per-frame GPU work fails, and when the user
  disables GPU stitching.
- Run the seam matcher on CPU luma; with GPU stitching enabled, download the
  hardware frame pair to CPU for seam analysis (and first-frame X4 pose
  refinement), then keep the original hardware frames for GPU sampling.

## Consequences

- GPU stitch costs about 2-3 ms/frame at 3840x1920, making 8K dual-lens
  sources playable at 30 fps on the test machine.
- Output agrees with the CPU reference at about 60 dB PSNR for both formats.
- Analysis downloads still cost about 10 ms/frame for X4 and about 4 ms/frame
  for MAX when seam correction is enabled. This could later be removed by a
  GPU seam matcher or by sampling only needed luma rows.
- GPU readback remains necessary because of ADR 0001's CPU ES output.
- GPU support depends on D3D11VA and render-target format support; otherwise
  playback falls back to CPU stitching at lower frame rates.
