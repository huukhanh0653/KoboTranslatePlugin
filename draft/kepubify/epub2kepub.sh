#!/bin/sh
set -eu

KEPUBIFY=/mnt/onboard/.adds/kepubify/kepubify
INPUT_DIR=/mnt/onboard/Books
OUTPUT_DIR=/mnt/onboard/Books

if [ ! -x "$KEPUBIFY" ]; then
    echo "Không tìm thấy kepubify hoặc file chưa có quyền chạy: $KEPUBIFY" >&2
    exit 1
fi

if [ ! -d "$INPUT_DIR" ]; then
    echo "Không tìm thấy thư mục đầu vào: $INPUT_DIR" >&2
    exit 1
fi

mkdir -p "$OUTPUT_DIR"

if ! find "$INPUT_DIR" -maxdepth 1 -type f -iname '*.epub' ! -iname '*.kepub.epub' -print | grep -q .; then
    echo "Không có file EPUB nào trong $INPUT_DIR" >&2
    exit 1
fi

find "$INPUT_DIR" -maxdepth 1 -type f -iname '*.epub' ! -iname '*.kepub.epub' -print |
    while IFS= read -r epub; do
        "$KEPUBIFY" -i -o "$OUTPUT_DIR" "$epub" || exit 1
    done

find "$INPUT_DIR" -maxdepth 1 -type f -iname '*.epub' ! -iname '*.kepub.epub' -print |
    while IFS= read -r epub; do
        rm -f "$epub" || exit 1
    done