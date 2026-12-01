#!/usr/bin/env bash
# Writes the probe's elementary streams to $1 with host FFmpeg (libx264).
set -euo pipefail
out=$1
mkdir -p "$out"
encode() {
    local name=$1 size=$2 rate=$3; shift 3
    ffmpeg -hide_banner -loglevel error -nostdin -y -f lavfi \
        -i "testsrc2=size=$size:rate=$rate:duration=3" -pix_fmt yuv420p "$@" "$out/$name"
}
# Each H.264 access unit starts with a delimiter, where the probe splits them.
avc() {
    local name=$1 size=$2 rate=$3 profile=$4 level=$5 bitrate=$6
    encode "$name" "$size" "$rate" -c:v libx264 -profile:v "$profile" -level:v "$level" \
        -b:v "$bitrate" -g "$rate" -bf "$([ "$profile" = baseline ] && echo 0 || echo 2)" \
        -x264-params aud=1 -f h264
}
avc avc-baseline-320x180.264 320x180 15 baseline 3.0 384k
avc avc-main-640x360.264 640x360 30 main 3.1 1200k
avc avc-high-1280x720.264 1280x720 30 high 3.1 2500k
avc avc-high-1920x1080.264 1920x1080 30 high 4.0 5000k
encode mpeg4-simple-640x360.m4v 640x360 30 -c:v mpeg4 -b:v 1000k -g 30 -bf 0 -f m4v
encode h263-352x288.263 352x288 15 -c:v h263 -b:v 384k -g 15 -f h263
