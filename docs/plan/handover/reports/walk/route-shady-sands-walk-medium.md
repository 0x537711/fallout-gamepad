# Walk report: shady-sands, preset walk-medium

Map `shadye.map`, save `fo1in2/shady-sands`, profile fo1in2. Measurements only (UX §1.3 step 1); no pass mark on the data rows.

| Property | Value |
|---|---|
| Route completed | yes (78 of 78 legs) |
| Bounds violations (frames) | 0 |
| Stuck events | 0 (deflected 0, after release 0, settle timeouts 0) |
| Path requests | 225 attempts, 180 accepted (92.3% of decided), 0 refused, 15 rejected; candidate points turned down: blocked 235, bounds 55, path_bounds 8, unreachable 47, detour 53 |
| Release overshoot, hexes (min / median / max) | all 1 / 1 / 2 (n=28); walk 1 / 1 / 2 (n=16); run 1 / 1 / 2 (n=12) |
| Input-to-movement latency, ms (min / median / max) | from rest 33.3 / 33.3 / 133.3 (n=28); turn 33.3 / 83.3 / 266.7 (n=20) |
| Animation restarts per 20 hexes (steady legs) | 7.45 (70 restarts in 188 hexes) |
| Frame hitches (> 2x median 16.7 ms) | 0, worst 17.0 ms |
| Map changes | 0, left the hex map 0 (legs within 2 hexes of an exit grid: 0; nearest -1) |

Active walk values: `walk.lookahead_hexes` 4 `walk.detour_factor` 1.5 `walk.detour_add` 2 `walk.slide_deg` 60 `walk.reissue_deg` 20 `walk.reissue_remaining_hexes` 2 `walk.min_issue_ms` 120 `walk.run_on` 0.75 `walk.run_off` 0.65 `walk.always_run` 0 `walk.reissue_hex_wait_ms` 600 `walk.blocked_retry_ms` 250.
