# fallout-gamepad

Native gamepad support for classic Fallout 1 and Fallout 2, as a free software
library that plugs into open engine reimplementations.

**Status:** playable. Every game screen and the core controls work on the pad in Fallout 2 and in
Fallout 1 (through Fallout 1in2), with automated tests. A few planned extras are not built yet
(world-map scrolling with LT, message-log mode, rumble events); see `docs/plan/tasks.md`.

## What it does

- **Stick-walk:** the left stick walks the character. Hold LT and use the **left** stick to look
  around (the character stays put); tap LT recentres, and the camera also comes back when you walk
  again.
- **Things in the world:** D-pad ←/→ steps through nearby things; **push the right stick** towards
  one to pick it (it lights up; let the stick go to choose it). Hold LB and the D-pad steps only
  through things you can loot. Tap A does the default action (talk, open, pick up). Hold A + left
  stick, or hold RB + right stick, opens the action wheel on it.
- **Combat:** RT attacks the focused target when it is a living critter (on a door, container or
  anything else it does nothing), hold RT is an aimed shot, hold Y ends the turn or combat. X
  reloads (without changing the fire mode). Out of combat RT never attacks: tap RT is the game's
  item button (with a weapon or fists ready that enters combat, as the button does), hold RT does
  nothing; hold Y also starts combat. The turn starts on your last target. To move, the left stick
  steps a destination marker over the hexes you can afford with the AP left (the game's cursor
  shows the cost); A walks there. With a melee weapon out of reach, the target panel shows what
  walking up and attacking costs ("Reach 3 + attack 3 = 6 AP"), and the action wheel's Approach
  walks up to the target.
- **Every menu** is navigable by D-pad/stick with no dead corners: dialogue (with speech paging
  and Fallout 2 party controls), barter, loot, inventory (tap A wears armour or examines; hold A
  opens an item wheel whose Look / Use / Unload / Drop are the game's own item menu, driven by the
  pad, plus Wear, Item 1, Item 2 and Take off; while you browse the inventory, a box beside it
  shows the focused item's description), character editor and perks, Pip-Boy, world map (steer
  with the stick, step places with the D-pad), save/load, options, and the rest.
- **Glyphs, not manuals:** the focused button shows the pad button that presses it, and shortcut
  buttons always show theirs.
- **Shortcuts:** hold Menu for a wheel of eight (quick save/load, character, skilldex, Pip-Boy, automap, rest, inventory); View
  opens the inventory. D-pad ↑ swaps hands, ↓ changes attack mode, hold ↓ sneaks.
- Controller settings (layout incl. southpaw, confirm/cancel swap, glyph style, hold time,
  rumble), a Tuning page for stick, curve and timing values, and a Controls help page generated
  from the live bindings (so it follows your layout), from Options → Y.
- **Unrecognised pad?** The bundled SDL_GameControllerDB (`gamecontrollerdb.bundled.txt`, next to
  the executable) covers pads SDL doesn't know. Otherwise put its SDL mapping line in a
  `gamecontrollerdb.txt` next to the executable, in the game folder or in the user folder (later
  wins); a toast says when a pad is not recognised.

The full scheme is in [docs/design/controls-manual.html](docs/design/controls-manual.html) and
[docs/design/ux-spec.md](docs/design/ux-spec.md).

## Goals

- First-class controller play for Fallout 1 and 2. Linux (including Steam Deck) is the
  primary platform.
- Engine-agnostic: the library talks to the game through a small adapter interface,
  so any engine or fork can adopt it with a thin glue layer.
- The first target is the [fallout2-ce community fork](https://github.com/fallout2-ce/fallout2-ce).
  It runs Fallout 2 and, through [Fallout 1in2 / Et Tu](https://github.com/rotators/Fo1in2),
  Fallout 1.

You need your own copy of the games (GOG or Steam). No game data is distributed here.

## Playing

Download a Linux build (x64 or arm64) from the
[releases](https://github.com/0x537711/fallout2-ce/releases) of the engine fork, extract it, and copy
`fallout2-ce` and `ce.dat` into your Fallout 2 install. It needs SDL2, which most desktops and the
Steam Deck already have. To build it yourself instead:

The engine side lives in
[0x537711/fallout2-ce](https://github.com/0x537711/fallout2-ce); it fetches
this library at a pinned commit.

```sh
git clone https://github.com/0x537711/fallout2-ce
cmake -S fallout2-ce -B fallout2-ce/build -DCMAKE_BUILD_TYPE=Release
cmake --build fallout2-ce/build -j"$(nproc)"
```

Copy `fallout2-ce/build/fallout2-ce` into a Fallout 2 install (the folder with `master.dat`,
`critter.dat`, `patch000.dat`) and run it from there. For Fallout 1, use a Fallout 2 install with
[Fallout 1in2](https://github.com/rotators/Fo1in2) applied. Plug in an Xbox, PlayStation or Steam
Deck controller; any SDL-supported pad works. Mouse and keyboard keep working alongside it.

## Building the library

```sh
cmake --preset ci && cmake --build --preset ci && ctest --preset ci
```

Presets: `dev` (Debug), `ci` (Release, warnings as errors), `asan` (ASan/UBSan), `core-only`
(library without SDL2, tests or tools). Needs a C++17 compiler, CMake 3.21+, Ninja and
SDL2 development files (only for the `fallout_gamepad::sdl2` target). Formatting:
`tools/check-format.sh [--fix]`. Vendored code is listed in [THIRD_PARTY.md](THIRD_PARTY.md).

## License

[Mozilla Public License 2.0](LICENSE) with one additional term: anyone who regularly
complains on Reddit about the use of AI may not use, copy, modify or distribute it. Everyone else can use it in
anything, open or closed. If you change files of this library, share those changes under the
same license.

Clean-room note: this code is written from scratch. Code from source-available
engines and ports (under the Sustainable Use License) is studied only for
behaviour, never copied.
