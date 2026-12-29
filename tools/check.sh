#!/usr/bin/env bash
# SPDX-License-Identifier: MPL-2.0
# Checks a commit on this Mac, without hosted CI: builds and tests it in every lane
# (tools/check-lane.sh) and records what passed. The pre-push hook asks for these records.
#
#   tools/check.sh                    # every lane HEAD still needs
#   tools/check.sh mac linux          # only these lanes
#   tools/check.sh --force [lane...]  # also lanes that passed already
#   tools/check.sh --keep-going       # the long lanes too when tidy or mac fails
#   tools/check.sh --status [commit]  # what has passed (exit status 1: something is missing)
#   tools/check.sh --commit <commit> [lane...]
#   tools/check.sh --install-hook     # git push to main asks for a passed check, git commit
#                                     # checks format and scripts
#
# It checks the commit, not the working copy: a worktree of its own (build/check/tree in the
# main checkout, shared by all worktrees) is moved to it, so unfinished edits do not count
# and builds are incremental. Records are kept per content, not per commit: a new commit
# message or a change to notes needs no new check, one to a file of one system only that
# system's lanes (tools/lane-files.sh). The long lanes start only when tidy and mac have passed:
# a fix to what those find mostly makes the long ones due again. Among the long lanes, and for
# lanes given by name, the others still run after a failure, so that one check finds all problems.
set -euo pipefail
cd "$(dirname "$0")/.."  # not from git, which takes this directory for the top in a hook (GIT_DIR)

# In this order: the fastest answers first, and tidy before mac, as it finds something more
# often (both use the same build). One at a time, as there is memory for one build and
# tests with windows or a browser need a quiet machine; the last two of these have neither and
# run side by side, each with half of the compilers.
lanes="tidy mac linux web windows asan tsan portable template"
together="portable template"
quick="tidy mac"  # first in `lanes`; the others wait for these
common="$(cd "$(git rev-parse --git-common-dir)" && pwd)"
home="$(dirname "$common")/build/check"
records="$common/plum-check"

# What a lane's result depends on: tools/lane-files.sh says which files.
lane_key() {  # <lane> <commit>
  local files
  files="$(tools/lane-files.sh "$1" "$2")" || return
  echo "$files" | git hash-object --stdin
}
record() {
  local key
  key="$(lane_key "$1" "$2")" || return
  echo "$records/$key/$1"
}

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
keep_going=0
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
    --keep-going) keep_going=1 ;;
    mac|tidy|linux|web|windows|portable|asan|tsan|template) wanted="$wanted $1" ;;
    *) sed -n '2,22s/^# \{0,1\}//p' "$0" >&2; exit 2 ;;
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
running=()
stop() {
  local group
  for group in ${running[@]+"${running[@]}"}; do
    kill -TERM -- "-$group" 2>/dev/null || true
    wait "$group" 2>/dev/null || true
  done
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
failed=""
due=""
for lane in ${wanted:-$lanes}; do
  file="$(record "$lane" "$commit")"
  if [[ -f "$file" && "$force" == 0 ]]; then
    echo "  passed   $lane (before: $(cat "$file"))"
  else
    due="$due $lane"
  fi
done

run() {  # <lane>...: side by side
  local lane file passed note i=0 begin=$SECONDS
  running=()
  for lane in "$@"; do
    PLUM_CHECK_PROFILES="$home/profiles" "$tree/tools/check-lane.sh" "$lane" >"$home/logs/$lane.log" 2>&1 </dev/null &
    running+=($!)
  done
  for lane in "$@"; do
    file="$(record "$lane" "$commit")"
    passed=0
    wait "${running[$i]}" || passed=$?
    i=$((i + 1))
    if [[ "$passed" == 0 ]]; then
      note="$(sed -n 's/^check: note: //p' "$home/logs/$lane.log" | tail -n 1)"
      mkdir -p "$(dirname "$file")"
      echo "$(date '+%Y-%m-%d %H:%M'), $((SECONDS - begin)) s${note:+, $note}" >"$file"
      echo "  passed   $lane ($(cat "$file"))"
    else
      rm -f "$file"
      echo "  FAILED   $lane after $((SECONDS - begin)) s; the end of $home/logs/$lane.log:" >&2
      tail -n 40 "$home/logs/$lane.log" >&2
      failed="$failed $lane"
    fi
  done
  running=()
}

pair=""
held=0
skipped=""
for lane in $due; do
  if [[ " $quick " == *" $lane "* ]]; then
    run "$lane"
    [[ -z "$failed" || -n "$wanted" || "$keep_going" == 1 ]] || held=1
  elif [[ "$held" == 1 ]]; then
    skipped="$skipped $lane"
  elif [[ " $together " == *" $lane "* ]]; then
    pair="$pair $lane"
  else
    run "$lane"
  fi
done
if [[ "$(wc -w <<<"$pair")" -gt 1 ]]; then
  half=$(($(getconf _NPROCESSORS_ONLN) / 2))
  export CMAKE_BUILD_PARALLEL_LEVEL=$half NIX_CONFIG="${NIX_CONFIG:+$NIX_CONFIG
}cores = $half"
fi
# shellcheck disable=SC2086 # several words
[[ -z "$pair" ]] || run $pair
if [[ -n "$failed" ]]; then
  echo "check: failed:$failed" >&2
  [[ -z "$skipped" ]] || echo "check: not started:$skipped (--keep-going runs them all the same)" >&2
  exit 1
fi
