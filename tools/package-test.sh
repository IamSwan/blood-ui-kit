#!/bin/sh
# Packs the template, installs it as a person does, starts it, and removes it again. For a build machine: it changes the
# home of the user and needs a screen that shows nothing else.
#   tools/package-test.sh <folder for the pictures>        on Linux under Xvfb with a D-Bus session
set -e
shots=$1
mkdir -p "$shots"
rm -rf out/package
sh tools/package.sh out/app "My app" my-app 0.1.0 template/app.ico out/package
is() { if [ "$2" = "$3" ]; then echo "ok   $1: $2"; else echo "BAD  $1: $2, not $3"; exit 1; fi; }
if [ "$(uname -s)" = Darwin ]; then
    test -x out/window || swiftc -o out/window tools/window.swift
    disk=$(mktemp -d)
    hdiutil attach -quiet -nobrowse -mountpoint "$disk" out/package/my-app-0.1.0.dmg
    mkdir -p ~/Applications
    app=~/Applications/"My app.app"
    cp -R "$disk/My app.app" ~/Applications/
    hdiutil detach -quiet "$disk"
    open "$app"; sleep 6
    pid=$(pgrep -f "My app.app/Contents/MacOS/my-app"); echo "window: $(out/window "$pid")"
    screencapture -x "$shots/1-app.png"
    is "the app is known as" "$(lsappinfo info -only bundleid "$pid" | cut -d '"' -f 4)" my-app
    out/window "$pid" close; sleep 1
    if out/window "$pid"; then echo "BAD  the window is still there"; exit 1; fi
    # As a click on the icon in the Dock.
    open "$app"; sleep 2
    out/window "$pid" > /dev/null; echo "ok   opening it again shows the window"
    is "programs that run" "$(pgrep -f "My app.app/Contents/MacOS/my-app" | wc -l | tr -d ' ')" 1
    out/window "$pid" tray Quit; sleep 2
    if kill -0 "$pid" 2>/dev/null; then echo "BAD  it did not end"; exit 1; fi
    rm -rf "$app"
    exit
fi
pgrep openbox >/dev/null || { openbox & sleep 1; }
rm -rf out/unpacked; mkdir -p out/unpacked
tar -xzf out/package/my-app-0.1.0-*.tar.gz -C out/unpacked
sh out/unpacked/my-app-0.1.0/install.sh
program=~/.local/opt/my-app/bin/my-app entry=~/.local/share/applications/my-app.desktop
desktop-file-validate "$entry"; echo "ok   the entry of the menu is valid"
is "its wgpu" "$(ldd "$program" | awk '/libwgpu_native/ { print $3 }' | xargs realpath)" "$(realpath ~/.local/opt/my-app/lib/libwgpu_native.so)"
is "libraries that are missing" "$(ldd "$program" | grep -c 'not found')" 0
is "icons" "$(ls ~/.local/share/icons/hicolor/*/apps/my-app.png | wc -l)" "$(ls out/unpacked/my-app-0.1.0/icons | wc -l)"
gio launch "$entry"; sleep 6
pid=$(pgrep -x my-app); id=$(xdotool search --onlyvisible --name 'My app' | head -n 1)
is "the program that runs" "$(readlink "/proc/$pid/exe")" "$program"
is "the class of the window is the one of the entry" "$(xprop -id "$id" WM_CLASS | sed 's/.*, "\(.*\)"/\1/')" "$(sed -n 's/^StartupWMClass=//p' "$entry")"
import -window root "$shots/1-app.png"
# An update while it runs.
sh out/unpacked/my-app-0.1.0/install.sh; kill -0 "$pid"; echo "ok   an update leaves the running one alone"
wmctrl -i -c "$id"; sleep 2
if kill -0 "$pid" 2>/dev/null; then echo "BAD  it did not end"; exit 1; fi
sh out/unpacked/my-app-0.1.0/install.sh --remove
is "files that stay" "$(find ~/.local/opt/my-app "$entry" ~/.local/share/icons/hicolor ~/.config/autostart -name '*my-app*' 2>/dev/null | wc -l)" 0