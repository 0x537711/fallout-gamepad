/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Data files compiled into the library (cmake/embed.cmake, fgp_embed_data). Paths are relative
 * to data/, e.g. "tunables.json" or "presets/walk-short.json". Empty when FGP_EMBED_DATA=OFF. */
#ifndef FGP_CONFIG_EMBEDDED_H
#define FGP_CONFIG_EMBEDDED_H

#include <cstddef>

namespace fgp {
namespace embedded {

struct File {
    const char *path;
    const unsigned char *data; /* NUL-terminated (the generator appends a 0 byte) */
    const unsigned long *len;  /* length without the terminator */
};

/** nullptr-path-terminated table, defined in the generated embed_index.cc. */
extern const File kFiles[];

/** The embedded file at `path`, or nullptr. */
const File *find(const char *path);

} // namespace embedded
} // namespace fgp

#endif
