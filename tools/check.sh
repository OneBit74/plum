#!/usr/bin/env bash
# SPDX-License-Identifier: MPL-2.0
# Checks a commit on this Mac, without hosted CI: builds and tests it in every lane
# (tools/check-lane.sh) and records what passed. The pre-push hook asks for these records.
#
#   tools/check.sh                    # every lane HEAD still needs
#   tools/check.sh mac linux          # only these lanes
#   tools/check.sh --force [lane...]  # also lanes that passed already
#   tools/check.sh --status [commit]  # what has passed (exit status 1: something is missing)
#   tools/check.sh --commit <commit> [lane...]
#   tools/check.sh --install-hook     # git push to main asks for a passed check, git commit
#                                     # checks format and scripts
#
# It checks the commit, not the working copy: a worktree of its own (build/check/tree in the
# main checkout, shared by all worktrees) is moved to it, so unfinished edits do not count
# and builds are incremental. Records are kept per content, not per commit: a new commit
# message or a change to notes needs no new check.
set -euo pipefail
cd "$(git -C "$(dirname "$0")" rev-parse --show-toplevel)"

# One at a time, in this order: the fastest answers first, and memory for one build.
lanes="mac tidy linux web windows portable asan template"
common="$(cd "$(git rev-parse --git-common-dir)" && pwd)"
home="$(dirname "$common")/build/check"
records="$common/plum-check"

# What a lane's result depends on. The guide counts (a test compares it with the examples),
# other Markdown does not. The template lane only looks at packaging.
lane_key() {  # <lane> <commit>
  if [[ "$1" == template ]]; then
    git ls-tree -r "$2" -- template flake.nix flake.lock nix cmake CMakeLists.txt tools/starter-test.sh
  else
    git ls-tree -r "$2" | awk -F'\t' '$2 !~ /\.md$/ || $2 == "docs/GUIDE.md"'
  fi | git hash-object --stdin
}
record() { echo "$records/$(lane_key "$1" "$2")/$1"; }

status() {  # <commit>
  local missing=0 lane file
  echo "$(git log -1 --format='%h %s' "$1")"
  for lane in $lanes; do
    file="$(record "$lane" "$1")"
    if [[ -f "$file" ]]; then
      echo "  passed   $lane ($(cat "$file"))"
    else
      echo "  missing  $lane"
      missing=1
    fi
  done
  return $missing
}

commit=HEAD
force=0
wanted=""
while [[ $# -gt 0 ]]; do
  case "$1" in
    --status) status "$(git rev-parse --verify "${2:-HEAD}^{commit}")"; exit ;;
    --install-hook)
      # The pre-commit hook's programs, for commits outside the dev shell too.
      mkdir -p "$(dirname "$common")/.nix-profiles"
      nix build .#hook-tools --out-link "$(dirname "$common")/.nix-profiles/hook-tools"
      git config core.hooksPath .githooks
      echo "git push to main now asks for a passed tools/check.sh (git push --no-verify skips it),"
      echo "git commit checks what is staged (git commit --no-verify skips it)"
      exit ;;
    --commit) commit="${2:?--commit needs a commit}"; shift ;;
    --force) force=1 ;;
    mac|tidy|linux|web|windows|portable|asan|template) wanted="$wanted $1" ;;
    *) sed -n '2,18s/^# \{0,1\}//p' "$0" >&2; exit 2 ;;
  esac
  shift
done
commit="$(git rev-parse --verify "$commit^{commit}")"
if [[ "$commit" == "$(git rev-parse HEAD)" && -n "$(git status --porcelain --untracked-files=no)" ]]; then
  echo "check: note: uncommitted changes here are not part of the check" >&2
fi

mkdir -p "$home/logs" "$records"
lock="$home/lock"
until mkdir "$lock" 2>/dev/null; do
  owner="$(cat "$lock/pid" 2>/dev/null || true)"
  if [[ -n "$owner" ]] && ! kill -0 "$owner" 2>/dev/null; then
    rm -rf "$lock"  # its check was killed
    continue
  fi
  [[ -n "${waiting:-}" ]] || echo "check: waiting for another check (process ${owner:-unknown})"
  waiting=1
  sleep 5
done
echo $$ >"$lock/pid"
# A lane runs in a process group of its own (set -m), so that stopping the check stops all of
# it before the next check may use the tree.
running=""
stop() {
  [[ -z "$running" ]] || { kill -TERM -- "-$running" 2>/dev/null; wait "$running" 2>/dev/null; } || true
  rm -rf "$lock"
}
trap stop EXIT
trap 'exit 130' INT TERM HUP
set -m

tree="$home/tree"
if [[ ! -e "$tree/.git" ]]; then
  git worktree prune
  git worktree add --quiet --detach "$tree" "$commit"
fi
# Only the check's own worktree: whatever is changed in there is left over from a build.
git -C "$tree" checkout --quiet --detach --force "$commit"

echo "check: $(git log -1 --format='%h %s' "$commit")"
for lane in ${wanted:-$lanes}; do
  file="$(record "$lane" "$commit")"
  if [[ -f "$file" && "$force" == 0 ]]; then
    echo "  passed   $lane (before: $(cat "$file"))"
    continue
  fi
  log="$home/logs/$lane.log"
  begin=$SECONDS
  PLUM_CHECK_PROFILES="$home/profiles" "$tree/tools/check-lane.sh" "$lane" >"$log" 2>&1 </dev/null &
  running=$!
  passed=0
  wait "$running" || passed=$?
  running=""
  if [[ "$passed" == 0 ]]; then
    note="$(sed -n 's/^check: note: //p' "$log" | tail -n 1)"
    mkdir -p "$(dirname "$file")"
    echo "$(date '+%Y-%m-%d %H:%M'), $((SECONDS - begin)) s${note:+, $note}" >"$file"
    echo "  passed   $lane ($(cat "$file"))"
  else
    rm -f "$file"
    echo "  FAILED   $lane after $((SECONDS - begin)) s; the end of $log:" >&2
    tail -n 40 "$log" >&2
    exit 1
  fi
done
