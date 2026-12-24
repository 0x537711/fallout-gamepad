# Walk reports (R02)

The mechanical half of the stick-walk decision (architecture §6.6, UX §1.3 step 1): every map of
§6.6 walked by the same route at each walk preset. These are measurements only. How the walk
feels is the owner's call.

- **Defects** (crash, bounds violations, stuck states) must be 0, and are. Everything else is data,
  with no pass mark.
- **Build:** library at the R02 commit, engine fork `dev/walk-stop-no-repath` (on
  `dev/gamepad-adapter` 0141a69d). Run on 2026-12-19 in Xephyr through `fo-dev-run`, muted,
  three games at a time.
- **Per run:** `route-<map>-<preset>.json` (`data/schema/route-report.schema.json`) and a
  `.md` with the same numbers.
- **To reproduce:** `fo-dev-run -g <game> -L <save> -l 1 -T <preset> -x harness-scripts/<profile>/r02-walk-<map>.fgps`
  (saves: `harness-scripts/saves.md`). Make this table with
  `tools/walk-report-table.py docs/plan/handover/reports/walk/route-*.json`.

## Route

The same 78 legs on every map (`harness-scripts/routes/`):

- the 8 directions, walking (half deflection, 1.5 s) and running (full, 1 s), each ending in a
  release;
- 4 taps;
- quick reversals;
- a circle of 16 headings, 300 ms each;
- steady 3 s walk and 2.5 s run legs;
- 5 s pushes towards the four map edges.

Overshoot comes from the 26 releases that settle away from walls (n per run in the table).

## Columns

- **Map changes:** walking through an exit grid, counted and not gated (owner decision). It
  includes leaving to the world map.
- **Latency:** from the first frame of a new stick heading to the first frame of movement in that
  direction. "From rest" means the player was standing; "on a turn" means a heading change of more
  than 20° while walking.
- **Restarts:** accepted moves that replaced a running one, per 20 hexes, on the steady legs.
- **Hitches:** frames over twice the median frame time while moving.

## Summary

