#!/bin/bash
# Build with the local FFmpeg ABI. Only the final copy needs elevated access.
set -euo pipefail
case ${1:-install} in
    install|uninstall) action=${1:-install} ;;
    *) echo "Usage: $0 [install|uninstall]" >&2; exit 2 ;;
esac
if (( EUID == 0 )); then
    echo "Run as your normal user. The installer uses sudo for system files." >&2
    exit 1
fi
export LC_ALL=C
version=$(vlc --version)
[[ $version =~ ^VLC\ (media\ player|version)\ 3\. ]] || { echo "Requires native VLC 3." >&2; exit 1; }
dir=${VLC_PLUGIN_DIR:-}
if [[ -z $dir ]]; then
    dir=$(pkg-config --variable=pluginsdir vlc-plugin 2>/dev/null || true)
fi
if [[ -z $dir ]]; then
    prefix=$(dirname "$(dirname "$(readlink -f "$(command -v vlc)")")")
    for candidate in "$prefix"/lib{,64,/*}/vlc/plugins; do
        if [[ -d $candidate/demux ]]; then dir=$candidate; break; fi
    done
fi
if [[ $dir != /* || ! -d $dir/demux ]]; then
    echo "Set VLC_PLUGIN_DIR to your native VLC plugins directory." >&2
    exit 1
fi
target="$dir/demux/libvlc360_plugin.so"
if command -v dpkg-query >/dev/null && dpkg-query -S "$target" >/dev/null 2>&1; then
    echo "Managed by dpkg. Use apt to upgrade or remove vlc360-plugin." >&2
    exit 1
fi
elevate=()
if [[ ! -w $dir/demux ]]; then elevate=(sudo); fi
if [[ $action == install ]]; then
    cd "$(dirname "$0")"
    pkg-config --atleast-version=59.24 libavcodec || { echo "Install FFmpeg 5.1+ development files." >&2; exit 1; }
    build=$(mktemp -d)
    trap 'rm -rf -- "$build"' EXIT
    cmake -S . -B "$build" -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF
    cmake --build "$build" --parallel
    VLC_PLUGIN_PATH="$build/bin" vlc --ignore-config --no-plugins-cache --list > "$build/modules"
    grep -Eq '^[[:space:]]*insv360[[:space:]]' "$build/modules" || { echo "VLC failed to load insv360." >&2; exit 1; }
    "${elevate[@]}" install -m644 "$build/bin/libvlc360_plugin.so" "$target"
else
    "${elevate[@]}" rm -f -- "$target"
fi
# VLC rescans changed modules on launch. Never run a user-supplied path as root.
echo "Finished $action at $target. Restart VLC."
