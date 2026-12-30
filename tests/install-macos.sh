#!/bin/bash
set -euo pipefail
curl --fail --location --retry 3 https://download.videolan.org/pub/videolan/vlc/3.0.24/macosx/vlc-3.0.24-arm64.dmg -o build/vlc.dmg
echo '64a89d93cdd30b0e97131743e246373db82d6826ea882d265d46d74b136da2b7  build/vlc.dmg' | shasum -a 256 -c -
mount=$(mktemp -d)
hdiutil attach -nobrowse -readonly -mountpoint "$mount" build/vlc.dmg
sudo ditto "$mount/VLC.app" /Applications/VLC.app
hdiutil detach "$mount"
app="/Applications/VLC 360.app"
for pass in install reinstall; do
    sudo installer -dumplog -pkg dist/*.pkg -target /
    codesign --verify --deep --strict "$app"
    cmp dist/libvlc360_plugin.dylib "$app/Contents/PlugIns/demux/libvlc360_plugin.dylib"
    python3 tests/installed.py "$app/Contents/MacOS/vlc360"
done
sudo mv "$app" "$RUNNER_TEMP/removed.app"
sudo pkgutil --forget com.github.binbuf.vlc360
test ! -e "$app"
codesign --verify /Applications/VLC.app
