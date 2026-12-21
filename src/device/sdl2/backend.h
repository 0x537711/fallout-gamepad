/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifndef FGP_DEVICE_SDL2_BACKEND_H
#define FGP_DEVICE_SDL2_BACKEND_H

#include "fallout_gamepad/fallout_gamepad.h"

#include <cstdint>

namespace fgp {
namespace sdl2 {

/** SDL_GameControllerType values the classifier cares about, as plain ints so the pure helper
 *  does not need SDL (they equal SDL's enum). */
enum : int {
    kTypeUnknown = 0,
    kTypeXbox360 = 1,
    kTypeXboxOne = 2,
    kTypePS3 = 3,
    kTypePS4 = 4,
    kTypeSwitchPro = 5,
    kTypeVirtual = 6,
    kTypePS5 = 7,
    kTypeJoyconLeft = 11,
    kTypeJoyconRight = 12,
    kTypeJoyconPair = 13
};

constexpr uint16_t kValveVid = 0x28DE;

struct Class {
    fgp_family family;
    /* Higher wins when several pads describe the same hardware (Steam's virtual pad scores
       below the physical Deck or Steam Controller). */
    int score;
};

/** Family and priority of a pad. steamdeck_env = the SteamDeck=1 environment variable: Steam
 *  then presents the Deck as its virtual Xbox-style pad, which is still the Deck. */
Class classify(uint16_t vid, uint16_t pid, int sdl_type, bool steamdeck_env);

/** Where SDL's paddle 1..4 land. Unbound by default: the core only sees the buttons. */
struct PaddleMap {
    fgp_button b[4];
};
PaddleMap paddle_map(uint16_t vid, uint16_t pid);

} // namespace sdl2
} // namespace fgp

#endif
