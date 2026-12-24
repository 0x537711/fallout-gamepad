/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * Device model (architecture 3.1). Turns the raw per-slot fgp_device_state array (ctx.devices,
 * fed by a backend or by the script device) into one merged logical pad state:
 *
 *   - all connected slots merge into one input (buttons OR, the larger stick deflection, the
 *     larger trigger travel)
 *   - radial inner/outer deadzones per stick, rescaled so the live range is 0..1, then the
 *     rescaled magnitude raised to stick.curve, one exponent for both sticks (direction kept;
 *     1 = linear)
 *   - analog to digital with hysteresis: triggers (trigger.engage/release) and the four menu
 *     directions of the left stick (stick.menu_engage/release)
 *   - the glyph family follows the pad that was used last. Sub-deadzone input never counts as
 *     activity (the drift rule)
 *   - a slot that disconnects emits {"event":"release_all","reason":"disconnect"} and runs the
 *     reset hooks (ResetReason::Disconnect)
 *
 * Tunables: stick.l.deadzone, stick.r.deadzone, stick.l.outer_deadzone, stick.r.outer_deadzone,
 * stick.curve, stick.menu_engage, stick.menu_release, trigger.engage,
 * trigger.release.
 *
 * Module `device` runs first in the pipeline. While the script device is active it replaces
 * ctx.devices wholesale (see script.h), so every later module sees scripted input only.
 */
#ifndef FGP_DEVICE_DEVICE_H
#define FGP_DEVICE_DEVICE_H

#include "core/ctx_internal.h"

#include <cstdint>

namespace fgp {
namespace device {

/** Menu direction bits of the left stick (+y is down). */
enum MenuDir : uint32_t {
    kMenuUp = 1u << 0,
    kMenuDown = 1u << 1,
    kMenuLeft = 1u << 2,
    kMenuRight = 1u << 3
};

/** The merged logical pad state of the current tick. */
struct Input {
    /* bit i = fgp_button i down, all slots OR-ed */
    uint32_t buttons = 0;
    /* left stick after deadzones, -1..1, +y down */
    float lx = 0, ly = 0;
    /* right stick, same */
    float rx = 0, ry = 0;
    /* trigger travel 0..1 (raw, merged by max) */
    float lt = 0, rt = 0;
    /* trigger past its hysteresis */
    bool lt_down = false;
    bool rt_down = false;
    /* MenuDir bits, from the left stick */
    uint32_t menu_dirs = 0;
    /* kMenuUp / kMenuDown from the right stick, same hysteresis and dominant-axis rule (RS
       steps the dialogue's speech, S-dialog) */
    uint32_t rs_menu_dirs = 0;
    /* last pad used */
    int32_t family = FGP_FAMILY_GENERIC;
    /* at least one slot connected */
    bool connected = false;
    /* this tick: a press edge, or a stick/trigger beyond its deadzone */
    bool activity = false;
};

/** Merged state of the last tick (all zero when the module is not running). */
const Input &input(Ctx &ctx);

/** Press-edge and release-edge bits of `buttons` against the previous tick. */
uint32_t buttons_pressed(Ctx &ctx);
uint32_t buttons_released(Ctx &ctx);

/** Number of disconnect release-all events so far. */
uint32_t disconnect_count(Ctx &ctx);

/** A joystick the backend can't map. The first time per GUID in this context: emits
 *  {"event":"device.unmapped","guid":…,"name":…,"vendor_id":…,"product_id":…}, counts it and
 *  returns true; later calls with the same GUID do nothing and return false. */
bool note_unmapped(Ctx &ctx, const char *guid, const char *name, uint16_t vid, uint16_t pid);
/** Number of distinct unmapped joysticks reported so far (the hud toasts when it rises). */
uint32_t unmapped_count(Ctx &ctx);

/* ---- pure helpers (unit-tested directly) ---- */

/** Radial deadzone: magnitude <= inner gives 0; inner..outer rescales to 0..1 along the same
 *  direction; at or beyond outer gives 1. outer <= inner behaves as a hard threshold. */
void radial_deadzone(float x, float y, float inner, float outer, float *ox, float *oy);

/** Response curve: raises the magnitude of (*x, *y) to `exponent`, direction kept. Exponent 1 or
 *  magnitude 0 leaves both untouched (bit-identical). Magnitude <= 1 stays <= 1. */
void response_curve(float *x, float *y, float exponent);

/** Hysteresis: off turns on at v >= engage; on turns off at v < release. */
bool hysteresis(bool on, float v, float engage, float release);

struct ScriptState;
/** The script device's state inside the device module (nullptr when not running). */
ScriptState *script_state(Ctx &ctx);

} // namespace device
} // namespace fgp

#endif
