# Third-party notices

Code vendored in this repository. All of it is licensed compatibly with MPL-2.0 and none of it is
copyleft. Each component keeps its own licence file next to the sources.

| Component | Version | Licence | Path | Used in |
|---|---|---|---|---|
| [cJSON](https://github.com/DaveGamble/cJSON) | v1.7.18 | MIT | `third_party/cjson/` (`LICENSE`) | library (`fallout_gamepad::core`) |
| [doctest](https://github.com/doctest/doctest) | v2.4.11 | MIT | `third_party/doctest/` (`LICENSE.txt`) | tests only, not linked into the library |

Files in `third_party/` are unmodified upstream copies, and the MPL-2.0 header rule does not apply to them.

Not vendored, but used by the engine adapter in the fallout2-ce fork (not by this library): lodepng (zlib licence).

Build-time only, not vendored or shipped: [resvg](https://github.com/linebender/resvg) (via the `resvg-py==0.5.0` wheel) rasterises
the glyph SVGs in `tools/build_glyphs.py`. The glyph art itself is original and CC0 (`data/glyphs/README.md`).
