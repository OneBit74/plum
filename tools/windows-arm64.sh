#!/usr/bin/env bash
# SPDX-License-Identifier: MPL-2.0
# The Windows ARM64 build (.github/workflows/release.yml). It is no lane of tools/check.sh: Wine on
# the Mac and on hosted Linux machines runs x86_64 programs only, so the tests need another machine.
#
#   tools/windows-arm64.sh build            # builds, checks the programs, packs them and the tests
#   tools/windows-arm64.sh test <archive>   # on Windows on ARM, in Git Bash: runs the packed tests
#
# PLUM_WINDOWS_PRESET (default windows-arm64), PLUM_WINE: to try this script itself with the x86_64
# build and Wine.
set -euo pipefail
cd "$(dirname "$0")/.."

preset="${PLUM_WINDOWS_PRESET:-windows-arm64}"
build="build/$preset"
usage() { sed -n '6,7s/^# *//p' "$0" >&2; exit 2; }

case "${1:-}" in
  build)
    mkdir -p .nix-profiles
    # shellcheck disable=SC2016  # expanded by the shell inside
    nix develop ".#$preset" --profile ".nix-profiles/$preset" --command bash -euo pipefail -c '
      cmake --preset "$1"
      cmake --build --preset "$1"
      tools/windows-arm64.sh check-programs
      cpack --preset "$1"' build "$preset"
    # The tests as they lie in the build: Windows programs look for assets beside themselves. Paths
    # in the source tree are compiled in too; `test` needs to know where that was.
    pwd >"$build/tests/source-directory"
    files=("$build/tests/source-directory")
    while IFS= read -r file; do files+=("$file"); done \
      < <(find "$build/tests" -maxdepth 1 \( -name '*.exe' -o -name assets -o -name templates \))
    tar -czf "$build/plum-tests.tar.gz" "${files[@]}"
    ;;

  check-programs)  # inside the dev shell
    # Every program is for the right processor and needs only DLLs that every Windows 10
    # has. A new one here: look whether it is Windows' own, then add it.
    processor=IMAGE_FILE_MACHINE_ARM64
    if [[ "$preset" == windows ]]; then processor=IMAGE_FILE_MACHINE_AMD64; fi
    count=0
    while IFS= read -r program; do
      headers="$("$PLUM_LLVM_MINGW/bin/llvm-readobj" --file-headers --coff-imports "$program")"
      grep -qF "Machine: $processor " <<<"$headers" || { echo "windows: $program is not for $processor" >&2; exit 1; }
      dlls="$(sed -n '/^Import {/,/^}/s/^  Name: //p' <<<"$headers" | tr '[:upper:]' '[:lower:]' | sort -u)"
      [[ -n "$dlls" ]] || { echo "windows: $program imports nothing?" >&2; exit 1; }
      if others="$(grep -vxE 'api-ms-win-(crt|core)-[a-z0-9-]+\.dll|(kernel32|ntdll|user32|gdi32|shell32|imm32|combase|ole32|oleaut32|uiautomationcore|dbghelp|ws2_32|wsock32)\.dll' <<<"$dlls")"; then
        echo "windows: $program needs DLLs that may be missing on a PC: ${others//$'\n'/ }" >&2
        exit 1
      fi
      count=$((count + 1))
    done < <(find "$build" -name '*.exe' -not -path '*/CMakeFiles/*' -not -path '*/cross-dependencies/*' -not -path '*/tests/package/*')
    [[ $count -gt 0 ]] || { echo "windows: no programs in $build" >&2; exit 1; }
    echo "windows: $count programs, all $processor, all with Windows' own DLLs only"
    ;;

  test)
    archive="${2:?usage: tools/windows-arm64.sh test <archive>}"
    tar -xzf "$archive"
    source="$(cat "$build/tests/source-directory")"
    # The tests read the repository's files under the path it had where they were built, which on
    # Windows is one on the current drive: a link there leads here. (In Wine it is that directory.)
    if [[ -z "${PLUM_WINE:-}" ]]; then
      root="$(pwd -W)"  # D:/a/plum/plum
      link="${root%%/*}$source"
      mkdir -p "$(dirname "$link")"
      MSYS2_ARG_CONV_EXCL='*' cmd /c mklink /J "${link//\//\\}" "${root//\//\\}"
    fi
    cd "$build/tests"
    failed=()
    export PLUM_VERIFY_LAYOUT=1
    for program in plum_tests widget_template_test windows_program_test ui_{core,widgets,templates,all,split}_program; do
      echo "--- $program"
      ${PLUM_WINE:+"$PLUM_WINE"} "./$program.exe" || failed+=("$program ($?)")
    done
    if [[ ${#failed[@]} -gt 0 ]]; then
      echo "windows: failed: ${failed[*]}" >&2
      exit 1
    fi
    echo "windows: all test programs passed"
    ;;

  *)
    usage
    ;;
esac
