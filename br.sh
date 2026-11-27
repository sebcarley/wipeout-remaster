#!/bin/zsh
set -e

# Clean up any orphaned tmp folder from a previous failed run
if [[ -d wipeout-assets-tmp && ! -d build/wipeout ]]; then
    echo "Recovering orphaned assets from previous run..."
    mv wipeout-assets-tmp build/wipeout
fi

# Move assets out so linker can write build/wipeout
mv build/wipeout wipeout-assets-tmp
# Build (produces fresh build/wipeout binary)
cmake --build build
# Rename new binary, restore assets to where the binary expects them
mv build/wipeout build/wipegame-new
mv wipeout-assets-tmp build/wipeout
# Run unless --build-only flag passed
if [[ "$1" != "--build-only" ]]; then
    ./build/wipegame-new
fi
