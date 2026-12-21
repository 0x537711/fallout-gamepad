/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * Crisp overlay text: the embedded Go fonts (third_party/gofont, BSD-3-Clause) rasterised with
 * stb_truetype (third_party/stb, MIT / public domain) at the size the caller asks for, in output
 * px, so text drawn 1:1 in FGP_SPACE_OUTPUT is sharp at any window size. Anti-aliased, no
 * hinting; each glyph is placed at its sub-pixel pen position and kerned.
 *
 * Text is the engine's 8-bit text: bytes 0x20..0x7E are ASCII, 0xA0..0xFF Latin-1 and
 * 0x80..0x9F Windows-1252; a byte the font has no glyph for draws as '?'. Control bytes are
 * skipped.
 *
 * The fonts are read-only data; the parsed font info is built once per process and never
 * changes, so these functions can be called from any context.
 */
#ifndef FGP_OVERLAY_TTF_H
#define FGP_OVERLAY_TTF_H

#include <cstdint>
#include <string>
#include <vector>

namespace fgp {
namespace overlay {
namespace ttf {

enum Face { kSans = 0, kMono = 1 };

/** Vertical metrics in px for em size `px`: ascent above the baseline, descent below it
 *  (positive), both rounded up. */
struct Metrics {
    int ascent = 0, descent = 0;
};

/** False when the face could not be parsed (no other function then draws anything). */
bool available(Face f);

Metrics metrics(Face f, float px);

/** Advance width of `text` at em size `px`, rounded up. */
int measure(Face f, float px, const std::string &text);

/** Rasterise one line of `text` at em size `px` into straight-alpha RGBA8: colour `rgba`
 *  (0xRRGGBBAA), alpha = coverage x the colour's alpha. The image is measure() wide plus one px
 *  on each side for overhangs, ascent + descent high, baseline at y = ascent; the pen starts at
 *  x = 1. False (and nothing written) for empty text or an unavailable face. */
bool render(Face f, float px, const std::string &text, uint32_t rgba, std::vector<uint8_t> *out,
            int *w, int *h);

} // namespace ttf
} // namespace overlay
} // namespace fgp

#endif
