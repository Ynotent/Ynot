#!/bin/sh
# Builds a drag-to-install disk image: Ynot.app, a shortcut to Applications, and a note on
# opening an unsigned test build.  Usage: tools/make-dmg.sh path/to/Ynot.app out.dmg
set -eu
app="$1"
out="$2"
stage="$(mktemp -d)"
trap 'rm -rf "$stage"' EXIT
ditto "$app" "$stage/Ynot.app"
ln -s /Applications "$stage/Applications"
cat > "$stage/Read me first.txt" <<'TXT'
Installing Ynot
1. Drag Ynot onto the Applications folder.
2. This test build isn't signed by Apple yet, so the first time macOS may say it can't be
   opened or is damaged. Open Terminal and run:
       xattr -cr /Applications/Ynot.app
   then open Ynot again. (Signed builds won't need this.)
TXT
rm -f "$out"
hdiutil create -volname "Ynot" -srcfolder "$stage" -ov -format UDZO "$out" >/dev/null
echo "made $out"
