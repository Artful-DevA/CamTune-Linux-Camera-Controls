#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
#
# End-to-end checks of a Windows build, run in CI (MSYS2 UCRT64 shell, as
# administrator, with ffmpeg installed). ffmpeg's DirectShow input reads the
# virtual camera the same way Zoom, Teams, OBS and browsers do.
#
#   packaging/windows/test-windows.sh DIR   (DIR holds camtune.exe and camtune-vcam.dll)

set -eu
dir=$1
sender=${SENDER:-build-win/camtune_vcam_sender.exe}
tmp=$(mktemp -d)

fail() { echo "FAIL: $*" >&2; exit 1; }

# Reads one pixel (R G B) from frame $3 of a raw rgb24 file.
pixel() { # file width height x y
    od -An -tu1 -j $((($5 * $2 + $4) * 3)) -N3 "$1" | tr -s ' ' | sed 's/^ //'
}

grab() { # out.rgb  -> prints WxH; grabs 10 frames, keeps the last one
    ffmpeg -hide_banner -loglevel info -f dshow -i "video=CamTune Camera" -frames:v 10 \
        -f rawvideo -pix_fmt rgb24 -y "$tmp/all.rgb" 2>"$tmp/ffmpeg.log" || { cat "$tmp/ffmpeg.log" >&2; return 1; }
    size=$(grep -o 'Video: [^,]*, [^,]*, [0-9]*x[0-9]*' "$tmp/ffmpeg.log" | head -1 | grep -o '[0-9]*x[0-9]*$')
    w=${size%x*}; h=${size#*x}
    total=$(stat -c %s "$tmp/all.rgb")
    frame=$((w * h * 3))
    [ "$frame" -gt 0 ] && [ $((total % frame)) -eq 0 ] || fail "odd capture size $total for ${w}x${h}"
    tail -c "$frame" "$tmp/all.rgb" > "$1"
    echo "${w}x${h}"
}

echo "== register the filter"
regsvr32 //s "$(cygpath -w "$dir/camtune-vcam.dll")" || fail "regsvr32 failed"

echo "== the camera is listed"
ffmpeg -hide_banner -f dshow -list_devices true -i dummy 2>&1 | tee "$tmp/list.log" || true
grep -q '"CamTune Camera"' "$tmp/list.log" || fail "CamTune Camera not listed"

echo "== nothing sending: the filter shows its placeholder"
size=$(grab "$tmp/ph.rgb") || fail "could not read the placeholder"
echo "placeholder $size: centre $(pixel "$tmp/ph.rgb" 1280 720 640 360)"
[ "$size" = 1280x720 ] || fail "placeholder is $size, expected 1280x720"

echo "== frames from the output path (640x480 red)"
"$sender" 640 480 25 > "$tmp/sender.log" 2>&1 &
spid=$!
sleep 2
size=$(grab "$tmp/red.rgb") || fail "could not read sent frames"
set -- $(pixel "$tmp/red.rgb" 640 480 320 240)
echo "sent $size: centre $1 $2 $3"
[ "$size" = 640x480 ] || fail "got $size, expected 640x480"
[ "$1" -gt 200 ] && [ "$2" -lt 50 ] && [ "$3" -lt 50 ] || fail "centre pixel $1 $2 $3 is not red"
# Orientation: the top-left corner must be red as well (a flipped or
# shifted picture would show a black border).
set -- $(pixel "$tmp/red.rgb" 640 480 2 2)
[ "$1" -gt 200 ] || fail "top-left pixel $1 $2 $3 is not red"
kill $spid 2>/dev/null || true
wait $spid 2>/dev/null || true
cat "$tmp/sender.log"
grep -q "readers: 1" "$tmp/sender.log" || fail "the sender did not see the reader"

echo "== the app: command line, remote control and virtual camera"
# Without MSYS2 on PATH, so a DLL missing from the bundle fails here.
app() { PATH="/c/Windows/system32:/c/Windows:/usr/bin" "$dir/camtune.exe" "$@"; }
app --version
app &
apid=$!
sleep 8
app --status || fail "--status did not reach the running app"
app --virtual-camera on || fail "--virtual-camera on failed"
sleep 3
app --status | tee "$tmp/status.txt"
size=$(grab "$tmp/app.rgb") || fail "could not read frames from the app"
echo "app sends $size: centre $(pixel "$tmp/app.rgb" ${size%x*} ${size#*x} $((${size%x*} / 2)) $((${size#*x} / 2)))"
# The app's own "no camera" picture must arrive, not the filter's placeholder.
cmp -s "$tmp/app.rgb" "$tmp/ph.rgb" && fail "the app is on but the camera still shows the filter's placeholder"
app --quit || fail "--quit failed"
for _ in 1 2 3 4 5 6 7 8 9 10; do
    kill -0 $apid 2>/dev/null || break
    sleep 1
done
kill -0 $apid 2>/dev/null && fail "the app did not quit"

echo "== unregister"
regsvr32 //s //u "$(cygpath -w "$dir/camtune-vcam.dll")" || fail "unregister failed"
echo "All Windows checks passed."
