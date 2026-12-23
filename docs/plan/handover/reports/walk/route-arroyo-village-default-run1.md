# Walk report: arroyo-village, preset (none)

Map `arvillag.map`, save `fo2/arroyo-village`, profile fo2. Measurements only (UX §1.3 step 1); no pass mark on the data rows.

| Property | Value |
|---|---|
| Route completed | yes (78 of 78 legs) |
| Bounds violations (frames) | 0 |
| Stuck events | 0 (deflected 0, after release 0, settle timeouts 0) |
| Path requests | 215 attempts, 175 accepted (95.1% of decided), 0 refused, 9 rejected; candidate points turned down: blocked 100, bounds 1, path_bounds 109, unreachable 7, detour 19, query_budget 46 |
| Release overshoot, hexes (min / median / max) | all 1 / 1 / 2 (n=29); walk 1 / 1 / 2 (n=17); run 1 / 1 / 2 (n=12) |
| Input-to-movement latency, ms (min / median / max) | from rest 25.5 / 33.3 / 850 (n=29); turn 15.9 / 83.3 / 266.7 (n=19) |
| Animation restarts per 20 hexes (steady legs) | 8.73 (86 restarts in 197 hexes) |
| Pose drops per 20 hexes (steady legs) | 9.04 (89 in 197 hexes, 84 after a re-issue: 8.53 per 20 hexes; all legs 143 events, 163 frames; reissue 136, path end 7, other 0; shown samples 3953 of 3960) |
| Camera steps per frame 0/1/2/3+ | 3830 / 121 / 0 / 1 (multi-step 1, centres 0, foreign 0) |
| Frame hitches (> 2x median 16.7 ms) | 0, worst 30.5 ms |
| Map changes | 0, left the hex map 0 (legs within 2 hexes of an exit grid: 1; nearest 2) |

Active walk values: `walk.lookahead_hexes` 4 `walk.detour_factor` 1.5 `walk.detour_add` 2 `walk.slide_deg` 60 `walk.reissue_deg` 20 `walk.reissue_remaining_hexes` 2 `walk.min_issue_ms` 120 `walk.run_on` 0.75 `walk.run_off` 0.65 `walk.always_run` 0 `walk.run_source` 0 `walk.reissue_hex_wait_ms` 600 `walk.blocked_retry_ms` 250.
