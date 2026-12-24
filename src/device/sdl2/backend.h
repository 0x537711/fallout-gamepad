/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifndef FGP_DEVICE_SDL2_BACKEND_H
#define FGP_DEVICE_SDL2_BACKEND_H

#include "fallout_gamepad/fallout_gamepad.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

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

/** The SDL controller-mapping file read at init from the executable's dir, the game dir and the
 *  user dir, in that order; every line replaces SDL's mapping for its GUID, so later files win. */
constexpr char kMappingFile[] = "gamecontrollerdb.txt";

/** The bundled SDL_GameControllerDB copy, shipped next to the executable. Its lines are used only
 *  for a joystick that no other mapping covers (SDL's own, SDL_GAMECONTROLLERCONFIG(_FILE) or a
 *  kMappingFile), so a pad that works without it keeps its mapping. */
constexpr char kBundledFile[] = "gamecontrollerdb.bundled.txt";

/** Tests only: use `dir` (ending in a path separator) as the executable's directory instead of
 *  SDL_GetBasePath(). nullptr restores SDL_GetBasePath(). */
void set_exe_dir_override(const char *dir);

struct DbCounts {
    int added = 0, updated = 0, other_platform = 0, rejected = 0;
};

/** Feed gamecontrollerdb.txt text to SDL line by line. Blank and '#' lines are skipped; '\r' is
 *  stripped; a line with "platform:X," is used only when X equals SDL_GetPlatform()
 *  (case-insensitive); a line without a platform field is used as is (SDL's own file loader
 *  drops those silently). SDL_GameControllerAddMapping: 1 added, 0 updated, -1 rejected. */
DbCounts add_mapping_text(const char *text, size_t len);

/** The lines of a mapping file that apply to this platform, with the same filtering as
 *  add_mapping_text (no comments, blanks or other platforms; '\r' and edge spaces stripped). */
std::vector<std::string> platform_lines(const char *text, size_t len);

/** Indices of the bundled lines that describe the joystick whose GUID string is `device_guid`,
 *  best first. Mapping GUIDs never carry SDL's name CRC (GUID bytes 2-3), so it is ignored; lines
 *  with the same version (bytes 12-13) come first, then lines for any version, each in file
 *  order. Hex digits compare case-insensitively. */
std::vector<size_t> bundled_candidates(const std::vector<std::string> &lines,
                                       const char *device_guid);

} // namespace sdl2
} // namespace fgp

#endif
