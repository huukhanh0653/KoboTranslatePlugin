#!/bin/sh
SRC="$1"
TGT="$2"
FONT="$3"
CONTENT="$4"

BIN="/mnt/onboard/.adds/translate/google-translate"

if [ -x "$BIN" ] && [ -n "$CONTENT" ]; then
    if ["$FONT" == "ja"]
    "$BIN" "$SRC" "$TGT" "$FONT" "$CONTENT" >/dev/null 2>&1 &
end
else 
    "$BIN" "$SRC" "$TGT" "NotoSans-Regular.ttf" "$CONTENT" >/dev/null 2>&1 &
fi