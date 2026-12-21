# Walk report: arroyo-village, preset walk-short

Map `arvillag.map`, save `fo2/arroyo-village`, profile fo2. Measurements only (UX §1.3 step 1); no pass mark on the data rows.

| Property | Value |
|---|---|
| Route completed | yes (78 of 78 legs) |
| Bounds violations (frames) | 0 |
| Stuck events | 0 (deflected 0, after release 0, settle timeouts 0) |
| Path requests | 209 attempts, 170 accepted (90.4% of decided), 0 refused, 18 rejected; candidate points turned down: blocked 206, bounds 16, path_bounds 21, unreachable 25, detour 10 |
| Release overshoot, hexes (min / median / max) | all 1 / 1 / 2 (n=28); walk 1 / 1 / 2 (n=15); run 1 / 1 / 2 (n=13) |
| Input-to-movement latency, ms (min / median / max) | from rest 33.3 / 33.3 / 150 (n=28); turn 16.7 / 66.7 / 216.7 (n=20) |
| Animation restarts per 20 hexes (steady legs) | 8.02 (73 restarts in 182 hexes) |
| Frame hitches (> 2x median 16.7 ms) | 0, worst 16.9 ms |
| Map changes | 0, left the hex map 0 (legs within 2 hexes of an exit grid: 0; nearest 8) |

Active walk values: `walk.lookahead_hexes` 3 `walk.detour_factor` 1.5 `walk.detour_add` 2 `walk.slide_deg` 60 `walk.reissue_deg` 20 `walk.reissue_remaining_hexes` 1 `walk.min_issue_ms` 120 `walk.run_on` 0.75 `walk.run_off` 0.65 `walk.always_run` 0 `walk.reissue_hex_wait_ms` 600 `walk.blocked_retry_ms` 250.
