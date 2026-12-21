/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * Placeholder C API entry points. Each returns the "nothing there yet" answer for its module.
 * The task that implements a module deletes its stub here and defines the real function in the
 * module's own source file (a duplicate symbol at link time means a stub was left behind).
 */

#include "core/ctx_internal.h"

extern "C" {

#if !defined(FGP_HARNESS)
/* Built without the harness (FGP_HARNESS=OFF): no script ever runs. */
int fgp_harness_running(fgp_ctx *ctx) {
    (void)ctx;
    return 0;
}
#endif

} // extern "C"
