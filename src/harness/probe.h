/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * World probes for harness scripts (task C01): `hex_probe` and `pin`.
 *
 *   hex_probe [cursor=TILE] [outline=TILE] [click=TILE]   TILE = tile number | @DX,DY (as move_to)
 *       cursor=   places the engine pointer (pad-owned, world space) on the tile centre
 *                 query_tile(t).x/y and asks for the engine's hex cursor
 *                 (set_engine_cursor(1, FGP_CURSOR_MOVE)), so the engine draws its own hex there.
 *       outline=  adds FGP_DRAW_HEX_OUTLINE (32x16 box centred on query_tile(t).x/y) to the
 *                 draw list every tick.
 *       click=    (T3.1) asks for the engine's move cursor (set_engine_cursor(1,
 *                 FGP_CURSOR_MOVE)) and queues one left click (FGP_PTR_LEFT press and release,
 *                 pointer::click in world space) on query_tile(t).x/y. The engine takes it as
 *                 mouse input (its own move-click code from the input layer on). One shot; the
 *                 pointer is not re-placed afterwards. Fails when the driver refuses the click.
 *       @DX,DY is the tile under the player's tile centre moved by (DX, DY) logical px
 *       (screen_to_tile). Each TILE is resolved once, when the command runs.
 *       Needs pad mode for the pointer (press any pad button first).
 *   hex_probe off      stops both (the cursor is hidden again, as in pad mode).
 *   pin NAME           remembers the nearest candidate named NAME (exact); its handle is
 *                      re-queried with query_object every tick: state JSON
 *                      harness.pin = {name, handle, valid, map_generation}. valid drops to 0
 *                      when the handle goes stale (map change) and stays 0.
 *
 * State JSON: harness.hex_probe = {active, cursor: {tile, x, y}, outline: {tile, x, y},
 * clicks, last_click: {tile, x, y}}.
 */
#ifndef FGP_HARNESS_PROBE_H
#define FGP_HARNESS_PROBE_H

#include "core/ctx_internal.h"
#include "harness/script.h"

#include <string>

struct cJSON;

namespace fgp {
namespace harness {

struct ProbePoint {
    int32_t tile = -1, x = 0, y = 0;
};

struct Probe {
    bool active = false;
    bool want_cursor = false, want_outline = false;
    ProbePoint cursor, outline;
    bool cursor_requested = false;
    int clicks = 0;        /* click= requests queued */
    ProbePoint last_click; /* the last one */

    bool pinned = false;
    std::string pin_name;
    fgp_handle pin = FGP_HANDLE_NONE;
    bool pin_valid = false;
    uint32_t pin_generation = 0;
};

/** Resolve and start a probe. false (with *err) when a tile does not resolve. */
bool probe_start(Ctx &ctx, Probe &p, const TileSpec &cursor, const TileSpec &outline,
                 std::string *err);
/** Resolve `tile` and queue one left click there (click=). false (with *err) when the tile does
 *  not resolve or the pointer driver refuses the click (mouse mode, busy). */
bool probe_click(Ctx &ctx, Probe &p, const TileSpec &tile, std::string *err);
void probe_stop(Ctx &ctx, Probe &p);
/** Pin the nearest on-screen candidate named `name`. false (with *err) when there is none. */
bool probe_pin(Ctx &ctx, Probe &p, const std::string &name, std::string *err);
/** Every harness tick: re-place the pointer, re-emit the outline, re-check the pin. */
void probe_tick(Ctx &ctx, Probe &p);
void probe_dump(const Probe &p, cJSON *obj);

} // namespace harness
} // namespace fgp

#endif
