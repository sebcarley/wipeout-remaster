#!/bin/zsh
# Packs the game into ONE self-contained app: build-xcode/Debug/wipEout.app.
#
# Copy that app anywhere - a USB stick, another Mac's Applications folder - and
# it plays: every asset (WipEout, 2097, WipEout 3, the music, the CC0
# materials) is inside it, and so is SDL, which on this Mac comes from
# Homebrew.
#
# It starts with a FRESH SAVE (27 Nov): the game's own default settings and
# records, as a new player's. Only the attract-mode replays are packed, and its
# first run on a Mac copies them into that Mac's Application Support folder.
# --with-save packs this checkout's save, records, ghosts, splits and best
# laps as well, for carrying your own game to another Mac of yours.
#
# --notarise (27 Nov) makes the app one a stranger's Mac opens with a
# double-click: signed with the Developer ID certificate in the keychain
# (hardened runtime, secure timestamp, the libraries first, never --deep),
# sent to Apple's notary service, the ticket stapled, Gatekeeper asked, and the
# result zipped as wipEout-app.zip in the repository's root for sharing. It
# uploads about 1 GB and waits for Apple, usually a few minutes. The notary
# credentials are a keychain profile stored once (MetalQuake's is reused):
#     xcrun notarytool store-credentials metalquake
# WIPEOUT_NOTARY_PROFILE names another. Without --notarise the app is signed
# ad hoc, which is all this Mac needs.
#
# Build the game first (Xcode, Cmd+B, or the xcodebuild line in CLAUDE.md).
# Usage:  tools/make_portable_app.sh [--with-save] [--notarise] [output folder]

set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
WITH_SAVE=0
NOTARISE=0
while [[ "$1" == --* ]]; do
	case "$1" in
		--with-save) WITH_SAVE=1 ;;
		--notarise|--notarize) NOTARISE=1 ;;
		*) echo "Unknown option $1"; exit 1 ;;
	esac
	shift
done
PROFILE="${WIPEOUT_NOTARY_PROFILE:-metalquake}"
BIN="$ROOT/build-xcode/Debug/wipeout"
OUT="${1:-$ROOT/build-xcode/Debug}"
APP="$OUT/wipEout.app"
SDL2="/opt/homebrew/opt/sdl2-compat/lib/libSDL2-2.0.0.dylib"
SDL3="/opt/homebrew/opt/sdl3/lib/libSDL3.0.dylib"

[[ -x "$BIN" ]] || { echo "No game binary at $BIN - build the game first."; exit 1; }
[[ -f "$SDL2" && -f "$SDL3" ]] || { echo "SDL is not where Homebrew puts it ($SDL2, $SDL3)."; exit 1; }
for d in wipeout wipeout2097 wipeout3 content; do
	[[ -d "$ROOT/$d" ]] || { echo "Missing asset folder $ROOT/$d"; exit 1; }
done

# Only ever remove an earlier copy of THIS app.
if [[ -d "$APP" ]]; then
	[[ -f "$APP/Contents/Info.plist" && "$APP" == *.app ]] || { echo "$APP is not an app; not touching it."; exit 1; }
	rm -rf "$APP"
fi

echo "Packing $APP"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Frameworks" "$APP/Contents/Resources/userdata"

cp "$BIN" "$APP/Contents/MacOS/wipeout"
cp "$SDL2" "$APP/Contents/Frameworks/libSDL2-2.0.0.dylib"
cp "$SDL3" "$APP/Contents/Frameworks/libSDL3.dylib"
chmod u+w "$APP/Contents/Frameworks/"*.dylib

# The game finds SDL2 beside itself; sdl2-compat looks for @loader_path/libSDL3.dylib.
install_name_tool -id @rpath/libSDL2-2.0.0.dylib "$APP/Contents/Frameworks/libSDL2-2.0.0.dylib"
install_name_tool -id @rpath/libSDL3.dylib "$APP/Contents/Frameworks/libSDL3.dylib"
install_name_tool -change "$SDL2" @executable_path/../Frameworks/libSDL2-2.0.0.dylib "$APP/Contents/MacOS/wipeout"
otool -L "$APP/Contents/MacOS/wipeout" | grep -q /opt/homebrew && { echo "The binary still names a Homebrew library."; exit 1; }

echo "Copying assets (about 1.1 GB)"
for d in wipeout wipeout2097 wipeout3 content; do
	rsync -a --exclude '.DS_Store' "$ROOT/$d" "$APP/Contents/Resources/"
done
[[ -f "$ROOT/gamecontrollerdb.txt" ]] && cp "$ROOT/gamecontrollerdb.txt" "$APP/Contents/Resources/"

# What the first run on another Mac starts from: the attract-mode replays, and
# with --with-save the settings, records, ghosts, splits and best laps too.
# Never the hundreds of race replays.
setopt null_glob
for f in "$ROOT"/attract-*.dat; do
	cp "$f" "$APP/Contents/Resources/userdata/"
