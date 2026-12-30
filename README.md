# VLC 360 plugin (INSV / MAX .360)

Native VLC 3.x plugin for raw Insta360 X4 `.insv` and GoPro MAX `.360`
recordings. It decodes both lenses, stitches to equirectangular NV12 on the
GPU on Windows (or CPU fallback), and uses CPU stitching on macOS and Linux.
VLC's built-in spherical renderer handles 360° navigation, seeking and audio.

## Install on Windows x64

1. Download `vlc360-plugin-<version>-setup.exe` from GitHub Releases.
2. Run it as Administrator.
3. Select your VLC folder (default `C:\Program Files\VideoLAN\VLC`) and finish.

The installer places the plugin in `plugins\demux`, puts the FFmpeg runtime
DLLs beside `vlc.exe`, and refreshes VLC's plugin cache.

Quit VLC before running the installer again to upgrade. Remove **VLC 360 plugin**
from Windows Settings under **Installed apps** to uninstall.

From a source checkout, build and install the same way:

```powershell
.\tools\build.ps1
.\tools\install.ps1    # run from an elevated PowerShell
```

## Install on macOS (Apple silicon)

1. Install VLC 3 for Apple silicon at `/Applications/VLC.app` and quit VLC.
2. Download the `-macos-arm64.pkg` from [Releases](https://github.com/binbuf/vlc-360-plugin/releases/latest).
   The package is unsigned and unnotarized. Check the download against
   `SHA256SUMS` with `shasum -a 256`. If macOS blocks the installer, use
   **System Settings → Privacy & Security → Open Anyway** only if you trust it.
3. Run the package. Launch **VLC 360** from Applications, then use **File →
   Open File** to open your recording. The regular VLC icon starts plain VLC.

The launcher supplies the plugin to the original VLC process. The plugin
includes FFmpeg. Quit VLC and run a newer package to upgrade. Drag **VLC 360**
to the Trash to uninstall. Leave **VLC** in place.

## Install on Linux

For native VLC 3 on **Ubuntu 24.04, Ubuntu 26.04 or Debian 13** (amd64),
download the matching `.deb` from [Releases](https://github.com/binbuf/vlc-360-plugin/releases/latest).
Quit VLC and install or upgrade using the downloaded filename, for example

```bash
sudo apt install ./vlc360-plugin_0.2.1_ubuntu24.04_amd64.deb
```

APT resolves VLC and FFmpeg dependencies. Restart VLC to pick up the plugin.
Use `sudo apt remove vlc360-plugin` to uninstall.

### Other Linux distributions

The `-linux.tar.gz` archive builds against your local libraries. It requires
native VLC 3, a C++20 compiler, CMake 3.20+, pkg-config, FFmpeg 5.1+ development
files (avcodec, avformat, avutil) and the VLC 3 plugin development files
(`vlc-plugin.pc`). Snap and Flatpak VLC are unsupported. Extract the archive, enter its
directory and run `./install-linux.sh` as your normal user.

Set `VLC_PLUGIN_DIR` to VLC's absolute plugins directory if discovery fails.
Rerun the script to update or use `./install-linux.sh uninstall` to remove it.

### Build from a source checkout

On Ubuntu or Debian, install dependencies and run the Linux installer.

```bash
sudo apt-get install build-essential cmake pkg-config vlc libvlccore-dev \
  libavcodec-dev libavformat-dev libavutil-dev
./install-linux.sh
```

On macOS with Homebrew

```bash
brew install cmake pkg-config ffmpeg
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
VLC_PLUGIN_PATH="$PWD/build/bin" /Applications/VLC.app/Contents/MacOS/VLC
```

The same launch command works with the standalone release `.dylib` placed in
`build/bin`. The standalone Linux `.so` targets Ubuntu 24.04 amd64.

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

- CI exercises the installed demuxer in VLC 3 on all platforms. Full camera
  playback has been tested on Windows x64 with VLC 3.0.24. macOS and Linux
  use software HEVC decoding and CPU stitching.
- GPU stitching still reads back NV12 to CPU for VLC's raw video ES; VLC 3.x
  has no GPU filter API for demuxers.
- On Windows, seam analysis downloads both hardware frames for CPU luma and
  chroma sampling. MAX widens the blend locally when the views disagree.
  Nearby objects can still appear doubled or blurred at the join.
- GoPro ambisonic PCM is ignored; stereo AAC is passed through.
- On Windows, requires the FFmpeg shared runtime (`avcodec-63`, `avformat-63`,
  `avutil-61`, `swresample-7`, `swscale-10`), fetched at build time. Linux
  packages and local Homebrew builds link against system FFmpeg libraries.

## Release automation

Pushes to `main` and pull requests run builds, projection tests, VLC entry
point checks and package installation tests. Pushing a version tag like
`v0.2.1` repeats the checks and publishes the tested packages, standalone
Unix plugins, source archives and SHA-256 sums.

Build/design details are in `docs/design/architecture.md` and
`docs/design/adr/`.
