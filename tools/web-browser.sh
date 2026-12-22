# SPDX-License-Identifier: MPL-2.0
# shellcheck shell=bash disable=SC2034 # the scripts that source it use the variables
# Sourced by the browser tests: sets `chromium` (the browser's path) and `browser_mode`
# (how to start it without a visible window).
#
# CHROMIUM overrides the browser. nixpkgs has no Chromium for macOS; its Google Chrome works
# there (unfree, taken from the Nix store only, not installed).
if [[ -n "${CHROMIUM:-}" ]]; then
  chromium="$CHROMIUM"
elif [[ "$(uname)" == Darwin ]]; then
  chromium="$(NIXPKGS_ALLOW_UNFREE=1 nix build --impure --no-link --print-out-paths \
    --inputs-from . nixpkgs#google-chrome)/bin/google-chrome"
else
  chromium="$(nix build --no-link --print-out-paths --inputs-from . nixpkgs#chromium)/bin/chromium"
fi
# Headless Chrome on macOS gets no display link (CVDisplayLinkCreateWithCGDisplay fails), so
# requestAnimationFrame stops soon after the first input; a window gets one
# (web-interaction-test.mjs moves it off the screen).
# Without vsync its frames go on too while the display sleeps or the screen is locked.
if [[ "$(uname)" == Darwin ]]; then
  browser_mode=(--no-first-run --no-default-browser-check
    --disable-gpu-vsync --disable-frame-rate-limit --disable-background-timer-throttling
    --disable-renderer-backgrounding --disable-backgrounding-occluded-windows)
else
  browser_mode=(--headless=new)
fi
