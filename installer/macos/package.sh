#!/bin/bash
set -euo pipefail
version=${1:?pass the release version}
[[ $version =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]]
plugin=build/bin/libvlc360_plugin.dylib
# Only Apple libraries and host VLC symbols should be needed at runtime.
otool -L "$plugin" | tail -n +2 | awk '$1 !~ /^\/(usr\/lib|System\/Library)\// {print; bad=1} END {exit bad}'
codesign --force --sign - "$plugin"
stage=$(mktemp -d)
app="$stage/VLC 360.app"
contents="$app/Contents"
mkdir -p "$contents/MacOS" "$contents/PlugIns/demux" "$contents/Resources" dist
swiftc -O installer/macos/main.swift -o "$contents/MacOS/vlc360"
cp "$plugin" "$contents/PlugIns/demux/"
cp LICENSE third_party/ATTRIBUTION.md third_party/vlc/COPYING.LIB "$contents/Resources/"
cp .deps/ffmpeg-8.0.4/COPYING.LGPLv2.1 "$contents/Resources/FFmpeg-LICENSE.txt"
cat > "$contents/Info.plist" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0"><dict>
<key>CFBundleIdentifier</key><string>com.github.binbuf.vlc360</string>
<key>CFBundleName</key><string>VLC 360</string>
<key>CFBundleExecutable</key><string>vlc360</string>
<key>CFBundlePackageType</key><string>APPL</string>
<key>CFBundleVersion</key><string>$version</string>
<key>CFBundleShortVersionString</key><string>$version</string>
</dict></plist>
EOF
codesign --force --sign - "$app"
codesign --verify --deep --strict "$app"
pkgbuild --analyze --root "$stage" build/components.plist
/usr/libexec/PlistBuddy -c "Set :0:BundleIsRelocatable false" \
    -c "Set :0:BundleOverwriteAction upgrade" build/components.plist
pkgbuild --root "$stage" --component-plist build/components.plist \
    --scripts installer/macos/scripts --install-location /Applications \
    --identifier com.github.binbuf.vlc360 --version "$version" \
    "dist/vlc360-plugin-$version-macos-arm64.pkg"
cp "$plugin" dist/
