#!/bin/bash
set -e

REPO_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILD_DIR="$REPO_DIR/build"
UNIV_DIR="/tmp/build_universal"
DEST_VST3="/Library/Audio/Plug-Ins/VST3/cifrotronika.vst3"
NCPU=$(sysctl -n hw.ncpu 2>/dev/null || echo 4)

JUCE_ARG=""
if [ -n "${JUCE_DIR:-}" ]; then
    JUCE_ARG="-DJUCE_DIR=$JUCE_DIR"
elif [ -d "$HOME/MixHelper/vst_src/JUCE" ]; then
    JUCE_ARG="-DJUCE_DIR=$HOME/MixHelper/vst_src/JUCE"
fi

echo "==> [1/4] Building native targets & running tests..."
cmake -B "$BUILD_DIR" -S "$REPO_DIR" -DCMAKE_BUILD_TYPE=Release $JUCE_ARG
cmake --build "$BUILD_DIR" -j"$NCPU"
ctest --test-dir "$BUILD_DIR" --output-on-failure

echo "==> [2/4] Building Universal 2 VST3 (arm64 + x86_64)..."
cmake -B "$UNIV_DIR" -S "$REPO_DIR" -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64" $JUCE_ARG
cmake --build "$UNIV_DIR" --target cifrotronika_VST3 --config Release -j"$NCPU"

echo "==> [3/4] Removing legacy TapeDbVst and installing cifrotronika to $DEST_VST3..."
rm -rf /Library/Audio/Plug-Ins/VST3/TapeDbVst.vst3* "$HOME/Library/Audio/Plug-Ins/VST3/TapeDbVst.vst3"*
rm -rf "$DEST_VST3"
cp -R "$UNIV_DIR/cifrotronika_artefacts/Release/VST3/cifrotronika.vst3" "$DEST_VST3"
xattr -cr "$DEST_VST3" 2>/dev/null || true
codesign --force --deep -s - "$DEST_VST3"

echo "==> [4/4] Verifying VST3 signature & scanner..."
codesign -v "$DEST_VST3"
SCANNER="/Applications/Ableton Live 12 Suite.app/Contents/App-Resources/Extensions/PluginScanner/Ableton Plugin Scanner"
if [ -f "$SCANNER" ]; then
    "$SCANNER" -d "/tmp/test_db.txt" --vst3 "$DEST_VST3" -v >/dev/null 2>&1 || true
fi

echo "=========================================================="
echo " cifrotronika (Vendor: DakMega) installed successfully!"
echo " Location: $DEST_VST3"
echo "=========================================================="
