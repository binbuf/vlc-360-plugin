# VLC 360 plugin (INSV / MAX .360)

Native VLC 3.x plugin for raw Insta360 X4 `.insv` and GoPro MAX `.360`
recordings. It decodes both lenses, stitches to equirectangular NV12 on the
GPU on Windows (or CPU fallback), and uses CPU stitching on macOS and Linux.
VLC's built-in spherical renderer handles 360° navigation, seeking and audio.

## Install on Windows

1. Download `vlc360-plugin-<version>-setup.exe` from GitHub Releases.
2. Run it as Administrator.
3. Select your VLC folder (default `C:\Program Files\VideoLAN\VLC`) and finish.

The installer places the plugin in `plugins\demux`, puts the FFmpeg runtime
DLLs beside `vlc.exe`, and refreshes VLC's plugin cache.

From a source checkout, build and install the same way:

```powershell
.\tools\build.ps1
.\tools\install.ps1    # run from an elevated PowerShell
```

## Install on macOS or Linux

Download `libvlc360_plugin.dylib` for macOS or `libvlc360_plugin.so` for Linux
from [GitHub Releases](https://github.com/binbuf/vlc-360-plugin/releases).
Use a build matching your VLC architecture and system FFmpeg libraries.
Copy the plugin into VLC's `plugins/demux` directory and restart VLC.
If the architecture or library versions differ, build locally.

### Build from source

Requires CMake 3.20+, a C++20 compiler, `pkg-config`, and FFmpeg development
libraries (`libavcodec`, `libavformat`, `libavutil`).

Ubuntu/Debian:

```bash
sudo apt-get install build-essential cmake pkg-config \
  libavcodec-dev libavformat-dev libavutil-dev
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
```

macOS (Homebrew):

```bash
brew install cmake pkg-config ffmpeg
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
```

The plugin is written to `build/bin/libvlc360_plugin.so` on Linux or
`build/bin/libvlc360_plugin.dylib` on macOS. Copy it into VLC's
`plugins/demux` directory.

## Dev run (without installing)

```powershell
.\tools\build.ps1
.\tools\run-vlc.ps1 'C:\Users\dan\Desktop\360 videos\GS010010.360'
```

`run-vlc.ps1` and `verify.ps1` use the plugin you just built. If a version
is already installed, they run a private copy of VLC with the new DLL.
Otherwise, they set `VLC_PLUGIN_PATH` to a directory containing only the
plugin DLL. Both keep the FFmpeg runtime outside VLC's plugin scan paths.

To launch manually when the plugin is not installed, use the following commands.

```powershell
$env:VLC_PLUGIN_PATH = "D:\repos\binbuf\vlc-360-plugin\build\bin\Release"
$env:INSV360_FFMPEG_DIR = "D:\repos\binbuf\vlc-360-plugin\.deps\ffmpeg\bin"
vlc.exe --no-plugins-cache --no-crashdump --demux=insv360 recording.insv
```

## Playback controls

The starting view spans 110° horizontally. With the video focused, use
VLC's default 360° controls to adjust the view during playback.

| Input | Action |
| --- | --- |
| Drag with the left mouse button | Look around |
| Arrow keys | Look left, right, up or down |
| Page Up / Page Down | Zoom in / out |

VLC's **Video > Zoom** menu changes the video display size. Use Page Up
and Page Down to change the spherical field of view.

## Verify

The synthetic projection and seam tests run without VLC or sample videos.
After building, run `ctest --test-dir build -C Release --output-on-failure`.
For Windows playback checks with local recordings, run

```powershell
.\tools\verify.ps1
```

Runs headless checks for INSV and MAX playback, GPU and CPU stitching,
initial field of view and its limits, seeking, EOF tail handling and audio
output. Override the sample paths with `-Insv`, `-InsvLong` and `-Max`.

## Options

Booleans use `--no-insv360-*` to disable.

| Option | Default | Meaning |
| --- | --- | --- |
| `--insv360-width` | `3840` | Output panorama width (height is half). |
| `--insv360-fov` | `110` | Initial horizontal field of view in whole degrees, clamped to 20–150. Use `--insv360-fov=80` for VLC's usual starting view. |
| `--insv360-level` | on | Level horizon from gyro/GPMF gravity. |
| `--insv360-seam` | on | Align the overlap and smooth brightness and color differences across the seam. |
| `--insv360-hw` | on | D3D11VA hardware HEVC decode (Windows; ignored elsewhere). |
| `--insv360-gpu` | on | D3D11 shader stitching (Windows; ignored elsewhere). |
| `--insv360-refine` | on | Refine X4 calibration on first frame. |
| `--insv360-threads` | `0` | CPU stitch threads (`0` = all cores). |

## Supported inputs

- Insta360 X4 8K `.insv`: two 3840×3840 HEVC tracks, 30000/1001 fps, stereo
  AAC, V3 calibration and gyro metadata.
- GoPro MAX H19 5.6K `.360`: two 4096×1344 HEVC EAC tracks, 30000/1001 fps,
  stereo AAC, GPMF gravity.

Other models, split companion Insta360 files and DJI Osmo `.osv` are
rejected so VLC can fall back to its MP4 demuxer.

## Limitations

- Windows x64, Linux and macOS with VLC 3.x. Windows x64 is playback-tested
  with VLC 3.0.24; macOS and Linux are build-checked in CI and use software
  HEVC decoding and CPU stitching.
- GPU stitching still reads back NV12 to CPU for VLC's raw video ES; VLC 3.x
  has no GPU filter API for demuxers.
- On Windows, seam analysis downloads both hardware frames for CPU luma and
  chroma sampling. MAX widens the blend locally when the views disagree.
  Nearby objects can still appear doubled or blurred at the join.
- GoPro ambisonic PCM is ignored; stereo AAC is passed through.
- On Windows, requires the FFmpeg shared runtime (`avcodec-63`, `avformat-63`,
  `avutil-61`, `swresample-7`, `swscale-10`), fetched at build time. macOS and
  Linux link against system FFmpeg libraries.

## Release automation

Pushes to `main` and pull requests run the Windows, Linux and macOS builds,
projection tests and VLC entry point checks. Pushing a version tag like
`v0.2.0` runs the same checks before publishing the Windows installer and
the Linux and macOS plugins to GitHub Releases.

Build/design details are in `docs/design/architecture.md` and
`docs/design/adr/`.
