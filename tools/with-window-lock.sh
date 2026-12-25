#!/usr/bin/env bash
# SPDX-License-Identifier: MPL-2.0
# Runs a command that opens windows (GPU tests, guide_images) while no other checkout of this
# repository does: on macOS, glfwInit sometimes hangs when two processes start together, and
# ctest's RESOURCE_LOCK only covers one ctest run. The lock is in the main checkout's build/.
#
#   tools/with-window-lock.sh ctest --preset debug -L gpu
set -euo pipefail
[[ $# -gt 0 ]] || { sed -n '3,7s/^# \{0,1\}//p' "$0" >&2; exit 2; }
if ! command -v /usr/bin/lockf >/dev/null; then
  exec "$@"  # Linux: the VM and hosted runners have one checkout
fi
# Git answers relative to where it runs, except in a worktree.
common="$(cd "$(dirname "$0")" && cd "$(git rev-parse --git-common-dir)" && pwd)"
mkdir -p "$(dirname "$common")/build"
exec /usr/bin/lockf -k "$(dirname "$common")/build/window.lock" "$@"
