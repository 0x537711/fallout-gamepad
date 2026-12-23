# Walk report: arroyo-village, preset (none)

Map `arvillag.map`, save `fo2/arroyo-village`, profile fo2. Measurements only (UX §1.3 step 1); no pass mark on the data rows.

| Property | Value |
|---|---|
| Route completed | yes (78 of 78 legs) |
| Bounds violations (frames) | 0 |
| Stuck events | 0 (deflected 0, after release 0, settle timeouts 0) |
| Path requests | 211 attempts, 189 accepted (95.9% of decided), 0 refused, 8 rejected; candidate points turned down: blocked 55, bounds 2, path_bounds 83, unreachable 5, detour 6, query_budget 35 |
| Release overshoot, hexes (min / median / max) | all 1 / 1 / 2 (n=29); walk 1 / 1 / 2 (n=15); run 1 / 1 / 2 (n=14) |
| Input-to-movement latency, ms (min / median / max) | from rest 32.5 / 33.3 / 333.3 (n=29); turn 16.7 / 66.7 / 250 (n=19) |
| Animation restarts per 20 hexes (steady legs) | 9.05 (91 restarts in 201 hexes) |
| Pose drops per 20 hexes (steady legs) | 9.35 (94 in 201 hexes, 90 after a re-issue: 8.96 per 20 hexes; all legs 156 events, 167 frames; reissue 151, path end 5, other 0; shown samples 4039 of 4039) |
| Camera steps per frame 0/1/2/3+ | 3908 / 129 / 0 / 1 (multi-step 1, centres 0, foreign 0) |
| Frame hitches (> 2x median 16.7 ms) | 0, worst 25.1 ms |
| Map changes | 0, left the hex map 0 (legs within 2 hexes of an exit grid: 1; nearest 2) |

Active walk values: `walk.lookahead_hexes` 4 `walk.detour_factor` 1.5 `walk.detour_add` 2 `walk.slide_deg` 60 `walk.reissue_deg` 20 `walk.reissue_remaining_hexes` 2 `walk.min_issue_ms` 120 `walk.run_on` 0.75 `walk.run_off` 0.65 `walk.always_run` 0 `walk.run_source` 0 `walk.reissue_hex_wait_ms` 600 `walk.blocked_retry_ms` 250.
