/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Minimal PNG reader for the embedded glyph atlas, the pixel-golden tests and the harness's
 * frame captures (frame_check): non-interlaced grey (1/2/4/8 bit), RGB 8, palette (1/2/4/8 bit,
 * PLTE + tRNS), grey+alpha 8 and RGBA 8, every filter type, full inflate (RFC 1951). Interlaced
 * and 16-bit files are refused. */
#ifndef FGP_OVERLAY_PNG_H
#define FGP_OVERLAY_PNG_H

#include <cstddef>
#include <cstdint>
#include <vector>

namespace fgp {
namespace overlay {

/** Decode `size` bytes of PNG into RGBA8 (w*h*4), whatever the file's colour type (tRNS gives
 *  the alpha of palette entries and the colour key of grey/RGB files; 255 otherwise). false on
 *  anything unsupported or broken. */
bool decode_png(const uint8_t *data, size_t size, std::vector<uint8_t> &rgba, int *w, int *h);

} // namespace overlay
} // namespace fgp

#endif
