# Walk report: arroyo-village, preset (none)

Map `arvillag.map`, save `fo2/arroyo-village`, profile fo2. Measurements only (UX §1.3 step 1); no pass mark on the data rows.

| Property | Value |
|---|---|
| Route completed | yes (78 of 78 legs) |
| Bounds violations (frames) | 0 |
| Stuck events | 0 (deflected 0, after release 0, settle timeouts 0) |
| Path requests | 213 attempts, 189 accepted (95.9% of decided), 0 refused, 8 rejected; candidate points turned down: blocked 71, bounds 2, path_bounds 78, unreachable 3, detour 14, query_budget 36 |
| Release overshoot, hexes (min / median / max) | all 1 / 1 / 2 (n=29); walk 1 / 1 / 2 (n=16); run 1 / 1 / 2 (n=13) |
| Input-to-movement latency, ms (min / median / max) | from rest 33.3 / 33.3 / 333.3 (n=29); turn 16.7 / 66.7 / 200 (n=18) |
| Animation restarts per 20 hexes (steady legs) | 9.36 (95 restarts in 203 hexes) |
| Pose drops per 20 hexes (steady legs) | 9.46 (96 in 203 hexes, 94 after a re-issue: 9.26 per 20 hexes; all legs 157 events, 162 frames; reissue 155, path end 2, other 0; shown samples 3987 of 3987) |
| Camera steps per frame 0/1/2/3+ | 3852 / 133 / 0 / 1 (multi-step 1, centres 0, foreign 0) |
| Frame hitches (> 2x median 16.7 ms) | 0, worst 18.9 ms |
| Map changes | 0, left the hex map 0 (legs within 2 hexes of an exit grid: 1; nearest 2) |

Active walk values: `walk.lookahead_hexes` 4 `walk.detour_factor` 1.5 `walk.detour_add` 2 `walk.slide_deg` 60 `walk.reissue_deg` 20 `walk.reissue_remaining_hexes` 2 `walk.min_issue_ms` 120 `walk.run_on` 0.75 `walk.run_off` 0.65 `walk.always_run` 0 `walk.run_source` 0 `walk.reissue_hex_wait_ms` 600 `walk.seamless` 0 `walk.blocked_retry_ms` 250.
