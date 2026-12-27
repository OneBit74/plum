# Third-party software

PLUM's own licence is described in [README.md](README.md#license). This file lists what PLUM
uses from others and whose notices a program built with PLUM has to carry. The licence texts
are in [`licenses/`](licenses).

A program gets only what is linked into it: "Where" says on which platforms and in which builds
that is. PLUM's packages (`cmake --install`) and the programs `plum_package` packs carry a
shorter file of this name with only the lines of their platform and options, and those texts.

FreeType's licence asks for a credit in the program's documentation:

> Portions of this software are copyright © 2026 The FreeType Project
> (https://freetype.org). All rights reserved.

<!-- tables: tools/notices.sh writes them from licenses/index.json -->

## Libraries

| What | Licence used | Text | Where |
|---|---|---|---|
| bgfx (Linux: with `nix/bgfx-wayland-present.patch`), bx, bimg | BSD-2-Clause | `bgfx-bx-bimg.txt` | everywhere |
| flecs (with `nix/flecs-type-name-buffer.patch`) | MIT | `flecs.txt` | everywhere |
| Fruit, Copyright 2014 Google Inc. (with `nix/fruit-holder-move.patch`) | Apache-2.0 | `Apache-2.0.txt` | everywhere |
| glm | MIT | `glm.txt` | everywhere |
| FreeType | FreeType License (its other choice is the GPL) | `freetype-FTL.txt` | everywhere |
| HarfBuzz, with ucdn and fasthash in it | Old MIT, ISC, MIT | `harfbuzz.txt` | everywhere |
| libunibreak | Zlib | `libunibreak.txt` | everywhere |
| GLFW (Linux: with `nix/glfw-x11-wait-timeout.patch`, `nix/glfw-x11-preedit.patch`, `nix/glfw-wayland-owner.patch`, `nix/glfw-wayland-closed-window.patch` and `nix/glfw-wayland-suspended.patch`), with SDL's gamepad list in it | Zlib | `glfw.txt` | desktop |
| AccessKit (accesskit-c, with `nix/accesskit-size-of-set.patch`; Windows: also a change to the windows crate, `nix/accesskit-c-cross.nix`) | MIT (or Apache-2.0), parts BSD-3-Clause from Chromium | `accesskit-MIT.txt`, `accesskit-chromium.txt`, `accesskit-AUTHORS.txt` | desktop; builds with `PLUM_ACCESSKIT` |
| Tracy | BSD-3-Clause | `tracy.txt` | desktop; only builds with `PLUM_ENABLE_PROFILING` |
| Slug shader code, ported in `plum/render/shaders/fs_text.sc`. Slug shader code Copyright 2017 by Eric Lengyel. | MIT | `Slug-LICENSE-MIT.txt` | everywhere |
| Unicode's bidi classes and brackets, as tables in `plum/text/src/bidi_data.inc` | Unicode License v3 | `unicode.txt` | everywhere |

## Inside bgfx, bx and bimg

| What | Licence used | Text | Where |
|---|---|---|---|
| astc-encoder | Apache-2.0 | `astc-encoder.txt`, `Apache-2.0.txt` | everywhere |
| dav1d | BSD-2-Clause | `dav1d.txt` | everywhere |
| libavif, with libyuv in it | BSD-2-Clause, BSD-3-Clause | `libavif.txt` | everywhere |
| lodepng | Zlib | `lodepng.txt` | everywhere |
| miniz | MIT | `miniz.txt` | everywhere |
| simple-svg | BSD-2-Clause | `simple-svg.txt` | everywhere |
| simplewebp | BSD-3-Clause | `simplewebp.txt` | everywhere |
| stb_image, stb_image_resize2 | MIT (or public domain) | `stb.txt` | everywhere |
| tinyexr, with OpenEXR code in it | BSD-3-Clause | `tinyexr.txt` | everywhere |
| Number formatting by Milo Yip | MIT | `bx-dtoa.txt` | everywhere |
| dirent | MIT | `bx-dirent.txt` | Windows |
| h264.h | MIT | `h264.txt` | everywhere |
| bgfx's Metal renderer | BSD-2-Clause | `bgfx-metal.txt` | macOS |
| metal-cpp | Apache-2.0 | `metal-cpp.txt`, `Apache-2.0.txt` | macOS |
| Khronos' Vulkan headers | MIT (or Apache-2.0) | `khronos-vulkan.txt` | desktop |
| Khronos' OpenGL and OpenGL ES headers | MIT, one Apache-2.0 | `khronos-opengl.txt`, `Apache-2.0.txt` | Linux, Windows, web |
| Khronos' EGL headers | Apache-2.0 | `khronos-egl.txt`, `Apache-2.0.txt` | Linux |
| WebGPU header (from Dawn) | BSD-3-Clause | `webgpu-headers.txt` | macOS, Linux |
| RenderDoc's header | MIT | `renderdoc.txt` | Linux, Windows |
| DirectX-Headers | MIT | `directx-headers.txt` | Linux, Windows |

## Inside the other libraries

| What | Licence used | Text | Where |
|---|---|---|---|
| FreeType's BDF and PCF drivers, zlib, code from HarfBuzz | MIT-like, Zlib, Old MIT | `freetype-parts.txt` | everywhere |
| flecs' HTTP server (EmbeddableWebServer), number formatting (stm32tpl), wyhash | BSD-2-Clause, MIT, public domain | `flecs-bundled.txt` | everywhere |
| AccessKit's Rust crates and Rust's standard library | mostly MIT, some Zlib, BSD and Unicode; each named in the text | `accesskit-rust-macos.txt` | macOS; builds with `PLUM_ACCESSKIT` |
| AccessKit's Rust crates and Rust's standard library | mostly MIT, some Zlib, BSD and Unicode; each named in the text | `accesskit-rust-linux.txt` | Linux; builds with `PLUM_ACCESSKIT` |
| AccessKit's Rust crates and Rust's standard library | mostly MIT, some Zlib, BSD and Unicode; each named in the text | `accesskit-rust-windows.txt` | Windows; builds with `PLUM_ACCESSKIT` |
| Tracy's LZ4, concurrentqueue, SPSCQueue, rpmalloc, libbacktrace | BSD-2-Clause, MIT, public domain, BSD-3-Clause | `tracy-bundled.txt` | desktop; only builds with `PLUM_ENABLE_PROFILING` |

## Compilers' runtime libraries

| What | Licence used | Text | Where |
|---|---|---|---|
| LLVM's libc++, libc++abi, libunwind, compiler-rt | Apache-2.0 with LLVM exception; tables from Unicode | `llvm-runtimes.txt` | portable Linux, Windows, web |
| mingw-w64's runtime and winpthreads | several, permissive | `mingw-w64.txt` | Windows |
| Emscripten, with musl and its GLFW port | MIT | `emscripten.txt` | web |

## Only in PLUM's packages

| What | Licence used | Text | Where |
|---|---|---|---|
| bimg_encode (PLUM does not link it): libsquish, etc1, etcpak, NVIDIA Texture Tools, pvrtc, edtaa3, iqa | MIT, Apache-2.0, BSD | `bimg-encode.txt`, `Apache-2.0.txt` | portable Linux, Windows, macOS SDK, web |

<!-- end of the tables -->

## Fonts in this repository

| What | Licence | Text |
|---|---|---|
| Inter (`assets/fonts`, `template/assets/fonts`, `widget-template/gallery/assets/fonts`) | OFL-1.1 | `assets/fonts/LICENSE.txt` |
| JetBrains Mono NL (`assets/fonts`) | OFL-1.1 | `assets/fonts/LICENSE-JetBrainsMono.txt` |
| Noto Sans Hebrew, Arabic, Thai and CJK, cut down (`assets/fonts`) | OFL-1.1 | `assets/fonts/LICENSE-Noto.txt` |

A program that ships a font needs the font's licence beside it: name both in
`plum_add_assets(... FILES ...)`.

## Word lists

What a program that links `Plum::words_<language>` gets beside its other assets, each with its licence.
`tools/word-lists.sh` makes them from ICU 78.3's dictionaries.

| What | Licence | Text |
|---|---|---|
| Thai | Unicode License v3, ICU License | `plum/text/words/thai/LICENSE.txt` |
| Khmer | Unicode License v3, ICU License | `plum/text/words/khmer/LICENSE.txt` |
| Lao, Copyright (C) 2013 Brian Eugene Wilson, Robert Martin Campbell | BSD-2-Clause | `plum/text/words/lao/LICENSE.txt` |
| Burmese, Copyright (c) 2013, LeRoy Benjamin Sharon | BSD-3-Clause | `plum/text/words/burmese/LICENSE.txt` |

## Not listed

- Code that asks for no notice in the programs containing it: libgcc's unwinder and glibc's
  start files in portable Linux programs (their licences have exceptions for that), dlmalloc in
  web programs and `salieri.h` in bx (both CC0).
- Libraries of the system, which programs load but do not contain.
- Tools that only run during the build or the tests and are in none of PLUM's packages: shaderc
  (with glslang, SPIRV-Cross, SPIRV-Tools and others in it), GoogleTest, AccessKit's procedural
  macros and build scripts.
- `tests/unicode`, an extract of Unicode's test of its bidi algorithm: only the tests read it. Its
  licence is `licenses/unicode.txt` too.

When a dependency is added, removed or updated, change `licenses/index.json` if needed and run
`tools/notices.sh`; the test `notices_current` fails until that is done.
