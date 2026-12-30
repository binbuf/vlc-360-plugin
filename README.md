# VLC 360 plugin (INSV / MAX .360)

Native VLC 3.x plugin for raw Insta360 X4 `.insv` and GoPro MAX `.360`
recordings. It decodes both lenses, stitches to equirectangular NV12 on the
GPU on Windows (or CPU fallback), and uses CPU stitching on macOS and Linux.
VLC's built-in spherical renderer handles 360° navigation, seeking and audio.

## Install (release installer)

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

## Build from source (macOS / Linux)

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

`run-vlc.ps1` sets `VLC_PLUGIN_PATH` to a directory containing only the
plugin DLL and sets `INSV360_FFMPEG_DIR` to `.deps\ffmpeg\bin`. VLC must not
see the FFmpeg DLLs in a plugin scan directory.

Manual equivalent:

```powershell
$env:VLC_PLUGIN_PATH = "D:\repos\binbuf\vlc-360-plugin\build\bin\Release"
$env:INSV360_FFMPEG_DIR = "D:\repos\binbuf\vlc-360-plugin\.deps\ffmpeg\bin"
vlc.exe --no-plugins-cache --no-crashdump --demux=insv360 recording.insv
```

## Verify

```powershell
.\tools\verify.ps1
```

Runs headless checks for INSV and MAX playback, GPU and CPU stitching,
seeking, EOF tail handling and audio output. Sample paths can be overridden
with `-Insv`, `-InsvLong` and `-Max`.

## Options

Booleans use `--no-insv360-*` to disable.

| Option | Default | Meaning |
| --- | --- | --- |
| `--insv360-width` | `3840` | Output panorama width (height is half). |
| `--insv360-level` | on | Level horizon from gyro/GPMF gravity. |
| `--insv360-seam` | on | Per-frame lens seam correction. |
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
- Seam analysis downloads hardware frames for CPU luma matching on Windows.
- GoPro ambisonic PCM is ignored; stereo AAC is passed through.
- On Windows, requires the FFmpeg shared runtime (`avcodec-63`, `avformat-63`,
  `avutil-61`, `swresample-7`, `swscale-10`), fetched at build time. macOS and
  Linux link against system FFmpeg libraries.

## Release automation

Pushing a tag like `v0.1.0` runs `.github/workflows/release.yml`, which
builds the Windows plugin, creates the Inno Setup installer and attaches it to
the GitHub Release. `.github/workflows/build.yml` compile-checks the plugin on
Windows, Linux and macOS for pushes and pull requests.

Build/design details are in `docs/design/architecture.md` and
`docs/design/adr/`.
