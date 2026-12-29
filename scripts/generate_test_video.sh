#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT_DIR="${ROOT_DIR}/device/sony/vita/VitaBench/res/raw"
OUT_MP4="${OUT_DIR}/vitabench_sample.mp4"

if [ -f "${OUT_MP4}" ] && [ "${1:-}" != "--force" ]; then
    echo "Test video already exists: ${OUT_MP4}"
    exit 0
fi

if ! command -v ffmpeg >/dev/null 2>&1; then
    echo "ERROR: ffmpeg is required on the host to generate ${OUT_MP4}"
    exit 1
fi

mkdir -p "${OUT_DIR}"

echo "Generating deterministic RGBW H.264 test clip -> ${OUT_MP4}..."
# 640x360 @ 30fps, 4 seconds, H.264 Baseline (yuv420p, level 3.0) + 440Hz AAC.
# Quadrants: top-left Red, top-right Green, bottom-left Blue, bottom-right White.
# A narrow cyan vertical bar sweeps across the center band (y=165..195) without
# crossing any quadrant sampling center (25%/75% X, 25%/75% Y).
ffmpeg -y -hide_banner -loglevel error \
    -f lavfi -i "color=c=0xff0000:s=320x180:r=30:d=4" \
    -f lavfi -i "color=c=0x00ff00:s=320x180:r=30:d=4" \
    -f lavfi -i "color=c=0x0000ff:s=320x180:r=30:d=4" \
    -f lavfi -i "color=c=0xffffff:s=320x180:r=30:d=4" \
    -f lavfi -i "color=c=0x00ffff:s=24x30:r=30:d=4" \
    -f lavfi -i "sine=frequency=440:sample_rate=48000:duration=4" \
    -filter_complex "\
[0:v][1:v]hstack=inputs=2[top];\
[2:v][3:v]hstack=inputs=2[bot];\
[top][bot]vstack=inputs=2[base];\
[base][4:v]overlay=x='mod(t*160,640-24)':y=165:shortest=1,format=yuv420p[vout]" \
    -map "[vout]" -map 5:a \
    -c:v libx264 -profile:v baseline -level 3.0 -pix_fmt yuv420p \
    -g 30 -bf 0 -b:v 400k -maxrate 600k -bufsize 800k \
    -c:a aac -b:a 64k -ac 2 -ar 48000 \
    -movflags +faststart \
    "${OUT_MP4}"

ls -lh "${OUT_MP4}"
if command -v ffprobe >/dev/null 2>&1; then
    ffprobe -v error -select_streams v:0 \
        -show_entries stream=codec_name,profile,pix_fmt,width,height,r_frame_rate,duration \
        -of default=noprint_wrappers=1 "${OUT_MP4}"
fi
