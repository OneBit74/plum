#!/usr/bin/env bash
# SPDX-License-Identifier: MPL-2.0
# Which files a lane of tools/check.sh depends on: a commit that changes others only needs no
# new run of it.
#
#   tools/lane-files.sh <lane> <commit>   # what decides about the lane, as `git ls-tree` has it
#   tools/lane-files.sh --used <lane>     # after the lane, in its dev shell: fails when its
#                                         # build read a file that does not count for it
#
# A file counts for every lane unless the table below says otherwise. Every file counts for
# `mac` (30 seconds), which has the tests that look through all of the sources.
set -euo pipefail

# <pattern> <lanes besides mac>; the first that fits. Files of one system that others compile
# too (file_dialog_linux.cpp, xim_preedit.hpp: unit tests everywhere) do not belong here.
# CMake's own files and scripts used in several lanes neither.
rules='
^tests/xim/xim_server\.cpp$                                linux
^tests/(xim|wayland)/                                      linux portable
^tests/gpu/window_pixels_(x11|wayland)\.                   linux portable
^tests/gpu/x11_drop\.                                      linux portable
^tests/gpu/accessibility_unix_client\.py$                  linux
^tools/(xim-test|wayland-test|atspi-test|check-linux-vm)\.sh$  linux
^tools/linux-vm\.sh$                                       linux portable
^tools/linux-portable-test\.sh$                            portable
^cmake/toolchains/linux-portable\.cmake$                   portable
^plum/platform/src/text_input_x11\.cpp$                    linux portable
^plum/accessibility/src/accessibility_unix\.cpp$           linux portable
^plum/.*/src/([a-z_]+_win32|win32_[a-z_]+)\.cpp$           windows
^tests/(gpu/accessibility_win32_test|program/windows_program(_test)?)\.cpp$  windows
^cmake/toolchains/macos-sdk\.cmake$                        -
^tools/macos-sdk-test\.sh$                                 -
^cmake/toolchains/windows-(x86_64|llvm-mingw)\.cmake$      windows
^cmake/toolchains/windows-arm64\.cmake$                    -
^tools/(windows-arm64|new-project-check|release-branch)\.sh$  -
^plum/.*/src/([a-z_]+_web|web_files)\.(cpp|js)$            web
^tests/web/                                                web
^(sandbox|tutorial|examples)/web/                          web
^tools/web-[a-z-]+\.(sh|mjs)$                              web
^tests/gpu/accessibility_macos_test\.cpp$                  tidy
^plum/.*/src/[a-z_]+_cocoa\.cpp$                           tidy asan tsan
^tests/check_[a-z0-9_]+\.cmake$                            linux asan tsan windows portable
^tools/(check|lane-files)\.sh$                              -
^tools/tidy\.py$                                            tidy
^tools/starter-test\.sh$                                    template
^\.(githooks|github)/                                      -
'

counting() {  # <lane>: of `git ls-tree` lines (or paths alone), those that count
  rules="$rules" awk -F'\t' -v lane="$1" '
    BEGIN {
      n = split(ENVIRON["rules"], lines, "\n")
      for (i = 1; i <= n; ++i) {
        if (lines[i] == "") continue
        count = split(lines[i], words, " +")
        pattern[++m] = words[1]
        lanes[m] = " mac "
        for (w = 2; w <= count; ++w) lanes[m] = lanes[m] words[w] " "
      }
    }
    {
      path = $NF
      # The guide counts (a test compares it with the examples) and so do the lessons (compiled
      # into the tutorial), other Markdown does not.
      lesson = path ~ /^tutorial\/lessons\/.*\.md$/
      if (path ~ /\.md$/ && path != "docs/GUIDE.md" && !lesson) next
      # Of the script with all lanes, the own part (added by the caller).
      if (path == "tools/check-lane.sh") next
      # The template lane looks at packaging, clang-tidy at no scripts (shaders end in .sh too).
      if (lane == "template" && path !~ /^(template|nix|cmake)\/|^(flake\.nix|flake\.lock|CMakeLists\.txt|tools\/starter-test\.sh)$/) next
      if (lane == "tidy" && !lesson && path ~ /\.(md|py|js|mjs|sh)$/ && path !~ /^tools\/tidy|^plum\/.*\/shaders\//) next
      for (i = 1; i <= m; ++i) {
        if (path ~ pattern[i]) {
          if (index(lanes[i], " " lane " ")) print
          next
        }
      }
      print
    }'
}

if [[ "$1" == --used ]]; then
  cd "$(dirname "$0")/.."
  while read -r pattern _; do
    [[ -z "$pattern" ]] || [[ -n "$(git ls-files | grep -E "$pattern")" ]] || {
      echo "lane-files: no file fits $pattern any more; correct the table in tools/lane-files.sh" >&2
      exit 1
    }
  done <<<"$rules"
  case "$2" in
    mac|tidy|linux) build=build/debug ;;
    portable) build=build/linux-portable ;;
    template) exit 0 ;;  # builds elsewhere, by nix
    *) build="build/$2" ;;
  esac
  # What the compiler read (ninja's record of it), and what it was given.
  used="$({
    ninja -C "$build" -t deps | sed -n 's/^    //p'
    sed -n 's/^ *"file": "\(.*\)",*$/\1/p' "$build/compile_commands.json"
  } | awk -v root="$PWD/" 'index($0, root) == 1 { print substr($0, length(root) + 1) }' | sort -u)"
  tracked="$(git ls-files | grep -Fx -f <(echo "$used"))"
  if wrong="$(comm -23 <(echo "$tracked" | sort) <(echo "$tracked" | counting "$2" | sort))" && [[ -n "$wrong" ]]; then
    echo "lane-files: the lane $2 builds files that do not count for it; correct the table in tools/lane-files.sh:" >&2
    echo "$wrong" >&2
    exit 1
  fi
  echo "lane-files: $(echo "$tracked" | wc -l | tr -d ' ') files built, all count for $2"
  exit 0
fi

files="$(git ls-tree -r "$2" | counting "$1")"
[[ -n "$files" ]] || { echo "lane-files: no files count for $1" >&2; exit 1; }
echo "$files"
# tools/check-lane.sh: what is outside of the lanes, and this one's part.
git show "$2:tools/check-lane.sh" | awk -v lane="$1" '
  /^  [a-z-]+\)$/ { name = $1; sub(/\)/, "", name); inside = 1 }
  !inside || name == lane
  /^    ;;$/ { inside = 0 }'
