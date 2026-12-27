#!/bin/sh
# Uses the template in a session of Linux with a real panel: theme, reduced motion, tray, one instance, start at login.
# It needs a screen that shows nothing else, a D-Bus session of its own and a home that may change:
#   dbus-run-session -- sh tools/linux-session.sh x11 <folder for the pictures>        under Xvfb with openbox
#   dbus-run-session -- sh tools/linux-session.sh wayland <folder for the pictures>    starts sway by itself
kind=$1
shots=$2
mkdir -p "$shots"
bad=0
say() { echo "== $*"; }
is() { if [ "$2" = "$3" ]; then echo "ok   $1: $2"; else echo "BAD  $1: $2, not $3"; bad=1; fi; }

export GTK_THEME=Adwaita
if [ "$kind" = wayland ]; then
    export WLR_BACKENDS=headless WLR_LIBINPUT_NO_DEVICES=1 WLR_RENDERER=pixman XDG_CURRENT_DESKTOP=sway XDG_SESSION_TYPE=wayland
    unset DISPLAY
    printf 'output HEADLESS-1 resolution 1280x900\ndefault_border none\nfor_window [app_id=".*"] floating enable\nxwayland disable\n' > out/sway.conf
    sway -c out/sway.conf > out/sway.log 2>&1 &
    sleep 3
    WAYLAND_DISPLAY=$(ls "$XDG_RUNTIME_DIR" | grep '^wayland-[0-9]*$' | tail -n 1); export WAYLAND_DISPLAY
    SWAYSOCK=$(ls "$XDG_RUNTIME_DIR"/sway-ipc.*.sock | tail -n 1); export SWAYSOCK
    printf '{"layer":"top","position":"top","height":30,"modules-right":["tray","clock"],"tray":{"icon-size":22,"spacing":10}}' > out/waybar.json
    dbus-update-activation-environment WAYLAND_DISPLAY XDG_CURRENT_DESKTOP XDG_SESSION_TYPE
    xml=out/wlr-virtual-pointer.xml
    curl -fsSL -o $xml https://raw.githubusercontent.com/swaywm/wlr-protocols/c11408942e2fb54d41dadb84cdf844331076ae11/unstable/wlr-virtual-pointer-unstable-v1.xml
    wayland-scanner client-header $xml out/wlr-virtual-pointer.h
    wayland-scanner private-code $xml out/wlr-virtual-pointer.c
    cc -Iout tools/pointer.c out/wlr-virtual-pointer.c -lwayland-client -o out/pointer
    rm -f out/clicks; mkfifo out/clicks
    ./out/pointer < out/clicks &
    exec 9> out/clicks
    waybar -c out/waybar.json > out/waybar.log 2>&1 &
    shot() { grim "$shots/$1.png"; }
    windows() { swaymsg -t get_tree | grep -c '"name": "My app"'; }
    corner() { swaymsg -t get_tree | python3 -c '
import json, sys
def walk(n):
    if n.get("name") == "My app":
        r = n["rect"]; print(r["x"], r["y"]); sys.exit()
    for c in n["nodes"] + n["floating_nodes"]: walk(c)
walk(json.load(sys.stdin))'; }
    press() { echo "$1 $2 ${3:-272}" >&9; sleep 1.5; }
    menu() { press "$1" "$2" 273; }
    click() { set -- $1 $2 $(corner); press $(($3 + $1)) $(($4 + $2)); }
    shut() { swaymsg '[title="My app"] kill' > /dev/null; sleep 1; }
else
    export XDG_CURRENT_DESKTOP=XFCE XDG_SESSION_TYPE=x11
    openbox &
    sleep 1
    xfce4-panel --disable-wm-check > out/panel.log 2>&1 &
    shot() { import -window root "$shots/$1.png"; }
    windows() { xdotool search --onlyvisible --name 'My app' 2>/dev/null | wc -l | tr -d ' '; }
    id() { xdotool search --onlyvisible --name 'My app' | head -n 1; }
    corner() { xwininfo -id "$(id)" | sed -n 's/.*Absolute upper-left [XY]: *//p' | tr '\n' ' '; }
    press() { xdotool mousemove "$1" "$2" click 1; sleep 1; }
    menu() { xdotool mousemove "$1" "$2" click 3; sleep 1; }
    click() { xdotool mousemove --window "$(id)" "$1" "$2" click 1; sleep 1; }
    shut() { wmctrl -i -c "$(id)"; sleep 1; }
fi
# `click` is one in the window.
ground() { set -- $1 $(corner); red=$(convert "$shots/$1.png" -format "%[fx:int(255*p{$(($2 + 20)),$(($3 + 400))}.r)]" info:); if [ "$red" -gt 200 ]; then echo light; elif [ "$red" -lt 60 ]; then echo dark; else echo "red $red"; fi; }

say "the portal of GTK answers for the desktop"
mkdir -p ~/.config/xdg-desktop-portal
printf '[preferred]\ndefault=gtk\n' > ~/.config/xdg-desktop-portal/portals.conf
set_theme() { gsettings set org.gnome.desktop.interface color-scheme "$1"; sleep 2; }
set_theme prefer-light
is "looks" "$(./out/gallery --looks)" "light moving"
gsettings set org.gnome.desktop.interface enable-animations false; sleep 1
is "looks without animation" "$(./out/gallery --looks)" "light still"
gsettings set org.gnome.desktop.interface enable-animations true

say "the window follows the theme without input"
./out/app & app=$!
sleep 5
[ "$kind" = x11 ] && is "the icon of the window" "$(xprop -id "$(id)" _NET_WM_ICON | grep -c '128 x 128')" 1
shot 1-light; is "the first frames" "$(ground 1-light)" light
set_theme prefer-dark
shot 2-dark; is "the desktop is dark" "$(ground 2-dark)" dark
set_theme default
shot 3-default; is "the desktop says nothing" "$(ground 3-default)" light

say "start at login"
click 222 26
shot 4-settings
click 581 272
shot 5-switch
entry=~/.config/autostart/my-app.desktop
cat "$entry"
desktop-file-validate "$entry"; is "the entry is valid" $? 0
is "the entry runs the app" "$(grep -c "^Exec=\"$PWD/out/app\" \"--tray\"$" "$entry")" 1
click 581 272
is "off again" "$(ls "$entry" 2>/dev/null)" ""

