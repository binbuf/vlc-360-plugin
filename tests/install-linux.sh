#!/bin/bash
# Runs in a clean Debian or Ubuntu CI container.
set -euo pipefail
useradd --create-home tester
target=/usr/lib/$(dpkg-architecture -qDEB_HOST_MULTIARCH)/vlc/plugins/demux/libvlc360_plugin.so
for pass in install reinstall; do
    apt-get install -y --reinstall --no-install-recommends ./dist/*.deb
    cmp "$target" build/bin/libvlc360_plugin.so
    runuser -u tester -- python3 tests/installed.py /usr/bin/vlc
done
apt-get remove -y vlc360-plugin
test ! -e "$target"
if compgen -G 'dist/*-linux.tar.gz' >/dev/null; then
    tar -xzf dist/*-linux.tar.gz -C /tmp
    script=(/tmp/vlc360-plugin-*-linux/install-linux.sh)
    # Give the test account write access only to this container's demux directory.
    chown tester "$(dirname "$target")"
    runuser -u tester -- bash "${script[0]}" install
    runuser -u tester -- python3 tests/installed.py /usr/bin/vlc
    runuser -u tester -- bash "${script[0]}" uninstall
    test ! -e "$target"
fi
