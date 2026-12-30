#!/bin/bash
set -euo pipefail
version=${1:?pass the release version}
[[ $version =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]]
. /etc/os-release
arch=$(dpkg --print-architecture)
triplet=$(dpkg-architecture -qDEB_HOST_MULTIARCH)
plugin=build/bin/libvlc360_plugin.so
stage=$(mktemp -d)
docs="$stage/usr/share/doc/vlc360-plugin"
mkdir -p "$stage/DEBIAN" "$docs" dist
install -Dm644 "$plugin" "$stage/usr/lib/$triplet/vlc/plugins/demux/libvlc360_plugin.so"
cp LICENSE "$docs/copyright"
cp third_party/ATTRIBUTION.md third_party/vlc/COPYING.LIB "$docs/"
# Derive the actual FFmpeg, libc and C++ ABI requirements for this distro.
mkdir -p build/debian
touch build/debian/control
deps=$(cd build && dpkg-shlibdeps -O bin/libvlc360_plugin.so)
cat > "$stage/DEBIAN/control" <<EOF
Package: vlc360-plugin
Version: $version
Section: video
Priority: optional
Architecture: $arch
Maintainer: binbuf <binbuf@users.noreply.github.com>
Homepage: https://github.com/binbuf/vlc-360-plugin
Depends: vlc (>= 3.0), vlc (<< 4.0), vlc-plugin-base, ${deps#shlibs:Depends=}
Description: VLC 3 demuxer for Insta360 X4 and GoPro MAX recordings
 Decodes and stitches dual-lens camera recordings for VLC's spherical viewer.
EOF
dpkg-deb --root-owner-group --build "$stage" "dist/vlc360-plugin_${version}_${ID}${VERSION_ID}_$arch.deb"
dpkg-deb --info dist/*.deb
if [[ $ID == ubuntu && $VERSION_ID == 24.04 ]]; then
    cp "$plugin" dist/
    # The portable installer compiles locally to match the system FFmpeg ABI.
    prefix="vlc360-plugin-$version-linux"
    git -c safe.directory="$PWD" archive --prefix="$prefix/" -o "dist/$prefix.tar.gz" HEAD \
        CMakeLists.txt src third_party/vlc/COPYING.LIB \
        third_party/ATTRIBUTION.md README.md LICENSE install-linux.sh
fi