say "it waits in the tray"
item=$(gdbus call --session --dest org.kde.StatusNotifierWatcher --object-path /StatusNotifierWatcher --method org.freedesktop.DBus.Properties.Get org.kde.StatusNotifierWatcher RegisteredStatusNotifierItems)
echo "$item"
name=$(echo "$item" | grep -o 'org.kde.StatusNotifierItem-[0-9]*-[0-9]*' | head -n 1)
shut
shot 6-tray
is "windows after closing" "$(windows)" 0
kill -0 $app; is "the app runs" $? 0
./out/app; is "a second launch ends with" $? 0
sleep 1
is "and shows the first" "$(windows)" 1
shut
is "windows after closing again" "$(windows)" 0
gdbus call --session --dest "$name" --object-path /StatusNotifierItem --method org.kde.StatusNotifierItem.Activate 0 0
sleep 1
is "a click on the icon shows it" "$(windows)" 1
gdbus call --session --dest "$name" --object-path /MenuBar --method com.canonical.dbusmenu.GetLayout 0 -- -1 '[]'
if [ "$kind" = x11 ]; then
    shut
    menu 1139 13
    shot 7-menu
    # The first item, by keys.
    xdotool key Down Return; sleep 1
    is "Open in the menu of the panel shows it" "$(windows)" 1
    menu 1139 13
    xdotool key Up Return
else
    menu 1207 15
    shot 7-menu
    gdbus call --session --dest "$name" --object-path /MenuBar --method com.canonical.dbusmenu.Event 3 clicked '<0>' 0
fi
sleep 2
if kill -0 $app 2>/dev/null; then echo "BAD  Quit in the menu did not end it"; bad=1; kill $app; else wait $app; is "Quit in the menu ends it with" $? 0; fi

say "a desktop without a tray"
pkill -f 'xfce4-panel|waybar'; sleep 2
./out/app & app=$!
sleep 4
is "windows" "$(windows)" 1
shut; sleep 2
if kill -0 $app 2>/dev/null; then echo "BAD  it hides where nobody finds it"; bad=1; kill $app; else wait $app; is "closing ends it with" $? 0; fi
tail -n 5 out/sway.log out/waybar.log out/panel.log 2>/dev/null
[ "$kind" = wayland ] && swaymsg exit
exit $bad