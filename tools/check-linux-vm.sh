#!/usr/bin/env bash
# SPDX-License-Identifier: MPL-2.0
# Runs the `linux` lane (GCC 16, no GPU) of the commit checked out here in a Linux VM on
# the Mac: a podman machine of its own, "plum-linux", and a nix container in it. The Nix
# store, the sources and the build stay in volumes, so later runs only build what changed.
#
#   tools/check-linux-vm.sh                 # the lane
#   tools/check-linux-vm.sh <command...>    # a command in the container, in the sources
#
# Remove everything again with `podman machine rm plum-linux`.
set -euo pipefail
cd "$(dirname "$0")/.."

machine=plum-linux
image=docker.io/nixos/nix@sha256:c6d705b3a31501522d4492c4c136d785618a593ea0f30a6be1cbf3e5d8e0fc90  # 2.36.1
commit="$(git rev-parse HEAD)"
repository="$(cd "$(git rev-parse --git-common-dir)" && pwd)"

command -v podman >/dev/null || { echo "check-linux-vm: needs podman (brew install podman)" >&2; exit 1; }
if ! podman machine inspect "$machine" >/dev/null 2>&1; then
  podman machine init --cpus 4 --memory 6144 --disk-size 40 "$machine"
fi
started=0
if [[ "$(podman machine inspect --format '{{.State}}' "$machine")" != running ]]; then
  podman machine start "$machine"
  started=1
fi
# Gives the memory back, but leaves a machine alone that was running already.
cleanup() { [[ "$started" == 0 ]] || podman machine stop "$machine" >/dev/null || true; }
trap cleanup EXIT

[[ $# -gt 0 ]] || set -- tools/check-lane.sh linux
podman --connection "$machine" run --rm --init \
  -v "$repository:/repository:ro" -v plum-nix:/nix -v plum-work:/work \
  -e COMMIT="$commit" -e PLUM_CHECK_PROFILES=/work/profiles \
  -e NIX_CONFIG="experimental-features = nix-command flakes" \
  "$image" bash -euo pipefail -c '
    git config --global --add safe.directory "*"
    [[ -d /work/source/.git ]] || git init -q /work/source
    cd /work/source
    git fetch -q --no-tags /repository "$COMMIT"
    git checkout -q --detach --force "$COMMIT"
    exec "$@"' linux "$@"
