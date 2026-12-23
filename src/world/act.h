/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * World acts (architecture §3.2 action vocabulary, UX §2.3, task A01): `world.interact` (tap A),
 * `world.look` (tap Y) and `world.cancel` (B), and the verb of the focused thing.
 *
 * The thing they act on is the world focus (focus.cc, P01); A takes focus::press_target(), which
 * applies the press guard. Focus, its outline and B dropping a chosen focus are P01's.
 *
 *   world.interact  Tap  queue FGP_CMD_INTERACT on press_target() (phases WORLD | COMBAT_TURN)
 *                        if query_object still finds it. With no focus A does nothing.
 *   world.look      Tap  the same with FGP_CMD_LOOK.
 *   world.cancel    Press while the player is walking, queue FGP_CMD_STOP_MOVE (UX §2.3).
 *
 * Commands carry the map generation of the tick they were issued in, so a map change drops them
 * (bindings' safe-point filter).
 *
 * Verb: while a target is valid, its verb (query_target) is kept, with "A <verb>" as `hint` in
 * the state JSON (the drawn "[A] <verb>" badge beside the name label is the hud's, which also
 * shows it while the right stick browses). None while browsing here: A is ignored then.
 *
 * Intercept (R03, the choose drill): while on, A and Y still count and still find their target
 * (last_press), but FGP_CMD_INTERACT and FGP_CMD_LOOK are not issued, so `perform` never runs for
 * them. The drill also tells the host (`intercept_actions`), which gates host actions.
 *
 * State JSON `world_act`: {target, name, verb, hint, interacts, looks, cancels}.
 */
#ifndef FGP_WORLD_ACT_H
#define FGP_WORLD_ACT_H

#include "core/ctx_internal.h"

#include <string>

namespace fgp {
namespace world {
namespace act {

/** While on, A (interact) and Y (look) are recognised but issue no command. */
void set_intercept(Ctx &ctx, bool on);
bool intercepting(Ctx &ctx);

/** The last A (world.interact) press: how many so far, what it acted on (the press guard
 *  applied; FGP_HANDLE_NONE: nothing) and when. */
struct PressRecord {
    uint64_t count = 0;
    fgp_handle target = FGP_HANDLE_NONE;
    uint64_t t_us = 0;
};
PressRecord last_press(Ctx &ctx);

/** The hint text now ("A Open"), "" when there is none. */
std::string hint_text(Ctx &ctx);
/** What A does to the focus now ("Open"), "" when nothing. */
std::string verb(Ctx &ctx);

} // namespace act
} // namespace world
} // namespace fgp

extern const fgp::Module fgp_module_world_act;

#endif
