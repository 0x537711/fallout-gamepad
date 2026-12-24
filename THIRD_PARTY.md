# Third-party notices

Code vendored in this repository. All of it is licensed compatibly with MPL-2.0 and none of it is
copyleft. Each component keeps its own licence file next to the sources.

| Component | Version | Licence | Path | Used in |
|---|---|---|---|---|
| [cJSON](https://github.com/DaveGamble/cJSON) | v1.7.18 | MIT | `third_party/cjson/` (`LICENSE`) | library (`fallout_gamepad::core`) |
| [doctest](https://github.com/doctest/doctest) | v2.4.11 | MIT | `third_party/doctest/` (`LICENSE.txt`) | tests only, not linked into the library |
| [stb_truetype](https://github.com/nothings/stb) | v1.28 (commit `21866938dc8288aec83f31bb02e655a0d3847cd7`) | MIT or public domain (Unlicense), at your choice | `third_party/stb/` (`LICENSE`) | library (`src/overlay/ttf.cc`, compiled into that file with `STBTT_STATIC`) |
| [Go fonts](https://go.dev/blog/go-fonts) (Go Regular, Go Mono) by Bigelow & Holmes | golang.org/x/image v0.49.0, `font/gofont/ttfs/` | BSD-3-Clause | `third_party/gofont/` (`LICENSE`, `README`) | library: embedded as data (`overlay/ttf.h`, the description box's crisp text) |
| [SDL_GameControllerDB](https://github.com/mdqinc/SDL_GameControllerDB) | commit `3fcd764d7663159540146fc2840e044938581c1e` (refresh: `tools/update-gamecontrollerdb.sh`) | zlib | `third_party/sdl_gamecontrollerdb/` (`LICENSE`, `COMMIT`) | data, not code: shipped next to the engine's executable as `gamecontrollerdb.bundled.txt` (`fgp_bundle_gamecontrollerdb`) and read by the SDL2 backend at runtime |

Files in `third_party/` are unmodified upstream copies, and the MPL-2.0 header rule does not apply to them.
Binary distributions of the library carry the Go fonts and stb_truetype inside them: ship their `LICENSE` files
along with the library's own notices (BSD-3-Clause asks for the copyright notice in the documentation).
Packages that ship `gamecontrollerdb.bundled.txt` ship its `LICENSE` too (zlib: the notice must stay with
source distributions; we include it in binary packages as well). The file is shipped unmodified, only renamed.

Not vendored, but used by the engine adapter in the fallout2-ce fork (not by this library): lodepng (zlib licence).

Build-time only, not vendored or shipped: [resvg](https://github.com/linebender/resvg) (via the `resvg-py==0.5.0` wheel) rasterises
the glyph SVGs in `tools/build_glyphs.py`. The glyph art itself is original and CC0 (`data/glyphs/README.md`).
