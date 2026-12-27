#!/bin/sh
# A desktop of Wayland that draws no frames, as GNOME: the window has to come through XWayland, with a frame and a button to
# close it. Weston is such a desktop. It needs a D-Bus session: dbus-run-session -- sh tools/linux-frame.sh <folder>
shots=$1
mkdir -p "$shots"
bad=0
is() { if [ "$2" = "$3" ]; then echo "ok   $1: $2"; else echo "BAD  $1: $2, not $3"; bad=1; fi; }
unset DISPLAY WAYLAND_DISPLAY
export XDG_CURRENT_DESKTOP=weston XDG_SESSION_TYPE=wayland
# Weston says where X11 is only to what it starts.
printf '#!/bin/sh\necho "$DISPLAY" > %s/out/display\nexec sleep 600\n' "$PWD" > out/tell.sh; chmod +x out/tell.sh; rm -f out/display
printf '[autolaunch]\npath=%s/out/tell.sh\n' "$PWD" > out/weston.ini
weston --config="$PWD/out/weston.ini" --backend=headless --renderer=pixman --xwayland --width=1280 --height=900 --socket=wayland-frame --debug > out/weston.log 2>&1 &
weston=$!
for i in 1 2 3 4 5 6 7 8 9 10; do [ -s out/display ] && break; sleep 1; done
export WAYLAND_DISPLAY=wayland-frame DISPLAY="$(cat out/display)"
echo "X11 at $DISPLAY"
./out/app &
app=$!
sleep 8
id=$(xdotool search --name 'My app' | head -n 1)
xwininfo -tree -id "$id" | head -n 12
is "the window is one of X11" "$([ -n "$id" ] && echo yes)" yes
root=$(xwininfo -root | sed -n 's/.*Window id: \(0x[0-9a-f]*\).*/\1/p')
is "and has a frame around it" "$(xwininfo -tree -id "$id" | grep -c "Parent window id: $root")" 0
xprop -id "$id" _NET_FRAME_EXTENTS
(cd "$shots" && weston-screenshooter && mv wayland-screenshot-*.png 1-frame.png)
kill "$app"; wait "$app" 2>/dev/null
# Without XWayland it opens as it is.
DISPLAY= ./out/app &
app=$!
sleep 6
is "without X11 the app runs too" "$(kill -0 $app 2>/dev/null; echo $?)" 0
(cd "$shots" && weston-screenshooter && mv wayland-screenshot-*.png 2-bare.png)
kill "$app" "$weston"
[ $bad = 0 ] || tail -n 40 out/weston.log
exit $bad