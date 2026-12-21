# Walk report: klamath-downtown, preset walk-medium

Map `kladwtwn.map`, save `fo2/klamath-downtown`, profile fo2. Measurements only (UX §1.3 step 1); no pass mark on the data rows.

| Property | Value |
|---|---|
| Route completed | yes (78 of 78 legs) |
| Bounds violations (frames) | 0 |
| Stuck events | 0 (deflected 0, after release 0, settle timeouts 0) |
| Path requests | 283 attempts, 162 accepted (84.4% of decided), 0 refused, 30 rejected; candidate points turned down: blocked 525, bounds 119, path_bounds 108, unreachable 118 |
| Release overshoot, hexes (min / median / max) | all 1 / 1 / 1 (n=24); walk 1 / 1 / 1 (n=14); run 1 / 1 / 1 (n=10) |
| Input-to-movement latency, ms (min / median / max) | from rest 33.3 / 33.3 / 150 (n=24); turn 33.3 / 50 / 283.3 (n=23) |
| Animation restarts per 20 hexes (steady legs) | 8.35 (71 restarts in 170 hexes) |
| Frame hitches (> 2x median 16.7 ms) | 0, worst 22.7 ms |
| Map changes | 0, left the hex map 0 (legs within 2 hexes of an exit grid: 0; nearest 7) |

Active walk values: `walk.lookahead_hexes` 4 `walk.detour_factor` 1.5 `walk.detour_add` 2 `walk.slide_deg` 60 `walk.reissue_deg` 20 `walk.reissue_remaining_hexes` 2 `walk.min_issue_ms` 120 `walk.run_on` 0.75 `walk.run_off` 0.65 `walk.always_run` 0 `walk.reissue_hex_wait_ms` 600 `walk.blocked_retry_ms` 250.
