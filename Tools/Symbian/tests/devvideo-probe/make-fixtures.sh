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
# <name>.ts holds each unit's decoding and presentation timestamps in
# microseconds from the first, from an MP4 mux of the same encode, which is
# kept as <name>.mp4 for the player tests when keep_mp4 is set.
avc() {
    local name=$1 size=$2 rate=$3 profile=$4 level=$5 bitrate=$6 bframes=$7 x264=${8:-}
    local mp4="$out/$name.mp4"
    encode "$name.mp4" "$size" "$rate" -c:v libx264 -profile:v "$profile" -level:v "$level" \
        -b:v "$bitrate" -g "$rate" -bf "$bframes" -x264-params "aud=1$x264"
    ffmpeg -hide_banner -loglevel error -nostdin -y -i "$mp4" -c:v copy -bsf:v h264_mp4toannexb -f h264 "$out/$name"
    ffprobe -v error -select_streams v -show_entries packet=dts_time,pts_time -of csv=p=0 "$mp4" |
        awk -F, 'NR == 1 { base = $2 } { printf "%d %d\n", ($2 - base) * 1000000 + 0.5, ($1 - base) * 1000000 + 0.5 }' \
        > "$out/$name.ts"
    if [[ ${keep_mp4:-} ]]; then mv "$mp4" "$out/${name%.264}.mp4"; else rm "$mp4"; fi
}
avc avc-baseline-320x180.264 320x180 15 baseline 3.0 384k 0
keep_mp4=1 avc avc-main-640x360.264 640x360 30 main 3.1 1200k 2
avc avc-main-ipp-640x360.264 640x360 30 main 3.1 1200k 0
avc avc-main-b1-640x360.264 640x360 30 main 3.1 1200k 1
avc avc-main-flat-640x360.264 640x360 30 main 3.1 1200k 2 :b-pyramid=none
keep_mp4=1 avc avc-high-1280x720.264 1280x720 30 high 3.1 2500k 2
avc avc-high-ipp-1280x720.264 1280x720 30 high 3.1 2500k 0
keep_mp4=1 avc avc-high-1920x1080.264 1920x1080 30 high 4.0 5000k 2
avc avc-high-ipp-1920x1080.264 1920x1080 30 high 4.0 5000k 0
encode mpeg4-simple-640x360.m4v 640x360 30 -c:v mpeg4 -b:v 1000k -g 30 -bf 0 -f m4v
encode h263-352x288.263 352x288 15 -c:v h263 -b:v 384k -g 15 -f h263
# The B-frame streams with max_num_reorder_frames 0 in their SPS.
for stream in avc-main-640x360 avc-high-1280x720 avc-high-1920x1080; do
    r0=${stream%-*}-r0-${stream##*-}
    python3 "$(dirname "$0")/rewrite-reorder.py" "$out/$stream.264" "$out/$r0.264"
    cp "$out/$stream.264.ts" "$out/$r0.264.ts"
done
