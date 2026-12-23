# SPDX-License-Identifier: MPL-2.0
# shellcheck shell=bash
# Sourced by the scripts that need Linux (check-linux-vm.sh, linux-portable-test.sh): starts
# the podman machine "plum-linux" on a Mac and defines `linux_podman`. A machine started here
# is stopped again when the script ends, which gives its memory back; one that was running
# already is left alone. Remove everything with `podman machine rm plum-linux`.
machine=plum-linux
command -v podman >/dev/null || { echo "$(basename "$0" .sh): needs podman (brew install podman)" >&2; exit 1; }
if [[ "$(uname)" == Linux ]]; then
  linux_podman() { podman "$@"; }
else
  linux_podman() { podman --connection "$machine" "$@"; }
  if ! podman machine inspect "$machine" >/dev/null 2>&1; then
    podman machine init --cpus 4 --memory 6144 --disk-size 40 "$machine"
  fi
  if [[ "$(podman machine inspect --format '{{.State}}' "$machine")" != running ]]; then
    podman machine start "$machine"
    # Trimmed first: what was deleted in it goes on taking space on this disk otherwise.
    trap 'podman machine ssh "$machine" sudo fstrim -a >/dev/null 2>&1 || true
      podman machine stop "$machine" >/dev/null || true' EXIT
  fi
fi
