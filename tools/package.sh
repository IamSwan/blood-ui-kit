#!/bin/sh
# Packs a program for other people. macOS: an app bundle and a disk image with it. Linux: an archive with a script that
# installs for one user, without administrator rights, and removes again. For Windows there is `installer/`.
#   tools/package.sh <program> <title> <id> <version> <icon.ico> <folder>
#   tools/package.sh out/app "My app" my-app 0.1.0 template/app.ico out/package
# <title> is the title of the window, <id> what the app calls itself for `Autostart.new`. Needs python3; on Linux patchelf.
# macOS: with SIGN="Developer ID Application: ..." it is signed for others; without, only for this machine, and people
# have to allow the app in Settings > Privacy & Security.
set -e
if [ $# != 6 ]; then sed -n '2,9s/^# \{0,1\}//p' "$0"; exit 2; fi
program=$1 title=$2 id=$3 version=$4 icon=$5 out=$6
# Blood names the windows so on Linux, and a desktop looks for the icon by that name.
name=$(printf %s "$title" | tr 'A-Z ' 'a-z-')
mkdir -p "$out"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
# The frames of the icon that are PNG, as <side>.png.
python3 - "$icon" "$work" <<'END'
import struct, sys
data = open(sys.argv[1], "rb").read()
for i in range(struct.unpack_from("<H", data, 4)[0]):
    size, at = struct.unpack_from("<II", data, 6 + 16 * i + 8)
    if data[at : at + 4] == b"\x89PNG":
        open(f"{sys.argv[2]}/{struct.unpack_from('>I', data, at + 16)[0]}.png", "wb").write(data[at : at + size])
END
test -f "$work/256.png" || { echo "$icon needs a frame of 256 pixels, as PNG"; exit 1; }
xml() { printf %s "$1" | sed 's/&/\&amp;/g; s/</\&lt;/g'; }

if [ "$(uname -s)" = Darwin ]; then
    app="$out/$title.app"
    rm -rf "$app"
    mkdir -p "$app/Contents/MacOS" "$app/Contents/Resources" "$work/icon.iconset" "$work/disk"
    cp "$program" "$app/Contents/MacOS/$name"
    side() { if [ -f "$work/$1.png" ]; then cp "$work/$1.png" "$work/icon.iconset/$2.png"; else sips -z "$1" "$1" "$work/256.png" --out "$work/icon.iconset/$2.png" >/dev/null; fi; }
    side 16 icon_16x16; side 32 icon_16x16@2x; side 32 icon_32x32; side 64 icon_32x32@2x
    side 128 icon_128x128; side 256 icon_128x128@2x; side 256 icon_256x256
    iconutil -c icns -o "$app/Contents/Resources/icon.icns" "$work/icon.iconset"
    least=$(otool -l "$program" | awk '/minos/ { print $2; exit }')
    cat > "$app/Contents/Info.plist" <<END
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>CFBundleName</key><string>$(xml "$title")</string>
    <key>CFBundleDisplayName</key><string>$(xml "$title")</string>
    <key>CFBundleIdentifier</key><string>$id</string>
    <key>CFBundleVersion</key><string>$version</string>
    <key>CFBundleShortVersionString</key><string>$version</string>
    <key>CFBundlePackageType</key><string>APPL</string>
    <key>CFBundleExecutable</key><string>$name</string>
    <key>CFBundleIconFile</key><string>icon</string>
    <key>LSMinimumSystemVersion</key><string>${least:-14.0}</string>
    <key>NSHighResolutionCapable</key><true/>
</dict>
</plist>
END
    plutil -lint -s "$app/Contents/Info.plist"
    if [ -n "$SIGN" ]; then codesign --force --options runtime --timestamp --sign "$SIGN" "$app"; else codesign --force --sign - "$app"; fi
    codesign --verify --strict "$app"
    cp -R "$app" "$work/disk/"
    ln -s /Applications "$work/disk/Applications"
    rm -f "$out/$name-$version.dmg"
    hdiutil create -quiet -volname "$title" -srcfolder "$work/disk" -format UDZO "$out/$name-$version.dmg"
    echo "$app"
    echo "$out/$name-$version.dmg"
    exit
fi

top="$work/$name-$version"
# X11 has the name of the program, with a capital.
class=$(printf %s "$name" | cut -c1 | tr a-z A-Z)$(printf %s "$name" | cut -c2-)
mkdir -p "$top/files/bin" "$top/files/lib" "$top/icons"
cp "$program" "$top/files/bin/$name"
# What no distribution has. The other libraries are those every desktop has.
cp -L "$(ldd "$program" | awk '/libwgpu_native/ { print $3 }')" "$top/files/lib/"
patchelf --set-rpath '$ORIGIN/../lib' "$top/files/bin/$name"
for f in "$work"/*.png; do cp "$f" "$top/icons/"; done
cat > "$top/install.sh" <<END
#!/bin/sh
# ./install.sh installs $title for this user, or brings it up to date. ./install.sh --remove takes it away again.
set -e
cd "\$(dirname "\$0")"
name='$name' id='$id'
data="\${XDG_DATA_HOME:-\$HOME/.local/share}"
to="\$HOME/.local/opt/\$name"
entry="\$data/applications/\$name.desktop"
refresh() { for c in "update-desktop-database -q \$data/applications" "gtk-update-icon-cache -q -t \$data/icons/hicolor"; do \$c 2>/dev/null || true; done; }
if [ "\$1" = --remove ]; then
    rm -rf "\$to"
    rm -f "\$entry" "\${XDG_CONFIG_HOME:-\$HOME/.config}/autostart/\$id.desktop" "\$data"/icons/hicolor/*/apps/"\$name".png
    refresh
    exit
fi
mkdir -p "\$HOME/.local/opt" "\$data/applications"
# A program that runs keeps its old files.
rm -rf "\$to.new"
cp -R files "\$to.new"
rm -rf "\$to"
mv "\$to.new" "\$to"
for f in icons/*.png; do
    side=\$(basename "\$f" .png)
    mkdir -p "\$data/icons/hicolor/\${side}x\$side/apps"
    cp "\$f" "\$data/icons/hicolor/\${side}x\$side/apps/\$name.png"
done
cat > "\$entry" <<ENTRY
[Desktop Entry]
Type=Application
Name=$title
Exec="\$to/bin/\$name"
Icon=\$name
Terminal=false
StartupWMClass=$class
Categories=Utility;
ENTRY
refresh
END
chmod +x "$top/install.sh"
tar -czf "$out/$name-$version-$(uname -m).tar.gz" -C "$work" "$name-$version"
echo "$out/$name-$version-$(uname -m).tar.gz"