import AppKit
import Darwin

// Scope the additional plugin path to this launch of the original VLC.
let vlc = "/Applications/VLC.app/Contents/MacOS/VLC"
let plugins = Bundle.main.bundlePath + "/Contents/PlugIns"
let extra = ProcessInfo.processInfo.environment["VLC_PLUGIN_PATH"]
setenv("VLC_PLUGIN_PATH", plugins + (extra.map { ":" + $0 } ?? ""), 1)
CommandLine.unsafeArgv[0] = strdup(vlc)
execv(vlc, CommandLine.unsafeArgv)
let alert = NSAlert()
alert.messageText = "Could not start VLC"
alert.informativeText = "Install VLC 3 for Apple silicon in Applications and try again."
alert.runModal()
exit(1)
