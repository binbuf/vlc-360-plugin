# Third-party attribution

## VLC 3.0.24 headers

`third_party/vlc/include` contains headers copied from VLC 3.0.24
(https://github.com/videolan/vlc, tag `3.0.24`). VLC is licensed under the
GNU Lesser General Public License, version 2.1 or later. See
`third_party/vlc/COPYING.LIB`.

`third_party/vlc/lib/libvlccore.lib` is an import library generated from the
exports of the installed VLC 3.0.24 `libvlccore.dll` for linking the plugin.

## FFmpeg

The Windows build scripts download a shared FFmpeg development build from
FFmpeg-Builds (GPLv3 configuration; pinned source URL in
`tools/fetch-ffmpeg.ps1`). FFmpeg DLLs are not checked into this repository;
`tools/fetch-ffmpeg.ps1` fetches them into `.deps/ffmpeg` and generates MSVC
import libraries from the supplied `.def` files. The installer bundles the
FFmpeg runtime with its GPLv3 license text (`FFmpeg-LICENSE.txt`).

### macOS release builds

The Apple silicon module incorporates FFmpeg 8.0.4, copyright the FFmpeg
developers, under LGPL 2.1 or later. The launcher includes the license in
`Contents/Resources/FFmpeg-LICENSE.txt`. The unmodified corresponding
`ffmpeg-8.0.4.tar.xz` and the plugin source for the same tag are available
from https://github.com/binbuf/vlc-360-plugin/releases.

To relink, use the tagged checkout on Apple silicon with Xcode command
line tools, CMake and pkg-config. Run the following commands, making any
FFmpeg changes in `.deps/ffmpeg-8.0.4` before the make step in
`installer/macos/ffmpeg.sh`.

```bash
export MACOSX_DEPLOYMENT_TARGET=13.0
bash installer/macos/ffmpeg.sh
export PKG_CONFIG_LIBDIR="$PWD/.deps/ffmpeg-mac/lib/pkgconfig"
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DPKG_CONFIG_ARGN=--static
cmake --build build --parallel
```

Use the resulting module with VLC_PLUGIN_PATH as described in the README.
The MIT terms for the plugin source permit modification and relinking.

### Linux builds

The Linux installer uses the host VLC 3 plugin SDK and dynamically links
against distribution-provided libvlccore and FFmpeg libraries.
