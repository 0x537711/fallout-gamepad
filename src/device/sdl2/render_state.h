/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifndef FGP_DEVICE_SDL2_RENDER_STATE_H
#define FGP_DEVICE_SDL2_RENDER_STATE_H

#include "fallout_gamepad/fallout_gamepad_sdl2.h"

/** Destroy the overlay renderer's textures (call before the renderer is destroyed). Safe when
 *  nothing was rendered. Called by fgp_sdl2_shutdown. */
void fgp_sdl2_render_release(fgp_ctx *ctx);

#endif
