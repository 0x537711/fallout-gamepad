# Playtest guide

For the owner. Facts only: what to run, what is wired, where the numbers go. How anything feels is
your call. Nothing here says a value is good or bad.

Updated 2026-12-24 against library `main` at `4d92a49` (T3.1 library part). The engine fork's
`main` (`00393e89`) pins the library at `434f378`; section 2 marks what reaches the play binary
only with the next pin bump.

## 1. Launching

```sh
~/Games/fo-ce-play/play fallout2        # or: play fallout1in2
```

- Sound on, windowed 1280x720, real pad. Log: `~/Games/fo-ce-play/<game>.log`.
- The play copies are separate from the agents' dev dirs; agents' test runs never touch them.
- The binary is `engine/fallout2-ce/build/fallout2-ce`. After new work lands, rebuild it:
  `cmake --build engine/fallout2-ce/build`.
- The play copies keep your own saves. The agents' fixture saves are in `~/Games/fo-ce-dev/saves/`
  (see `harness-scripts/saves.md`).
- A pad SDL does not recognise gets a toast ("Controller not recognised: add it to
  gamecontrollerdb.txt"). Pads SDL doesn't know are first looked up in the bundled
  `gamecontrollerdb.bundled.txt` next to the binary. A `gamecontrollerdb.txt` next to the binary,
  in the game dir and in the user dir is read at start, in that order; later lines win.

## 2. What works on the pad now

Taken from `data/bindings/default.json` and `data/contexts.json`. Actions marked `pending` in the
data are not listed as working. Stick-walk is accepted and ships with the current values. The
in-game **Controls help** page (section 3) lists the same bindings for the layout you play with.

**On the map (exploring)**

| Input | Does |
|---|---|
| Left stick | Walk (run at full deflection; when `walk.run_source` = `game_pref` and Preferences → Running is on, only a light push walks and past `walk.pref_run_on` (0.35) it runs). Stops at the next hex on release |
| Right stick (a bare push) | Browse things by direction: the thing that way lights up; let the stick centre to choose it. D-pad ←/→ page the groups while it points; B cancels |
| D-pad ← / → | Step the focus to the previous / next thing |
| Hold LB + D-pad ← / → | Step only through lootables (containers and corpses with loot, locked containers whatever they hold, ground items), "n / m" over lootables; none: "Nothing to loot". **Needs the next pin bump** (library `ded5088`) |
| A (tap) | Default action on the focused thing ("[A] <verb>" beside its name label) |
| Hold A | Action wheel on the focus, the left stick steers (walking stops); release over a wedge picks, centred release does nothing |
| Hold RB | The same action wheel, the right stick steers |
| Y (tap) | Look at the focused thing |
| Hold Y | Enter combat (hold to confirm) |
| B | Stop walking; drop a chosen focus |
| X | Reload the active weapon |
| Hold LT | Look around with the **left** stick (the character stays put; Survey labels); tap LT recentres |
| RT (tap) | The game's item button (never an attack outside combat); hold RT does nothing |
| D-pad ↑ | Swap hands |
| D-pad ↓ | Tap: next attack mode. Hold: Sneak |
| View | Inventory |
| Menu | Tap: Options. Hold: shortcuts wheel (inventory, skilldex, Pip-Boy, automap, rest, quick load, quick save, character) |
| Recovery chord | View + Menu held |
| LB alone | Nothing |

**In combat (your turn)**

| Input | Does |
|---|---|
| Left stick | Steps the destination hex over the hexes you can reach (the game's cursor shows the AP); A walks there |
| Right stick / D-pad ← / → | Choose the target (hostiles first) |
| RT | Attack the target (living critters only; on anything else nothing). Hold RT: aimed shot |
| Hold Y | End turn, or end combat when the engine allows it (a refusal ends the turn) |
| B | Clear the destination, then the target |
| Tap LT | Recentre and clear the destination |
| Hold A / hold RB | The action wheel on the target (never on the destination). Approach walks up to a critter you cannot reach |

Out of reach with a melee or unarmed mode, the target panel reads "Reach N + attack M = T AP" (plus
"K AP short" when the attack would not fit). At every turn start the camera recentres, the focus is
re-picked and the destination clears (B3). During the enemies' turns the library does not tick, so
the `combat.wait` bindings (look, browse, camera) do not fire (measured in T1.5).

**Use item on / use skill on.** The game waits for a target: D-pad / right stick choose among the
legal targets (Self first), A applies, B cancels.

**World map.** The left stick steers the party, D-pad ←/→ step known places, A travel / enter /
stop, X town map, B cancel. LT does nothing yet.

**Screens**

| Where | Does |
|---|---|
| Main menu and every screen with a focus graph | D-pad or left stick moves; A activates; B goes back; X/Y secondary/tertiary; LB/RB previous/next region; LT/RT page; Menu commits |
| Inventory | Tap A wears armour from the list, or examines. Hold A: item wheel (Use, Take off, Unload, Item 2, Drop, Item 1, Look, Wear; `data/wheels/item.json`), the left stick steers. X/Y drag the item to Item 1 / Item 2. A box beside the inventory shows the focused item's description |
| Options → Y | Controller settings (layout `default`, `southpaw`, `x-wheel`; swap confirm/cancel; glyph family; hold time; rumble), *Tuning...*, *Controls help...* |
| Controller settings → *Tuning...* | The Tuning page (section 3) |
| Controller settings → *Controls help...* | What every input does, per context, built from the live bindings (remaps and Southpaw included). It opens on the section of the context you came from |
| Character editor (level-up) | A skill change the game refuses shows its reason as a toast instead of the game's box |
| Movies, slides, credits | B or Menu skips (movies and slides: two presses, or a hold per `guard.movie_skip_mode`) |
| Death screen | A, B or Menu continue (the key is marked unverified in the data) |
| Any screen without a graph (F01 fallback ladder: mod screens, sfall dialogs, ...) | The focused control wears the A badge (no line of bindings). D-pad moves to the nearest button that way; A presses it; B sends Escape; LB/RB step through every control. A list that reads the mouse gets focus first: there the D-pad moves the game's own selection (arrow keys) and A sends Enter; LB/RB leave it. Y right-clicks, X types digits 1–9, LT/RT Page Up/Down. Confirm boxes start on No/Cancel |

## 3. Tuning

**Open:** Menu (tap) on the map → Options → **Y** (Controller settings) → **Tuning...**

- Sections: *presets*, then one section per group (walk, camera, select, stick, hold, and so on).
  Each group has *Reset group*. New since the last version of this guide: `stick.curve`
  (response exponent of both sticks, 1 = linear; replaces `stick.l.curve` / `stick.r.curve`, which
  old files may still carry), `walk.run_source`, `walk.pref_run_on` / `walk.pref_run_off`,
  `cycle.empty_loot` (empty unlocked containers when stepping: off / demote / skip; a locked one
  never counts as empty), `combat.approach_panel`, `overlay.host_notices`,
  `walk.seamless`.
- **Changes are live.** Change a value, close the page, play.
- **Presets:** `walk-short`, `walk-medium`, `walk-long` (walk look-ahead values; starting points to
  compare, not recommendations); `walk-seamless` (`walk.seamless` on, the default since F2) and
  `walk-seamless-off` (the plain stop-and-start re-issue, for comparison); `click-hover-2`
  (diagnosis only). *Compare A* / *Compare B* pick two; A applies one now; *Switch A/B* alternates
  them. The header shows the active preset.
- *Drop session changes* returns to the file and defaults. *Save to file* writes only the changed
  values to `fallout-gamepad-tuning.json` in the game dir; without it, changes last for the session.
  If the file cannot be written, a toast says so and the values stay for the session.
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
  latency, restarts and hitches. One `.md` and `.json` per map and preset. Its "T1.1 trace" section
  adds per-tick motion and camera counts (pose drops, camera steps) on arroyo-village, junktown and
  the K01 camera scripts.
- [`reports/choose/`](reports/choose/README.md) (R02): the five choosing scenes (sparse, row, crowd,
  stacked, fight) audited live. Measures whether the focus stays still with no input, and whether
  pointing at each thing selects it.

## 5. Known gaps

From `docs/plan/tasks.md` and the UX spec:

- **World map:** LT scroll and tap-LT centre (the binding is `pending`).
- **Message-log mode** on hold View (`log.focus`, `pending`).
- **Enemy turns:** the library does not tick while the enemies move, so the `combat.wait` bindings
  never fire (T1.5); whether it should is your call.
- **Combat extras:** "RT walks up and attacks" is not built (an owner question); Approach only
  walks. The `tap_confirm` end-turn variant (`combat.end_turn_ask`) is not built.
- **Toasts** for attack mode, active item, Sneaking, Enemy turn and AP shortfall (UX §6.3).
- **Rumble events** (UX §7).
- **Interface-bar badges** (UX §6.1).
- **Save description** auto-fill (BL-desc).
- **On-screen keyboard**: dropped (owner, 2026-12-19). Type custom text on a physical keyboard.

The choose drill exists (`drill-choose.md`) but no further work is scheduled on it (owner, 2026-12-19).
