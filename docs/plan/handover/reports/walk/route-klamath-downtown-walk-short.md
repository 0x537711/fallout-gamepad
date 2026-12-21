# Walk report: klamath-downtown, preset walk-short

Map `kladwtwn.map`, save `fo2/klamath-downtown`, profile fo2. Measurements only (UX §1.3 step 1); no pass mark on the data rows.

| Property | Value |
|---|---|
| Route completed | yes (78 of 78 legs) |
| Bounds violations (frames) | 0 |
| Stuck events | 0 (deflected 0, after release 0, settle timeouts 0) |
| Path requests | 240 attempts, 147 accepted (75.0% of decided), 0 refused, 49 rejected; candidate points turned down: blocked 407, bounds 71, path_bounds 68, unreachable 73, detour 56 |
| Release overshoot, hexes (min / median / max) | all 1 / 1 / 2 (n=19); walk 1 / 1 / 1 (n=12); run 1 / 1 / 2 (n=7) |
| Input-to-movement latency, ms (min / median / max) | from rest 33.3 / 33.3 / 150 (n=20); turn 16.7 / 50 / 216.7 (n=27) |
| Animation restarts per 20 hexes (steady legs) | 8.03 (59 restarts in 147 hexes) |
| Frame hitches (> 2x median 16.7 ms) | 0, worst 16.8 ms |
| Map changes | 0, left the hex map 0 (legs within 2 hexes of an exit grid: 0; nearest 7) |

Active walk values: `walk.lookahead_hexes` 3 `walk.detour_factor` 1.5 `walk.detour_add` 2 `walk.slide_deg` 60 `walk.reissue_deg` 20 `walk.reissue_remaining_hexes` 1 `walk.min_issue_ms` 120 `walk.run_on` 0.75 `walk.run_off` 0.65 `walk.always_run` 0 `walk.reissue_hex_wait_ms` 600 `walk.blocked_retry_ms` 250.
