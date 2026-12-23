#!/usr/bin/env bash
# SPDX-License-Identifier: MPL-2.0
# Writes the licence notices again (licenses/, the tables of THIRD_PARTY.md) from the sources
# flake.lock pins, for all platforms. What to take from where is in licenses/index.json.
#
#   tools/notices.sh          after a dependency was added, removed or updated (needs the network)
#   tools/notices.sh tables   after a change in licenses/index.json that needs no new text
#
# Read the difference (git diff licenses THIRD_PARTY.md) before committing it: a new licence or
# copyright is a person's to judge. The test notices_current fails while this is due.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
case "${1:-all}" in
  tables)
    python3 -I "$root/tools/notices/notices.py" "$root" tables
    ;;
  all)
    work="$root/build/notices"
    mkdir -p "$work"
    nix build --impure --out-link "$work/sources" --expr \
      "import $root/tools/notices/sources.nix { flake = builtins.getFlake \"git+file://$root\"; }"
    "$work/sources/python/bin/python3" -I "$root/tools/notices/notices.py" "$root" all "$work/sources" "$work/cache"
    ;;
  *)
    sed -n '3,11s/^# \{0,1\}//p' "${BASH_SOURCE[0]}" >&2
    exit 2
    ;;
esac
