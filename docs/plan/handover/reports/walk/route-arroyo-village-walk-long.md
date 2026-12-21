# Walk report: arroyo-village, preset walk-long

Map `arvillag.map`, save `fo2/arroyo-village`, profile fo2. Measurements only (UX §1.3 step 1); no pass mark on the data rows.

| Property | Value |
|---|---|
| Route completed | yes (78 of 78 legs) |
| Bounds violations (frames) | 0 |
| Stuck events | 0 (deflected 0, after release 0, settle timeouts 0) |
| Path requests | 176 attempts, 137 accepted (99.3% of decided), 0 refused, 1 rejected; candidate points turned down: blocked 191, bounds 152, path_bounds 125, unreachable 18, detour 3 |
| Release overshoot, hexes (min / median / max) | all 1 / 1 / 2 (n=30); walk 1 / 1 / 1 (n=15); run 1 / 1 / 2 (n=15) |
| Input-to-movement latency, ms (min / median / max) | from rest 33.2 / 33.3 / 350 (n=30); turn 16.7 / 50 / 166.7 (n=18) |
| Animation restarts per 20 hexes (steady legs) | 5.27 (53 restarts in 201 hexes) |
| Frame hitches (> 2x median 16.7 ms) | 0, worst 17.2 ms |
| Map changes | 0, left the hex map 0 (legs within 2 hexes of an exit grid: 0; nearest 19) |

Active walk values: `walk.lookahead_hexes` 6 `walk.detour_factor` 1.5 `walk.detour_add` 2 `walk.slide_deg` 60 `walk.reissue_deg` 20 `walk.reissue_remaining_hexes` 3 `walk.min_issue_ms` 120 `walk.run_on` 0.75 `walk.run_off` 0.65 `walk.always_run` 0 `walk.reissue_hex_wait_ms` 600 `walk.blocked_retry_ms` 250.
