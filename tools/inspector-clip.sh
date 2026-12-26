#!/usr/bin/env bash
# SPDX-License-Identifier: MPL-2.0
# Makes the Inspector's clip anew (docs/examples/inspector_clip.cpp): the picture in README.md,
# docs/images/inspector.webp, and a film for posts, build/inspector-clip/inspector.mp4 (not in git).
# Needs a GPU and the debug build:
#
#   cmake --build --preset debug --target inspector_clip && tools/inspector-clip.sh
#
# ffmpeg comes from nixpkgs when there is none.
set -euo pipefail
cd "$(dirname "$0")/.."

program=build/debug/docs/examples/inspector_clip
if [[ ! -x $program ]]; then
  echo "inspector-clip: $program is missing; build it first" >&2
  exit 1
fi
ffmpeg=(ffmpeg)
if ! command -v ffmpeg >/dev/null; then
  ffmpeg=(nix shell nixpkgs#ffmpeg -c ffmpeg)
fi

out=build/inspector-clip
mkdir -p "$out"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkfifo "$work/frames"

# The frames first, without loss, so that no slow encoder holds up the program.
"${ffmpeg[@]}" -y -loglevel error -f rawvideo -pix_fmt rgb24 -s 1920x1080 -r 30 -i "$work/frames" \
  -c:v libx264rgb -preset ultrafast -qp 0 "$work/frames.mkv" &
encoder=$!
if ! "$program" "$work/frames" >"$out/log.txt"; then
  kill "$encoder" 2>/dev/null || true
  echo "inspector-clip: the clip failed (see above, and $out/log.txt); the picture stays as it was" >&2
  exit 1
fi
wait "$encoder"

"${ffmpeg[@]}" -y -loglevel error -i "$work/frames.mkv" \
  -c:v libx264 -preset slow -crf 18 -pix_fmt yuv420p -movflags +faststart "$out/inspector.mp4" &
film=$!
"${ffmpeg[@]}" -y -loglevel error -i "$work/frames.mkv" \
  -vf fps=15,scale=1280:-2:flags=lanczos -c:v libwebp_anim -quality 70 -compression_level 4 -loop 0 "$out/inspector.webp"
wait "$film"
mv "$out/inspector.webp" docs/images/inspector.webp
ls -l docs/images/inspector.webp "$out/inspector.mp4"