| Map | Preset | Completed | Bounds | Stuck | Map changes | Overshoot, hexes (min / median / max, n) | Latency from rest, ms (median / worst) | Latency on a turn, ms (median / worst) | Path requests accepted | Restarts per 20 hexes | Hitches (worst ms) |
|---|---|---|---|---|---|---|---|---|---|---|---|
| arroyo-village (fo2) | walk-short | yes | 0 | 0 | 0 | 1 / 1 / 2 (n=28) | 33 / 150 | 67 / 217 | 90.4% of 188 | 8.02 | 0 (16.9) |
| arroyo-village (fo2) | walk-medium | yes | 0 | 0 | 0 | 1 / 1 / 2 (n=27) | 33 / 333 | 67 / 283 | 78.3% of 189 | 7.37 | 0 (17.2) |
| arroyo-village (fo2) | walk-long | yes | 0 | 0 | 0 | 1 / 1 / 2 (n=30) | 33 / 350 | 50 / 167 | 99.3% of 138 | 5.27 | 0 (17.2) |
| den-east (fo2) | walk-short | yes | 0 | 0 | 0 | 1 / 1 / 2 (n=27) | 33 / 133 | 33 / 200 | 79.9% of 204 | 7.56 | 0 (17) |
| den-east (fo2) | walk-medium | yes | 0 | 0 | 0 | 1 / 1 / 2 (n=26) | 33 / 133 | 83 / 250 | 87.4% of 198 | 7.64 | 0 (17) |
| den-east (fo2) | walk-long | yes | 0 | 0 | 0 | 1 / 1 / 2 (n=26) | 33 / 133 | 50 / 333 | 74.3% of 152 | 4.86 | 0 (16.9) |
| klamath-downtown (fo2) | walk-short | yes | 0 | 0 | 0 | 1 / 1 / 2 (n=19) | 33 / 150 | 50 / 217 | 75.0% of 196 | 8.03 | 0 (16.8) |
| klamath-downtown (fo2) | walk-medium | yes | 0 | 0 | 0 | 1 / 1 / 1 (n=24) | 33 / 150 | 50 / 283 | 84.4% of 192 | 8.35 | 0 (22.7) |
| klamath-downtown (fo2) | walk-long | yes | 0 | 0 | 0 | 1 / 1 / 2 (n=25) | 33 / 133 | 50 / 267 | 77.7% of 139 | 4.78 | 0 (20.8) |
| vault-city-courtyard (fo2) | walk-short | yes | 0 | 0 | 0 | 1 / 1 / 2 (n=21) | 33 / 133 | 33 / 200 | 53.9% of 193 | 7.17 | 0 (28.1) |
| vault-city-courtyard (fo2) | walk-medium | yes | 0 | 0 | 0 | 1 / 1 / 2 (n=24) | 33 / 133 | 67 / 133 | 81.4% of 194 | 7.55 | 0 (16.8) |
| vault-city-courtyard (fo2) | walk-long | yes | 0 | 0 | 0 | 1 / 1 / 2 (n=25) | 33 / 133 | 50 / 283 | 68.5% of 143 | 4.15 | 0 (21.6) |
| junktown (fo1in2) | walk-short | yes | 0 | 0 | 0 | 1 / 1 / 2 (n=23) | 33 / 133 | 50 / 183 | 77.7% of 197 | 7.38 | 0 (17.5) |
| junktown (fo1in2) | walk-medium | yes | 0 | 0 | 0 | 1 / 1 / 2 (n=26) | 33 / 133 | 50 / 233 | 79.6% of 191 | 7.38 | 0 (19.8) |
| junktown (fo1in2) | walk-long | yes | 0 | 0 | 0 | 1 / 1 / 2 (n=24) | 33 / 150 | 50 / 200 | 70.9% of 151 | 4.38 | 0 (18.1) |
| shady-sands (fo1in2) | walk-short | yes | 0 | 0 | 0 | 1 / 1 / 2 (n=27) | 33 / 150 | 83 / 233 | 92.2% of 205 | 7.46 | 0 (16.9) |
| shady-sands (fo1in2) | walk-medium | yes | 0 | 0 | 0 | 1 / 1 / 2 (n=28) | 33 / 133 | 83 / 267 | 92.3% of 195 | 7.45 | 0 (17) |
| shady-sands (fo1in2) | walk-long | yes | 0 | 0 | 0 | 1 / 1 / 2 (n=30) | 34 / 151 | 67 / 283 | 100.0% of 139 | 4.98 | 0 (21) |

## T1.1 trace

