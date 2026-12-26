#!/usr/bin/env bash
# SPDX-License-Identifier: MPL-2.0
# Makes the Inspector's clip (docs/examples/inspector_clip.cpp) in build/inspector-clip:
# inspector.webp, the picture in README.md, and inspector.mp4, a film for posts. Needs a GPU and
# the debug build:
#
#   cmake --build --preset debug --target inspector_clip && tools/inspector-clip.sh
#
# Then look at it, and show it in the README:
#
#   tools/inspector-clip.sh --publish [remote]    # origin, unless another is given
#
# The README links to the picture on the branch "media", which has one commit without a parent.
# Publishing replaces that commit, so the picture can change often and no history grows.
#
# ffmpeg comes from nixpkgs when there is none.
set -euo pipefail
cd "$(dirname "$0")/.."
out=build/inspector-clip

if [[ ${1:-} == --publish ]]; then
  picture=$out/inspector.webp
  if [[ ! -s $picture ]]; then
    echo "inspector-clip: $picture is missing; make the clip first" >&2
    exit 1
  fi
  blob=$(git hash-object -w "$picture")
  tree=$(printf '100644 blob %s\tinspector.webp\n' "$blob" | git mktree)
  commit=$(git commit-tree "$tree" -m "The Inspector's clip, shown in README.md (tools/inspector-clip.sh --publish)")
  git push --force "${2:-origin}" "$commit:refs/heads/media"  # this branch only
  exit
elif [[ $# -gt 0 ]]; then
  echo "usage: tools/inspector-clip.sh [--publish [remote]]" >&2
  exit 2
fi

program=build/debug/docs/examples/inspector_clip
if [[ ! -x $program ]]; then
  echo "inspector-clip: $program is missing; build it first" >&2
  exit 1
fi
ffmpeg=(ffmpeg)
if ! command -v ffmpeg >/dev/null; then
  ffmpeg=(nix shell nixpkgs#ffmpeg -c ffmpeg)
fi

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
  echo "inspector-clip: the clip failed (see above, and $out/log.txt)" >&2
  exit 1
fi
wait "$encoder"

"${ffmpeg[@]}" -y -loglevel error -i "$work/frames.mkv" \
  -c:v libx264 -preset slow -crf 18 -pix_fmt yuv420p -movflags +faststart "$out/inspector.mp4" &
film=$!
"${ffmpeg[@]}" -y -loglevel error -i "$work/frames.mkv" \
  -vf fps=15,scale=1280:-2:flags=lanczos -c:v libwebp_anim -quality 70 -compression_level 4 -loop 0 "$out/inspector.webp"
wait "$film"
ls -l "$out/inspector.webp" "$out/inspector.mp4"