done
if (( WITH_SAVE )); then
	for f in "$ROOT"/save.dat "$ROOT"/ghost-*.dat "$ROOT"/splits-*.dat "$ROOT"/replay-best-*.dat; do
		cp "$f" "$APP/Contents/Resources/userdata/"
	done
	echo "Packed this checkout's save and records (--with-save)."
else
	echo "A fresh save: no save.dat, records, ghosts or best laps packed."
fi

cat > "$APP/Contents/Info.plist" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>CFBundleExecutable</key>
	<string>wipeout</string>
	<key>CFBundleIdentifier</key>
	<string>com.wipeout-rewrite.wipeout</string>
	<key>CFBundleName</key>
	<string>wipEout</string>
	<key>CFBundleDisplayName</key>
	<string>wipEout</string>
	<key>CFBundlePackageType</key>
	<string>APPL</string>
	<key>CFBundleShortVersionString</key>
	<string>1.0</string>
	<key>CFBundleVersion</key>
	<string>1</string>
	<key>LSMinimumSystemVersion</key>
	<string>26.4</string>
	<key>LSApplicationCategoryType</key>
	<string>public.app-category.racing-games</string>
	<key>NSHighResolutionCapable</key>
	<true/>
	<key>GCSupportsControllerUserInteraction</key>
	<true/>
</dict>
</plist>
PLIST

if (( NOTARISE )); then
	# Developer ID, the hardened runtime, a secure timestamp; the libraries
	# first and then the app (inside out). No entitlements: the game loads only
	# the two libraries in its own bundle, which carry the same Team ID.
	SIGN_ID=$(security find-identity -v -p codesigning | awk -F'"' '/Developer ID Application/{print $2; exit}')
	[[ -n "$SIGN_ID" ]] || { echo "FAIL: no Developer ID Application certificate in the keychain."; exit 1; }
	echo "Signing with: $SIGN_ID"
	codesign --force --options runtime --timestamp --sign "$SIGN_ID" "$APP/Contents/Frameworks/libSDL3.dylib"
	codesign --force --options runtime --timestamp --sign "$SIGN_ID" "$APP/Contents/Frameworks/libSDL2-2.0.0.dylib"
	codesign --force --options runtime --timestamp --sign "$SIGN_ID" "$APP"
	codesign --verify --deep --strict "$APP" || { echo "FAIL: the signature does not verify."; exit 1; }

	echo "Notarising: zipping and uploading about 1 GB, then waiting for Apple (a few minutes)"
	NZ=$(mktemp -d "${TMPDIR:-/tmp}/wipeout-notary.XXXXXX")
	ditto -c -k --keepParent "$APP" "$NZ/app.zip"
	xcrun notarytool submit "$NZ/app.zip" --keychain-profile "$PROFILE" --wait > "$NZ/log" 2>&1 || true
	tail -8 "$NZ/log"
	if ! grep -q "status: Accepted" "$NZ/log"; then
		SUB=$(awk '/^ *id:/{print $2; exit}' "$NZ/log")
		[[ -n "$SUB" ]] && xcrun notarytool log "$SUB" --keychain-profile "$PROFILE" 2>&1 | tail -40
		echo
		echo "FAIL: Apple did not accept the app (its answer is above)."
		echo "  HTTP 403 and \"agreement\": sign in at https://developer.apple.com/account and accept the updated agreement, then run this again."
		echo "  No keychain profile: run  xcrun notarytool store-credentials $PROFILE  once."
		echo "The app at $APP is Developer ID signed but NOT notarised."
		rm -rf "$NZ"
		exit 1
	fi
	rm -rf "$NZ"
	xcrun stapler staple "$APP" || { echo "FAIL: could not staple the ticket."; exit 1; }
	spctl -a -vv -t exec "$APP" 2>&1 | sed 's/^/   /'
	spctl -a -t exec "$APP" || { echo "FAIL: Gatekeeper rejects the app."; exit 1; }
	# ditto, so the signature and the stapled ticket survive the zip.
	ZIP="$ROOT/wipEout-app.zip"
	rm -f "$ZIP"
	ditto -c -k --keepParent "$APP" "$ZIP"
	echo "Signed, notarised and stapled. To share: $ZIP ($(du -sh "$ZIP" | cut -f1))"
else
	# Sign everything ad hoc, the libraries first: Apple Silicon will not run an
	# unsigned or modified binary.
	codesign --force -s - "$APP/Contents/Frameworks/libSDL3.dylib"
	codesign --force -s - "$APP/Contents/Frameworks/libSDL2-2.0.0.dylib"
	codesign --force -s - "$APP"
	codesign --verify --deep "$APP"
fi

echo "Done: $APP ($(du -sh "$APP" | cut -f1))"
