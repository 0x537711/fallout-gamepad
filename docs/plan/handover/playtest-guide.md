# Playtest guide

For the owner. Facts only: what to run, what is wired, where the numbers go. How anything feels is
your call. Nothing here says a value is good or bad.

Written 2026-12-19 against library `main` at `9be8c67` (R03 landed).

## 1. Launching

```sh
~/Games/fo-ce-play/play fallout2        # or: play fallout1in2
```

- Sound on, windowed 1280x720, real pad. Log: `~/Games/fo-ce-play/<game>.log`.
- The play copies are separate from the agents' dev dirs; agents' test runs never touch them.
- The binary is `engine/fallout2-ce/build/fallout2-ce`. After new work lands, rebuild it:
  `cmake --build engine/fallout2-ce/build`.
- Load slots 1–5 hold the fixture saves:

| Game | Slots |
|---|---|
| `fallout2` | Arroyo temple, Arroyo village, Klamath downtown, Den east, Vault City courtyard |
| `fallout1in2` | Vault 13, Shady Sands, Junktown |

## 2. What works on the pad now

Taken from `data/bindings/default.json` and `data/contexts.json`. Actions marked `pending` in the
data are not listed as working. Stick-walk is accepted and ships with the current values.

**On the map (exploring)**

| Input | Does |
|---|---|
| Left stick | Walk (run at full deflection). Stops at the next hex on release |
| Hold LB + right stick | Browse things by direction (the right stick points). D-pad left/right page the groups while LB is held; B cancels |
| D-pad left / right | Step the focus to the previous / next thing |
| A (tap) | Default action on the focused thing ("[A] <verb>" beside its name label) |
| Y (tap) | Look at the focused thing |
| B | Cancel (clears the chosen focus) |
| Hold LT | Look around with the right stick; tap LT recentres |
| RT (tap) | Use the active item |
| D-pad up | Swap hands |
| Menu (tap) | Options |
| Recovery chord | View + Menu held |

**Screens**

| Where | Does |
|---|---|
| Main menu and every screen with a focus graph | D-pad or left stick moves; A activates; B goes back; X/Y secondary/tertiary; LB/RB previous/next region; LT/RT page; Menu commits |
| Options → Y | Controller settings (layout `default`, `southpaw`, `x-wheel`; swap confirm/cancel; glyph family; hold time; rumble) |
| Controller settings → *Tuning...* | The Tuning page (section 3) |
| Movies, slides, credits | B or Menu skips (movies and slides: two presses, or a hold per `guard.movie_skip_mode`) |
| Death screen | A, B or Menu continue (the key is marked unverified in the data) |
| Any screen without a graph (F01 fallback ladder: Load/Save, Preferences, in-game Options, confirm boxes, ...) | The focused control wears the A badge (no line of bindings). D-pad moves to the nearest button that way; A presses it; B sends Escape; LB/RB step through every control. A list that reads the mouse (the save slots) gets focus first: there the D-pad moves the game's own selection (arrow keys) and A sends Enter (loads the slot); LB/RB leave it. Y right-clicks, X types digits 1–9, LT/RT Page Up/Down. Confirm boxes start on No/Cancel. Preferences sliders only take a click at their centre until that screen gets a graph |

**Coming (not on `main` yet)**

- **Q01 wheels:** hold A (left stick) and hold RB (right stick) for the action wheel; hold Menu for
  the shortcuts wheel. Until then those holds do nothing, and RB does nothing.

## 3. Tuning

**Open:** Menu (tap) on the map → Options → **Y** (Controller settings) → **Tuning...**

- Sections: *presets*, then one section per group (walk, camera, select, hold, and so on). Each
  group has *Reset group*.
- **Changes are live.** Change a value, close the page, play.
- **Presets:** `walk-short`, `walk-medium`, `walk-long` (walk look-ahead values; starting points to
  compare, not recommendations). *Compare A* / *Compare B* pick two; A applies one now;
  *Switch A/B* alternates them. The header shows the active preset.
- *Drop session changes* returns to the file and defaults. *Save to file* writes only the changed
  values to `fallout-gamepad-tuning.json` in the game dir; without it, changes last for the session.
- *Write report* writes the session report now.

**Session report.** Written when you quit the game, or on demand. It splits into value sets
whenever a value changes, with measurements per set. In the game dir:
`~/Games/fo-ce-play/<game>/fallout-gamepad-report-<timestamp>.json` and `.md` (the `.md` is the
short summary). The adapter cannot create `reports/` yet, so the files sit beside the game files.

**Sending values back.** Tell the coordinator which values you settled on, or which report to read.
The newest report holds every value set and what was measured under it.

## 4. Reports

- [`reports/walk/`](reports/walk/README.md) (R02): the same 78-leg route walked on each map at each
  walk preset. Measures defects (crash, bounds, stuck), overshoot in hexes, input-to-movement
  latency, restarts and hitches. One `.md` and `.json` per map and preset.
- [`reports/choose/`](reports/choose/README.md) (R02): the five choosing scenes (sparse, row, crowd,
  stacked, fight) audited live. Measures whether the focus stays still with no input, and whether
  pointing at each thing selects it.

## 5. Known gaps

From `docs/plan/tasks.md`:

- **Wheels** (Q01): section 2, "Coming".
- **Screens not mapped yet:** only the screens in section 2 have focus graphs; the rest of the screen tasks
  in `tasks.md` are open. Screens with no graph use the fallback ladder (section 2, F01).
- **Combat:** no destination-hex stepping (M02), no combat targeting (X01), no `targeting.use`
  (U01). Y hold (enter combat), X (reload), RT hold (aimed shot), D-pad down and View (tap inventory, hold log) are `pending`.
- **World map:** no steering yet (WM1).
- **On-screen keyboard**: dropped (owner, 2026-12-19). Type custom text on a physical keyboard.

The choose drill exists (`drill-choose.md`) but no further work is scheduled on it (owner, 2026-12-19).
