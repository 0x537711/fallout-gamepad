# Walk report: shady-sands, preset walk-long

Map `shadye.map`, save `fo1in2/shady-sands`, profile fo1in2. Measurements only (UX §1.3 step 1); no pass mark on the data rows.

| Property | Value |
|---|---|
| Route completed | yes (78 of 78 legs) |
| Bounds violations (frames) | 0 |
| Stuck events | 0 (deflected 0, after release 0, settle timeouts 0) |
| Path requests | 156 attempts, 139 accepted (100.0% of decided), 0 refused, 0 rejected; candidate points turned down: blocked 103, bounds 160, path_bounds 12, detour 14 |
| Release overshoot, hexes (min / median / max) | all 1 / 1 / 2 (n=30); walk 1 / 1 / 2 (n=15); run 1 / 1 / 2 (n=15) |
| Input-to-movement latency, ms (min / median / max) | from rest 33.1 / 33.5 / 150.9 (n=30); turn 16.6 / 66.9 / 283.4 (n=18) |
| Animation restarts per 20 hexes (steady legs) | 4.98 (50 restarts in 201 hexes) |
| Frame hitches (> 2x median 16.7 ms) | 0, worst 21.0 ms |
| Map changes | 0, left the hex map 0 (legs within 2 hexes of an exit grid: 0; nearest -1) |

Active walk values: `walk.lookahead_hexes` 6 `walk.detour_factor` 1.5 `walk.detour_add` 2 `walk.slide_deg` 60 `walk.reissue_deg` 20 `walk.reissue_remaining_hexes` 3 `walk.min_issue_ms` 120 `walk.run_on` 0.75 `walk.run_off` 0.65 `walk.always_run` 0 `walk.reissue_hex_wait_ms` 600 `walk.blocked_retry_ms` 250.
