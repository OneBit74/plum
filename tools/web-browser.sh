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

# What draws WebGL: `gl_flags`. In software (SwiftShader), the same on every machine; with
# PLUM_WEB_GPU=1 on this machine's GPU (Metal on a Mac), and then the tests fail when the
# browser draws in software all the same.
if [[ "${PLUM_WEB_GPU:-0}" == 1 ]]; then
  if [[ "$(uname)" == Darwin ]]; then
    gl_flags=(--use-angle=metal --ignore-gpu-blocklist)
  else
    gl_flags=(--use-angle=default --ignore-gpu-blocklist)
  fi
else
  gl_flags=(--use-angle=swiftshader --enable-unsafe-swiftshader --ignore-gpu-blocklist)
fi

# Prints what a headless browser with these flags draws WebGL2 with, "none" without WebGL2.
webgl_renderer() {
  local page profile
  page="$(base64 <<'HTML' | tr -d '\n'
<script>
const gl = document.createElement('canvas').getContext('webgl2');
const info = gl && gl.getExtension('WEBGL_debug_renderer_info');
document.write('webgl: ' + (gl ? gl.getParameter(info ? info.UNMASKED_RENDERER_WEBGL : gl.RENDERER) : 'none'));
</script>
HTML
)"
  profile="$(mktemp -d)"
  "$chromium" --headless=new --no-sandbox "${gl_flags[@]}" --user-data-dir="$profile" \
    --dump-dom "data:text/html;base64,$page" 2>/dev/null | sed -n 's/.*webgl: \([^<]*\).*/\1/p' | tail -n 1 || true
  rm -rf "$profile" 2>/dev/null || true
}

# Whether such a renderer is a GPU.
is_gpu() {
  [[ -n "$1" ]] && ! grep -qiE '^none$|swiftshader|llvmpipe|softpipe|software|basic render' <<<"$1"
}
