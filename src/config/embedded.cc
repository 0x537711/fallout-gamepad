/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#include "config/embedded.h"

#include <cstring>

namespace fgp {
namespace embedded {

const File *find(const char *path) {
    if (!path)
        return nullptr;
    for (const File *f = kFiles; f->path; ++f)
        if (std::strcmp(f->path, path) == 0)
            return f;
    return nullptr;
}

} // namespace embedded
} // namespace fgp