The per-tick motion and camera trace (`src/harness/trace.h`, architecture §6.6) on the T3.1 gate
maps, at the default tunables (no `-T`; the report's preset is null). Numbers only, no verdict.

- **Build:** library `a59930b` (T1.1), engine fork `dev/motion-trace` `36461982` (on fork `main`
  `05e8ec13`, built against that library). Run on 2026-12-24 in Xephyr through `fo-dev-run`,
  muted, the two games at a time.
- **Per run:** `route-<map>-default-run<N>.json` and `.md` (`data/schema/route-report.schema.json`,
  sections `motion` and `camera`). The trace CSVs (`NAME.trace.csv`, one row per tick) are not
  committed; the runs write them next to the report.
- **To reproduce:** `fo-dev-run -g fallout2 -L fo2/arroyo-village -l 1 -t 900 -x
  harness-scripts/fo2/r02-walk-arroyo-village.fgps -o <dir>` and `fo-dev-run -g fallout1in2 -L
  fo1in2/junktown -l 1 -t 900 -x harness-scripts/fo1in2/r02-walk-junktown.fgps -o <dir>`.
- **Columns:** "Pose drops per 20 hexes" is every standing-pose event on the steady legs; in
  brackets the ones after an accepted re-issue (`motion.pose_drops.reissue_per_20_hexes`, the T3.1
  gate metric). Camera steps: shown frames by camera motion in engine scroll steps.

| Map | Preset | Completed | Bounds | Stuck | Map changes | Overshoot, hexes (min / median / max, n) | Latency from rest, ms (median / worst) | Latency on a turn, ms (median / worst) | Path requests accepted | Restarts per 20 hexes | Pose drops per 20 hexes | Camera steps per frame 0/1/2/3+ | Hitches (worst ms) |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| arroyo-village (fo2) | default | yes | 0 | 0 | 0 | 1 / 1 / 2 (n=29) | 33 / 850 | 83 / 267 | 95.1% of 184 | 8.73 | 9.04 (re-issue 8.53) | 3830 / 121 / 0 / 1 | 0 (30.5) |
| arroyo-village (fo2) | default | yes | 0 | 0 | 0 | 1 / 1 / 2 (n=29) | 33 / 333 | 67 / 250 | 95.9% of 197 | 9.05 | 9.35 (re-issue 8.96) | 3908 / 129 / 0 / 1 | 0 (25.1) |
| arroyo-village (fo2) | default | yes | 0 | 0 | 0 | 1 / 1 / 2 (n=28) | 33 / 133 | 100 / 250 | 95.9% of 193 | 8.86 | 9.25 (re-issue 8.86) | 3881 / 126 / 0 / 1 | 0 (30.1) |
| junktown (fo1in2) | default | yes | 0 | 0 | 0 | 1 / 1 / 2 (n=23) | 33 / 133 | 67 / 283 | 72.2% of 187 | 7.5 | 8 (re-issue 7.5) | 3853 / 110 / 0 / 0 | 0 (32) |
| junktown (fo1in2) | default | yes | 0 | 0 | 0 | 1 / 1 / 2 (n=25) | 33 / 133 | 83 / 267 | 76.2% of 189 | 7.12 | 7.42 (re-issue 6.97) | 3871 / 120 / 0 / 0 | 0 (30) |
| junktown (fo1in2) | default | yes | 0 | 0 | 0 | 1 / 1 / 2 (n=24) | 33 / 133 | 67 / 183 | 71.6% of 190 | 7.69 | 8.21 (re-issue 7.52) | 3872 / 112 / 0 / 0 | 0 (31.6) |

Medians of the 3 runs, re-issue pose drops per 20 hexes on the steady legs: arroyo-village 8.86,
junktown 7.5. Steady hexes per run: 197 / 201 / 201 and 120 / 132 / 117. Unshown samples: at most
0.4% of a run. Defects: 0 (bounds, stuck) in all six. Cycle resets: 0 in all six (each re-issue
showed a standing frame between the two walk cycles instead). Snap-backs: 120 / 132 / 132 and
68 / 77 / 70.

K01 camera trace (`harness-scripts/<profile>/k01-camera-trace.fgps`, both exit 0):

| Save | Samples (shown) | Steps per frame 0/1/2/3+ | Multi-step | Centres | Against pan | After release | Return frames | Foreign | Parked ms |
|---|---|---|---|---|---|---|---|---|---|
| fo2/arroyo-temple | 291 (291) | 261 / 29 / 0 / 0 | 0 | 1 | 0 | 0 | 2 | 0 | 1500 |
| fo1in2/vault13 | 292 (292) | 238 / 53 / 0 / 0 | 0 | 1 | 0 | 0 | 12 | 0 | 1500 |

Reports: `k01-fo2-arroyo-temple.trace.json`, `k01-fo1in2-vault13.trace.json`
(`data/schema/trace-report.schema.json`).

## T3.1 seamless re-issue

The same R02 runs with `walk.seamless` on (`-T walk-seamless`) and off (no `-T`), 3 of each per
map. Numbers only, no verdict; whether to turn it on is the owner's call (default off).

- **Build:** library `4d92a49` (T3.1), engine fork `dev/seamless-walk` `d3f79d76` (on fork `main`
  `00393e89`, built against that library). Run on 2026-12-24 through `fo-dev-run`, muted, in
  scratch copies of the dev game dirs, one fallout2 and one fallout1in2 run at a time.
- **Per run:** `route-<map>-walk-seamless-run<N>.{json,md}` (on) and
  `route-<map>-default-t31-run<N>.{json,md}` (off, the same binary). Trace CSVs not committed.

| Map | Preset | Completed | Bounds | Stuck | Map changes | Overshoot, hexes (min / median / max, n) | Latency from rest, ms (median / worst) | Latency on a turn, ms (median / worst) | Path requests accepted | Restarts per 20 hexes | Pose drops per 20 hexes | Camera steps per frame 0/1/2/3+ | Hitches (worst ms) |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| arroyo-village (fo2) | walk-seamless | yes | 0 | 0 | 0 | 0 / 1 / 2 (n=27) | 33 / 150 | 83 / 217 | 75.8% of 182 | 5.34 | 3.79 (re-issue 0) | 3854 / 72 / 0 / 0 | 0 (18.5) |
| arroyo-village (fo2) | walk-seamless | yes | 0 | 0 | 0 | 0 / 1 / 2 (n=28) | 33 / 133 | 83 / 233 | 93.9% of 179 | 6.78 | 2.37 (re-issue 0) | 3795 / 116 / 0 / 0 | 0 (26.9) |
| arroyo-village (fo2) | walk-seamless | yes | 0 | 0 | 0 | 0 / 1 / 2 (n=28) | 33 / 367 | 83 / 283 | 94.5% of 181 | 6.96 | 2.32 (re-issue 0) | 3752 / 120 / 0 / 0 | 0 (17) |
| arroyo-village (fo2) | default | yes | 0 | 0 | 0 | 1 / 1 / 2 (n=28) | 33 / 333 | 83 / 283 | 88.5% of 191 | 6.07 | 8.81 (re-issue 5.83) | 3874 / 110 / 0 / 0 | 0 (16.8) |
| arroyo-village (fo2) | default | yes | 0 | 0 | 0 | 1 / 1 / 2 (n=29) | 33 / 333 | 67 / 200 | 95.9% of 197 | 9.36 | 9.46 (re-issue 9.26) | 3852 / 133 / 0 / 1 | 0 (18.9) |
| arroyo-village (fo2) | default | yes | 0 | 0 | 0 | 1 / 1 / 2 (n=28) | 33 / 333 | 67 / 183 | 88.4% of 190 | 6.59 | 9.34 (re-issue 6.59) | 3915 / 116 / 0 / 0 | 0 (18.8) |
| junktown (fo1in2) | walk-seamless | yes | 0 | 0 | 0 | 0 / 1 / 2 (n=24) | 33 / 133 | 50 / 200 | 75.8% of 182 | 7.76 | 0.9 (re-issue 0.15) | 3808 / 103 / 0 / 0 | 0 (18.2) |
| junktown (fo1in2) | walk-seamless | yes | 0 | 0 | 0 | 0 / 1 / 2 (n=26) | 33 / 133 | 33 / 217 | 76.7% of 180 | 7.91 | 0.45 (re-issue 0) | 3835 / 103 / 0 / 0 | 0 (16.8) |
| junktown (fo1in2) | walk-seamless | yes | 0 | 0 | 0 | 0 / 1 / 2 (n=25) | 33 / 133 | 50 / 150 | 74.3% of 183 | 7.66 | 0.63 (re-issue 0) | 3808 / 101 / 0 / 0 | 0 (18.1) |
| junktown (fo1in2) | default | yes | 0 | 0 | 0 | 1 / 1 / 2 (n=24) | 33 / 150 | 67 / 233 | 71.8% of 195 | 7.46 | 7.97 (re-issue 7.46) | 3889 / 111 / 0 / 0 | 0 (16.7) |
| junktown (fo1in2) | default | yes | 0 | 0 | 0 | 1 / 1 / 2 (n=25) | 33 / 133 | 67 / 233 | 75.1% of 189 | 7.5 | 7.97 (re-issue 7.5) | 3891 / 118 / 0 / 0 | 0 (16.7) |
| junktown (fo1in2) | default | yes | 0 | 0 | 0 | 1 / 1 / 2 (n=24) | 33 / 133 | 67 / 267 | 71.9% of 196 | 7.69 | 8.21 (re-issue 7.69) | 3856 / 111 / 0 / 0 | 0 (16.7) |

| Map | Mode | Steady hexes | Re-issue pose drops on steady legs (per 20 hexes) | Path-end pose drops (steady / all) | Cycle resets, steady | Snap-backs | Unshown samples |
|---|---|---|---|---|---|---|---|
| arroyo-village | on | 116 / 177 / 181 | 0 / 0 / 0 (0 / 0 / 0) | 22/22, 21/21, 21/21 | 0 / 0 / 0 | 25 / 27 / 28 | 0 / 0 / 0 |
| junktown | on | 134 / 134 / 128 | 1 / 0 / 0 (0.15 / 0 / 0) | 5/11, 3/7, 4/10 | 0 / 0 / 0 | 17 / 18 / 18 | 0 / 0 / 0 |
| arroyo-village | off | 168 / 203 / 167 | 49 / 94 / 55 (5.83 / 9.26 / 6.59) | 25/26, 2/2, 23/23 | 0 / 0 / 0 | 76 / 129 / 85 | 0 / 0 / 0 |
| junktown | off | 118 / 128 / 117 | 44 / 48 / 45 (7.46 / 7.5 / 7.69) | 3/6, 3/7, 3/6 | 0 / 0 / 0 | 74 / 77 / 75 | 0 / 0 / 0 |

- **Medians**, re-issue pose drops per 20 steady hexes: on 0 and 0; off 6.59 and 7.5 (T1.1: 8.86
  and 7.5). Defects (bounds, stuck): 0 in all twelve.
- **Engine counters** (host JSON `walk.seamless`, on): requested = the library's `seamless_sent`
  in every run (89 / 118 / 122 and 97 / 98 / 95); continued 69 / 84 / 91 and 68 / 70 / 69; turned
  at a hex centre 6 / 20 / 17 and 14 / 14 / 13; mid-hex snaps 10 / 9 / 8 and 10 / 12 / 10; no
  running pad move 0 / 0 / 0 and 1 / 0 / 0; chained, lost, fallback stands, refused, ignored in
  combat: 0. Off: every counter 0.
- **The one remaining re-issue drop** (junktown run 1, 56.4 s, tile 25530): the old move reached
  its last hex in the animation ticker of the same loop whose safe point sent the re-issue, so no
  pad move was running any more (`no_move` 1) and the player stood as at any path end. The same
  spot shows up as a path-end drop (the library saw the end first) in other runs (20.9 s, tile
  26709: path end in run 1, re-issue in a later smoke run).
- **Path-end drops at arroyo-village 55–60 s** (about 17 per run, on and off alike: 3 of 3 on,
  2 of 3 off here): pushing west at a wall the wall slide alternates between 18517 and 18718, a
  two-hex move from rest each time. It is the stick-walk's own slide rule, not T3.1: from
  `move_to 18517` a 5 s push west makes 19 slide moves with `walk.seamless` off and on alike.
  T1.1's three runs did not reach that spot. Not a stuck event (the tile changes).
- **Mouse path** (`harness-scripts/fo2/t31-mouse-walk.fgps`, on): a click to rest and a re-click
  while walking; `engine.walk.seamless.*` stay 0, `walk.measure.seamless_sent` 0, the player
  ends standing. Exit 0.
- **Combat AP** (`harness-scripts/fo2/t31-combat-ap.fgps`, on and off): three pushes west and A
  walk 27705 -> 27308 for 9 -> 6 AP; after a reload, `hex_probe click=27308` (the mouse's move
  click) the same 9 -> 6 AP. 3 AP = 3 hexes x 1 AP, the engine's cost. `engine.walk.seamless`
  requested and ignored_combat 0. Exit 0 both. `fo2/x01-combat.fgps` exit 0 on and off.
- **Sneak** (`harness-scripts/fo2/t31-sneak-walk.fgps`, on and off): sneaking, full pushes walk
  (`player_flags` 5) and the player still sneaks at rest (4); on: 4 seamless re-issues, all
  continued. Same end tile (20317) both ways. Exit 0 both.

## Defects found and fixed in R02

1. **Stuck while turning (Arroyo village).** Each re-issue restarted the hex in progress, so with
   a heading change every 300 ms the player stood on one tile for over a second. A turn while
   moving now goes out when the player enters a hex, waiting at most
   `walk.reissue_hex_wait_ms` (default 600; 0 gives the old behaviour).
2. **Bounds violation through a re-path (Vault City courtyard).** When a critter stepped into the
   next hex, the engine searched for a new path to the old target, ignoring the scroll limits. The
   fork now ends such a move on its tile (`ANIM_SAD_KEEP_PATH`). This also stops a re-path from
   undoing a stop. Engine branch `dev/walk-stop-no-repath`.
3. **Bounds violation through a stale path (Klamath).** The fork runs the animations between the
   library's tick and the safe point that sends the move. The player could therefore enter a hex
   in between, and the engine pathed from that hex, not from the one the walk had checked. The
   walk now queries and checks the path again at the safe point when the player has moved
   (`walk.rechecked` in the state dump: 0–3 per run above).
