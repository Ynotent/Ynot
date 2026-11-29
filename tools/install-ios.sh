#!/usr/bin/env bash
# Put Ynot on your iPhone or iPad from your Mac, signed with your own Apple ID (free works).
#
#   1. Install Xcode (App Store), open it once, and sign in: Xcode > Settings > Accounts > +.
#   2. Plug in the iPhone/iPad with a cable, unlock it and tap "Trust".
#      On the device: Settings > Privacy & Security > Developer Mode > On (it restarts).
#   3. cd ~/Ynot && git pull && ./tools/install-ios.sh
#   4. First launch: Settings > General > VPN & Device Management > your Apple ID > Trust.
#
# With a free Apple ID the app works for 7 days; run this again to renew it.
set -eu
cd "$(dirname "$0")/.."
command -v xcodebuild >/dev/null || { echo "Install Xcode from the App Store first."; exit 1; }

# Your signing team: from the first Apple Development certificate in your keychain.
TEAM="${YNOT_TEAM:-}"
if [ -z "$TEAM" ]; then
    TEAM=$(security find-certificate -a -c "Apple Development" -p 2>/dev/null \
        | openssl x509 -noout -subject 2>/dev/null | sed -n 's/.*OU *= *\([A-Z0-9]\{10\}\).*/\1/p' | head -1)
fi
if [ -z "$TEAM" ]; then
    echo "No signing team found. In Xcode: Settings > Accounts > add your Apple ID, then select it"
    echo "and click Manage Certificates > + > Apple Development. Then run this again."
    echo "(Or pass it yourself: YNOT_TEAM=ABCDE12345 ./tools/install-ios.sh)"
    exit 1
fi
BUNDLE="${YNOT_BUNDLE_ID:-com.ynot.app.$(echo "$TEAM" | tr 'A-Z' 'a-z')}"
echo "== Team $TEAM, app id $BUNDLE"

echo "== Building for iPhone/iPad (first time ~10-15 min)"
cmake -S . -B build-ios-device -G Xcode -DYNOT_BUILD_APP=ON -DYNOT_BUILD_TESTS=OFF \
      -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_DEPLOYMENT_TARGET=16.0 \
      -DYNOT_BUNDLE_ID="$BUNDLE" \
      -DCMAKE_XCODE_ATTRIBUTE_DEVELOPMENT_TEAM="$TEAM" \
      -DCMAKE_XCODE_ATTRIBUTE_CODE_SIGN_STYLE=Automatic >/dev/null
cmake --build build-ios-device --target YnotApp --config Release -- \
      -sdk iphoneos -allowProvisioningUpdates -quiet
APP=$(find build-ios-device -path "*Release-iphoneos*/Ynot.app" -type d -prune | head -1)
[ -n "$APP" ] || APP=$(find build-ios-device -path "*Release*/Ynot.app" -type d -prune | head -1)
[ -n "$APP" ] || { echo "Built, but Ynot.app wasn't found."; exit 1; }

echo "== Installing on your device"
LIST=$(mktemp)
xcrun devicectl list devices --json-output "$LIST" >/dev/null 2>&1 || true
DEVICE=$(/usr/bin/python3 -c '
import json,sys
d=json.load(open(sys.argv[1]))
for x in d.get("result",{}).get("devices",[]):
    if x.get("connectionProperties",{}).get("tunnelState")!="unavailable" and x.get("hardwareProperties",{}).get("platform")=="iOS":
        print(x["identifier"]); break
' "$LIST" 2>/dev/null || true)
rm -f "$LIST"
if [ -z "$DEVICE" ]; then
    echo "No iPhone/iPad connected (plug it in, unlock it, tap Trust). The app is at:"
    echo "  $APP"
    exit 1
fi
xcrun devicectl device install app --device "$DEVICE" "$APP"
echo "Done: Ynot is on your device. First launch: Settings > General > VPN & Device Management > Trust."
