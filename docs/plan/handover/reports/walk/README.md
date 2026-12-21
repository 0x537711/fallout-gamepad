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
