#!/bin/zsh
# Packs the game into ONE self-contained app: build-xcode/Debug/wipEout.app.
#
# Copy that app anywhere - a USB stick, another Mac's Applications folder - and
# it plays: every asset (WipEout, 2097, WipEout 3, the music, the CC0
# materials) is inside it, and so is SDL, which on this Mac comes from
# Homebrew. On its first run on a Mac it seeds that Mac's Application Support
# folder with the save, records, ghosts and attract replays packed here.
#
# Build the game first (Xcode, Cmd+B, or the xcodebuild line in CLAUDE.md).
# Usage:  tools/make_portable_app.sh [output folder]

set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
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

# What the first run on another Mac starts from: settings, records, ghosts,
# splits, best laps and the attract-mode replays. Not the hundreds of race replays.
setopt null_glob
for f in "$ROOT"/save.dat "$ROOT"/attract-*.dat "$ROOT"/ghost-*.dat "$ROOT"/splits-*.dat "$ROOT"/replay-best-*.dat; do
	cp "$f" "$APP/Contents/Resources/userdata/"
done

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

# Sign everything ad hoc, the libraries first: Apple Silicon will not run an
# unsigned or modified binary.
codesign --force -s - "$APP/Contents/Frameworks/libSDL3.dylib"
codesign --force -s - "$APP/Contents/Frameworks/libSDL2-2.0.0.dylib"
codesign --force -s - "$APP"
codesign --verify --deep "$APP"

echo "Done: $APP ($(du -sh "$APP" | cut -f1))"
