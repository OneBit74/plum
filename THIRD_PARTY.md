# Third-party software

PLUM's own licence is described in [README.md](README.md#license). This file lists what PLUM
uses from others and whose notices a program built with PLUM has to carry. The licence texts
are in [`licenses/`](licenses); `cmake --install` puts them in `share/doc/plum`.

A program gets only what is linked into it: a build without Tracy or AccessKit does not need
their notices.

## Linked libraries

| Library | Licence used | Text | Where |
|---|---|---|---|
| bgfx, bx, bimg | BSD-2-Clause | `bgfx-bx-bimg.txt` | everywhere |
| flecs (with `nix/flecs-type-name-buffer.patch`) | MIT | `flecs.txt` | everywhere |
| Fruit (with `nix/fruit-holder-move.patch`) | Apache-2.0 | `Apache-2.0.txt` | everywhere |
| glm | MIT | `glm.txt` | everywhere |
| FreeType | FreeType License (its other choice is the GPL) | `freetype-FTL.txt` | everywhere |
| HarfBuzz | Old MIT | `harfbuzz.txt` | everywhere |
| libunibreak | Zlib | `libunibreak.txt` | everywhere |
| GLFW (Linux: with `nix/glfw-x11-wait-timeout.patch`) | Zlib | `glfw.txt` | desktop; the web uses Emscripten's port |
| AccessKit (accesskit-c) | MIT (or Apache-2.0), parts BSD-3-Clause from Chromium | `accesskit-MIT.txt`, `accesskit-chromium.txt`, `accesskit-AUTHORS.txt` | builds with `PLUM_ACCESSKIT` |
| Tracy | BSD-3-Clause | `tracy.txt` | builds with `PLUM_ENABLE_PROFILING` |

FreeType's licence asks for a credit in the program's documentation:

> Portions of this software are copyright © 2026 The FreeType Project
> (https://freetype.org). All rights reserved.

## Inside bimg

bimg, which bgfx uses for images, compiles these in:

| Library | Licence used | Text |
|---|---|---|
| astc-encoder | Apache-2.0 | `Apache-2.0.txt` |
| dav1d | BSD-2-Clause | `dav1d.txt` |
| libavif | BSD-2-Clause | `libavif.txt` |
| lodepng | Zlib | `lodepng.txt` |
| miniz | MIT | `miniz.txt` |
| simple-svg | BSD-2-Clause | `simple-svg.txt` |
| simplewebp | BSD-3-Clause | `simplewebp.txt` |
| stb_image | MIT (or public domain) | `stb.txt` |
| tinyexr | BSD-3-Clause | `tinyexr.txt` |

## Code and fonts in this repository

| What | Licence | Text |
|---|---|---|
| Slug shader code, ported in `plum/render/shaders/fs_text.sc` and `tests/slug_reference.hpp`. Slug shader code Copyright 2017 by Eric Lengyel. | MIT | `Slug-LICENSE-MIT.txt` |
| Inter (`assets/fonts`, `template/assets/fonts`) | OFL-1.1 | `assets/fonts/LICENSE.txt` |
| Noto Sans Hebrew, Arabic and CJK, cut down (`assets/fonts`) | OFL-1.1 | `assets/fonts/LICENSE-Noto.txt` |

## Not listed

- The Rust crates compiled into accesskit-c, the libraries Tracy bundles, and the API headers
  bgfx bundles (Khronos and others) have notices of their own, which were not collected here.
- System libraries, compiler runtimes, and tools that only run during the build or the tests
  (shaderc, GoogleTest).

When a dependency is added, removed or updated in `flake.nix`, update this file and `licenses/`.
