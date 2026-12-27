#!/bin/sh
# Uses the template like a person does: opens it, turns it light with two clicks, and closes it by its window.
# It needs a screen that shows nothing else, so it is for a build machine: the pointer moves for real.
#   tools/unix-window.sh <folder for the pictures>
set -e
shots=$1
mkdir -p "$shots"
./out/app &
app=$!
trap 'kill $app 2>/dev/null || true' EXIT
sleep 6
if [ "$(uname -s)" = Darwin ]; then
    swiftc -o out/window tools/window.swift
    out/window $app || true
    screencapture -x "$shots/1-home.png"
    # Its bar begins 52 further right than elsewhere, after the buttons of the window.
    was=$(out/window $app); out/window $app drag 600 26; sleep 1; now=$(out/window $app)
    echo "dragged by the bar: $was -> $now"; test "$was" != "$now"
    out/window $app click 274 26; sleep 1
    screencapture -x "$shots/2-settings.png"
    # "Dark", then "System" while the system goes dark and back: the window follows without any input.
    red() { screencapture -x "$1"; set -- $(out/window $app pixel "$1" 20 400); echo "$1"; }
    out/window $app click 568 212; sleep 1
    red=$(red "$shots/3-dark.png"); echo "after \"Dark\": $red"; test "$red" -lt 60
    out/window $app click 443 212; sleep 1
    red=$(red "$shots/4-system.png"); echo "after \"System\": $red"; test "$red" -gt 200
    defaults write -g AppleInterfaceStyle Dark; sleep 3
    red=$(red "$shots/5-system-dark.png"); echo "the system is dark: $red"; test "$red" -lt 60
    defaults delete -g AppleInterfaceStyle; sleep 3
    pixel=$(red "$shots/6-system-light.png")
    # Reduced motion.
    # The machines of GitHub have it on.
    looks=$(./out/gallery --looks); echo "looks: $looks, reduceMotion: $(defaults read com.apple.universalaccess reduceMotion || true)"
    for want in moving still; do
        defaults write com.apple.universalaccess reduceMotion -bool $([ $want = still ] && echo true || echo false) || { echo "this machine does not let a script change reduced motion"; break; }
        sleep 2; looks=$(./out/gallery --looks); echo "looks, set to $want: $looks"; test "$looks" = "light $want"
    done
    # What a screen reader finds, and a press by it.
    out/window $app tree | tee "$shots/tree.txt"
    grep -q '"Start at login"' "$shots/tree.txt"
    out/window $app press "Start at login"; sleep 1
    entry=~/Library/LaunchAgents/my-app.plist
    plutil -lint "$entry"; plutil -p "$entry"
    screencapture -x "$shots/7-switch.png"
    out/window $app press "Start at login"; sleep 1; test ! -e "$entry"
    # The icon of the menu bar: closing hides the window, a second launch and "Open" bring it back, "Quit" ends the app.
    out/window $app tray
    out/window $app close; sleep 1
    screencapture -x "$shots/8-hidden.png"
    if out/window $app; then echo "the window is still there"; exit 1; fi
    kill -0 $app
    ./out/app; sleep 1; echo "a second launch: $(out/window $app)"; out/window $app > /dev/null
    out/window $app close; sleep 1
    out/window $app tray Open 1 & sleep 1.6; screencapture -x "$shots/9-menu.png"; wait $!; sleep 1
    echo "after \"Open\": $(out/window $app)"; out/window $app > /dev/null
    out/window $app tray Quit
else
    id=$(xdotool search --onlyvisible --name 'My app' | head -n 1)
    xwininfo -id "$id"
    import -window root "$shots/1-home.png"
    xdotool mousemove --window "$id" 222 26 click 1; sleep 1
    import -window root "$shots/2-settings.png"
    xdotool mousemove --window "$id" 510 212 click 1; sleep 1
    import -window root "$shots/3-light.png"
    pixel=$(import -window "$id" png:- | convert png:- -format '%[fx:int(255*p{20,400}.r)] %[fx:int(255*p{20,400}.g)] %[fx:int(255*p{20,400}.b)]' info:)
    wmctrl -i -c "$id"
fi
echo "the ground, light at the end: $pixel"
test "${pixel%% *}" -gt 200
sleep 2
if kill -0 $app 2>/dev/null; then echo "it did not close"; exit 1; fi
wait $app
echo "closed, exit code 0"
