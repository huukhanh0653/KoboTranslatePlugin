#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
cd "$SCRIPT_DIR"

if ! command -v sshpass >/dev/null 2>&1; then
    printf 'Error: sshpass is required. Install it with: sudo apt install sshpass\n' >&2
    exit 1
fi

arm-linux-musleabihf-g++ \
    -std=c++17 \
    -O2 \
    -static \
    "$SCRIPT_DIR/main.cpp" \
    -I"$SCRIPT_DIR" \
    -I"$SCRIPT_DIR/../FBInk" \
    "$SCRIPT_DIR/../FBInk/Release/libfbink.a" \
    -lm \
    -lpthread \
    -o "$SCRIPT_DIR/language-selector"

SSHPASS='0653' sshpass -e scp -P 2222 \
    "$SCRIPT_DIR/language-selector" \
    root@192.168.1.161:/mnt/onboard/.adds/translate/language-selector
