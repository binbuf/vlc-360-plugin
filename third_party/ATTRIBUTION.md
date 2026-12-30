# Third-party attribution

## VLC 3.0.24 headers

`third_party/vlc/include` contains headers copied from VLC 3.0.24
(https://github.com/videolan/vlc, tag `3.0.24`). VLC is licensed under the
GNU Lesser General Public License, version 2.1 or later. See
`third_party/vlc/COPYING.LIB`.

`third_party/vlc/lib/libvlccore.lib` is an import library generated from the
exports of the installed VLC 3.0.24 `libvlccore.dll` for linking the plugin.

## FFmpeg

The build scripts download a shared FFmpeg development build from
FFmpeg-Builds (GPLv3 configuration; pinned source URL in
`tools/fetch-ffmpeg.ps1`). FFmpeg DLLs are not checked into this repository;
`tools/fetch-ffmpeg.ps1` fetches them into `.deps/ffmpeg` and generates MSVC
import libraries from the supplied `.def` files. The installer bundles the
FFmpeg runtime with its GPLv3 license text (`FFmpeg-LICENSE.txt`).
