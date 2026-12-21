/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * fallout_gamepad_sdl2.h: optional SDL2 device backend and overlay renderer
 * (target fallout_gamepad::sdl2). C99-compatible.
 *
 * SDL types are referenced by their struct/union tags only, so this header does not include
 * SDL and compiles without SDL's include path. Include <SDL.h> yourself to call these.
 *
 * Same threading and lifetime rules as fallout_gamepad.h: call everything from the context's
 * thread (SDL requires its main thread anyway). Backend state belongs to the context and is
 * released by fgp_sdl2_shutdown() or, at the latest, by fgp_destroy().
 *
 * The backend never sets SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS: pads are ignored while the
 * window is unfocused (owner decision). The harness uses the script device instead.
 */
#ifndef FALLOUT_GAMEPAD_SDL2_H
#define FALLOUT_GAMEPAD_SDL2_H

#include "fallout_gamepad.h"

#ifdef __cplusplus
extern "C" {
#endif

union SDL_Event;
struct SDL_Renderer;

/** Attach the SDL2 backend to ctx: initialises SDL's game-controller subsystem if needed and
 *  opens the pads already connected. Call after fgp_create. FGP_OK or a negative fgp_result. */
int fgp_sdl2_init(fgp_ctx *ctx);

/** Close pads and detach the backend. Safe to call twice or without fgp_sdl2_init. */
void fgp_sdl2_shutdown(fgp_ctx *ctx);

/** Pass every SDL event. Controller and hot-plug events update the pads; mouse, keyboard,
 *  touch, window-focus and text-input events are reported through fgp_notify. Returns 1 if the
 *  event was a controller event the engine should not see, else 0. */
int fgp_sdl2_handle_event(fgp_ctx *ctx, const union SDL_Event *event);

/** Once per frame before fgp_tick: feeds the current pad states via fgp_feed_device. */
void fgp_sdl2_update(fgp_ctx *ctx);

/** Rumble every connected pad that supports it; lo/hi motor strength 0..1. Meant to be called
 *  from the host's rumble callback. Does nothing without fgp_sdl2_init. */
void fgp_sdl2_rumble(fgp_ctx *ctx, float lo, float hi, uint32_t ms);

/** Draw the context's draw list. Call after the game texture is copied and before
 *  SDL_RenderPresent. FGP_SPACE_LOGICAL items use the renderer's logical size;
 *  FGP_SPACE_OUTPUT items are drawn with the logical size temporarily cleared, so they can use
 *  letterbox and pillarbox margins. The logical size is restored before returning.
 *  FGP_OK or a negative fgp_result. */
int fgp_sdl2_render_overlay(fgp_ctx *ctx, struct SDL_Renderer *renderer);

/** Call before destroying (or recreating) the renderer passed to fgp_sdl2_render_overlay, e.g.
 *  when the host rebuilds its renderer on a window size change or a render device reset.
 *  Destroys the overlay's cached textures while their renderer is still alive; the next
 *  fgp_sdl2_render_overlay uploads them again for whatever renderer it gets. Without it a new
 *  renderer that reuses the old one's address would be handed the dead textures, and images
 *  and glyphs would draw nothing. Safe to call at any time, also without fgp_sdl2_init. */
void fgp_sdl2_render_reset(fgp_ctx *ctx);

#ifdef __cplusplus
}
#endif
#endif /* FALLOUT_GAMEPAD_SDL2_H */
