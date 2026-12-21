/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Minimal PNG reader for the embedded glyph atlas (and the pixel-golden tests): 8-bit RGBA,
 * no interlace, every filter type, full inflate (RFC 1951). */
#ifndef FGP_OVERLAY_PNG_H
#define FGP_OVERLAY_PNG_H

#include <cstddef>
#include <cstdint>
#include <vector>

namespace fgp {
namespace overlay {

/** Decode `size` bytes of PNG into RGBA8 (w*h*4). false on anything unsupported or broken. */
bool decode_png(const uint8_t *data, size_t size, std::vector<uint8_t> &rgba, int *w, int *h);

} // namespace overlay
} // namespace fgp

#endif
