"""Run the installed plugin through VLC's normal discovery and demux paths."""
from pathlib import Path
import os
import subprocess
import sys
import tempfile

with tempfile.TemporaryDirectory() as temp:
    log = Path(temp, "vlc.log")
    clip = Path(temp, "truncated.insv")
    # Pass the camera signature check, then fail inside libavformat.
    clip.write_bytes(b"\x00\x00\x00\x0cftypavc1")
    args = [sys.argv[1], "-I", "dummy", "--ignore-config",
            "--no-media-library", "--no-metadata-network-access", "--verbose=2",
            "--file-logging", f"--logfile={log}", "--demux=insv360",
            "--insv360-fov=110", str(clip), "vlc://quit"]
    if os.name == "nt":
        args[1:1] = ["--no-crashdump", "--no-one-instance"]
    result = subprocess.run(args, timeout=45, capture_output=True)
    output = log.read_bytes() if log.exists() else b""
    output += result.stdout + result.stderr
    if result.returncode or b"insv360: cannot open camera recording with FFmpeg" not in output:
        print(output.decode(errors="replace"))
        scan = subprocess.run([sys.argv[1], "-I", "dummy", "--ignore-config",
                               "--no-plugins-cache", "-vvv", "--list"],
                              timeout=30, capture_output=True)
        for line in (scan.stdout + scan.stderr).decode(errors="replace").splitlines():
            if any(word in line for word in ("vlc360", "insv360", "plugins", "cannot load")):
                print(line)
        sys.exit(f"VLC did not invoke the installed demuxer (exit {result.returncode})")
    print("VLC invoked insv360 and FFmpeg rejected the truncated recording as expected.")
