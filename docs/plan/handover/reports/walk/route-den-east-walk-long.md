# Walk report: den-east, preset walk-long

Map `denbus1.map`, save `fo2/den-east`, profile fo2. Measurements only (UX §1.3 step 1); no pass mark on the data rows.

| Property | Value |
|---|---|
| Route completed | yes (78 of 78 legs) |
| Bounds violations (frames) | 0 |
| Stuck events | 0 (deflected 0, after release 0, settle timeouts 0) |
| Path requests | 170 attempts, 113 accepted (74.3% of decided), 0 refused, 39 rejected; candidate points turned down: blocked 165, bounds 198, path_bounds 253, unreachable 3, detour 121, query_budget 124 |
| Release overshoot, hexes (min / median / max) | all 1 / 1 / 2 (n=26); walk 1 / 1 / 1 (n=17); run 1 / 1 / 2 (n=9) |
| Input-to-movement latency, ms (min / median / max) | from rest 33.3 / 33.3 / 133.3 (n=26); turn 16.7 / 50 / 333.4 (n=22) |
| Animation restarts per 20 hexes (steady legs) | 4.86 (35 restarts in 144 hexes) |
| Frame hitches (> 2x median 16.7 ms) | 0, worst 16.9 ms |
| Map changes | 0, left the hex map 0 (legs within 2 hexes of an exit grid: 0; nearest 8) |

Active walk values: `walk.lookahead_hexes` 6 `walk.detour_factor` 1.5 `walk.detour_add` 2 `walk.slide_deg` 60 `walk.reissue_deg` 20 `walk.reissue_remaining_hexes` 3 `walk.min_issue_ms` 120 `walk.run_on` 0.75 `walk.run_off` 0.65 `walk.always_run` 0 `walk.reissue_hex_wait_ms` 600 `walk.blocked_retry_ms` 250.
