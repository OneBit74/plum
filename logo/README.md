# PLUM's logo

An oval plum, divided like a window: a sidebar and two panels.

The logo is reserved: it is not under the licences of PLUM's code. You may show it to refer to PLUM,
but not use it as your own; see [LICENSE.md](LICENSE.md).

| File | For |
|---|---|
| `icon/plum.svg` | The symbol, from 48 pixels up |
| `small.svg` | The symbol for 32 pixels and less, without the fine details |
| `name-light.svg`, `name-dark.svg` | With the name, for light and for dark backgrounds |
| `tile.svg` | On a tile, where a full square is wanted (profile pictures, app icons) |
| `one-color.svg` | Print and other places with a single color |

The PNG files in `logo/icon` are made from these with [resvg](https://github.com/linebender/resvg):

    for n in 16 32; do nix run nixpkgs#resvg -- -w $n -h $n logo/small.svg logo/icon/plum-$n.png; done
    for n in 48 256; do nix run nixpkgs#resvg -- -w $n -h $n logo/icon/plum.svg logo/icon/plum-$n.png; done

`tutorial/logo.cpp` draws the symbol with PLUM itself, from the same numbers.
