#!/usr/bin/env bash
# SPDX-License-Identifier: MPL-2.0
# Linux: whether an assistive program can read and use a PLUM window, over AT-SPI with a bus of
# the test's own; and whether a program runs as usual where there is no session bus.
#
#   tools/atspi-test.sh <build directory>    (needs an X display)
#
# From the environment (tools/check-lane.sh, lane linux):
#   ATSPI          at-spi2-core
#   ATSPI_PYTHON   python3, with PyGObject in ATSPI_PYTHONPATH and what describes the
#                  libraries to it in ATSPI_TYPELIBS
#   ATSPI_DBUS     the directory with dbus-run-session, dbus-daemon and dbus-send
set -euo pipefail
export PATH="$ATSPI_DBUS:$PATH"
program="$1/tests/accessibility_unix_program"
here="$(cd "$(dirname "$0")/.." && pwd)"
work="$1/atspi-test"
rm -rf "$work"
mkdir -p "$work/data" "$work/runtime"
chmod 700 "$work/runtime"

echo "--- without a session bus"
env -u DBUS_SESSION_BUS_ADDRESS XDG_RUNTIME_DIR="$work/no-such-directory" "$program" --alone

echo "--- with a reader"
# The bus starts at-spi-bus-launcher when somebody asks for org.a11y.Bus; that starts the
# accessibility bus, and this the registry. nixpkgs' dbus looks for its configuration in /etc.
cat >"$work/session.conf" <<EOF
<!DOCTYPE busconfig PUBLIC "-//freedesktop//DTD D-Bus Bus Configuration 1.0//EN"
 "http://www.freedesktop.org/standards/dbus/1.0/busconfig.dtd">
<busconfig>
  <type>session</type>
  <listen>unix:tmpdir=/tmp</listen>
  <auth>EXTERNAL</auth>
  <servicedir>$ATSPI/share/dbus-1/services</servicedir>
  <policy context="default">
    <allow send_destination="*" eavesdrop="true"/>
    <allow eavesdrop="true"/>
    <allow own="*"/>
  </policy>
</busconfig>
EOF
export PROGRAM="$program" CLIENT="$here/tests/gpu/accessibility_unix_client.py" LOG="$work/program.log"
export BUS_LOG="$work/buses.log"
# Settings in memory: the launcher keeps IsEnabled there, and must not ask for dconf.
export GSETTINGS_BACKEND=memory XDG_RUNTIME_DIR="$work/runtime" XDG_DATA_HOME="$work/data"
# shellcheck disable=SC2016 # expanded inside
timeout 180 dbus-run-session --config-file="$work/session.conf" -- bash -euo pipefail -c '
  "$PROGRAM" >"$LOG" 2>&1 &
  program=$!
  failed() {
    echo "--- the program said"
    cat "$LOG"
    echo "--- on the session bus"
    dbus-send --session --print-reply --dest=org.freedesktop.DBus / org.freedesktop.DBus.ListNames || true
    dbus-send --session --print-reply --dest=org.a11y.Bus /org/a11y/bus org.freedesktop.DBus.Properties.GetAll \
      string:org.a11y.Status || true
    dbus-send --session --print-reply --dest=org.a11y.Bus /org/a11y/bus org.a11y.Bus.GetAddress || true
    kill "$program" 2>/dev/null || true
    exit 1
  }
  for _ in {1..100}; do grep -q "window at" "$LOG" && break; sleep 0.1; done
  read -r x y < <(sed -n "s/^program: window at //p" "$LOG") || failed
  PYTHONPATH="$ATSPI_PYTHONPATH" GI_TYPELIB_PATH="$ATSPI_TYPELIBS" "$ATSPI_PYTHON" "$CLIENT" "$x" "$y" || failed
  status=0
  wait "$program" || status=$?
  if [[ $status != 0 ]]; then
    echo "atspi-test: the program ended with $status after Quit" >&2
    failed
  fi
  grep -q "the reader is gone" "$LOG" || { echo "atspi-test: the program never noticed the reader leaving" >&2; failed; }
  grep -q "the text scrolled" "$LOG" || { echo "atspi-test: the last line did not come into view" >&2; failed; }
  cat "$LOG"' 2>"$BUS_LOG" || {
  status=$?
  [[ $status != 124 ]] || { echo "atspi-test: not done after 180 s; the program said"; cat "$LOG"; }
  echo "--- errors of the buses and the client"
  cat "$BUS_LOG"
  exit 1
}
