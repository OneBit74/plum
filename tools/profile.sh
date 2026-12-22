#!/usr/bin/env bash
# SPDX-License-Identifier: MPL-2.0
# Builds a release build with Tracy, starts a program and the Tracy profiler connected to it.
#
#   tools/profile.sh [sandbox|bench] [--memory] [--no-build] [-- program arguments]
#
#   sandbox     the sandbox (default)
#   bench       ui_bench (arguments: [rows] [frames] [static], e.g. -- 200 2000)
#   --memory    also report every new/delete to Tracy (PLUM_PROFILE_MEMORY; timings
#               are distorted in such a build); built in its own directory
#   --no-build  use the existing build
#
# Closing the profiler stops the program; when the program ends first, the profiler stays
# open with what it recorded. Builds go to build/profile (build/profile-memory with
# --memory), next to the usual presets, so switching does not reconfigure them.
set -euo pipefail

program=sandbox
memory=0
build=1
program_args=()
while [[ $# -gt 0 ]]; do
  case "$1" in
    sandbox|bench) program="$1" ;;
    --memory) memory=1 ;;
    --no-build) build=0 ;;
    --) shift; program_args=("$@"); break ;;
    *) echo "usage: $0 [sandbox|bench] [--memory] [--no-build] [-- program arguments]" >&2; exit 2 ;;
  esac
  shift
done

cd "$(dirname "$0")/.."
dir=build/profile
[[ "$memory" == 1 ]] && dir=build/profile-memory
case "$program" in
  sandbox) target=sandbox; binary="$dir/sandbox/sandbox" ;;
  bench) target=ui_bench; binary="$dir/bench/ui_bench" ;;
esac

if [[ "$build" == 1 ]]; then
  memory_flag=OFF
  [[ "$memory" == 1 ]] && memory_flag=ON
  # Tests are not needed for profiling; the release preset otherwise.
  nix develop --command bash -c "
    set -euo pipefail
    cmake --preset release -B '$dir' -DPLUM_ENABLE_PROFILING=ON -DPLUM_PROFILE_MEMORY=$memory_flag \
      -DPLUM_BUILD_TESTS=OFF >/dev/null
    # PlumDependencies.cmake turns profiling off (with a warning) when Tracy is missing.
    if ! grep -q 'PLUM_ENABLE_PROFILING:BOOL=ON' '$dir/CMakeCache.txt'; then
      echo 'Tracy was not found: profiling is off in this build' >&2
      exit 1
    fi
    cmake --build '$dir' --target $target"
fi
if [[ ! -x "$binary" ]]; then
  echo "$binary is missing; run without --no-build" >&2
  exit 1
fi

# The program first, so the profiler finds it when it starts; Tracy's client listens on
# port 8086 and buffers everything from the start until the profiler connects.
"$binary" "${program_args[@]+"${program_args[@]}"}" &
pid=$!
trap 'kill "$pid" 2>/dev/null || true' EXIT
echo "Started $binary (pid $pid); opening Tracy"
# Tracy 0.13's GLFW backend scales by the display's content scale although macOS already
# draws Retina windows at twice the pixels, so its UI comes out twice as large there.
# TRACY_DPI_SCALE overrides the factor; set it yourself to choose another one.
if [[ "$(uname)" == Darwin ]]; then
  export TRACY_DPI_SCALE="${TRACY_DPI_SCALE:-1}"
fi
nix develop --command tracy -a 127.0.0.1
