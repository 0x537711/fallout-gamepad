# Walk report: junktown, preset (none)

Map `junkent.map`, save `fo1in2/junktown`, profile fo1in2. Measurements only (UX §1.3 step 1); no pass mark on the data rows.

| Property | Value |
|---|---|
| Route completed | yes (78 of 78 legs) |
| Bounds violations (frames) | 0 |
| Stuck events | 0 (deflected 0, after release 0, settle timeouts 0) |
| Path requests | 237 attempts, 144 accepted (76.2% of decided), 0 refused, 45 rejected; candidate points turned down: blocked 245, bounds 512, unreachable 56 |
| Release overshoot, hexes (min / median / max) | all 1 / 1 / 2 (n=25); walk 1 / 1 / 2 (n=14); run 1 / 1 / 2 (n=11) |
| Input-to-movement latency, ms (min / median / max) | from rest 31.6 / 33.3 / 133.3 (n=25); turn 16.7 / 83.3 / 266.7 (n=23) |
| Animation restarts per 20 hexes (steady legs) | 7.12 (47 restarts in 132 hexes) |
| Pose drops per 20 hexes (steady legs) | 7.42 (49 in 132 hexes, 46 after a re-issue: 6.97 per 20 hexes; all legs 107 events, 122 frames; reissue 101, path end 6, other 0; shown samples 3992 of 3996) |
| Camera steps per frame 0/1/2/3+ | 3871 / 120 / 0 / 0 (multi-step 0, centres 0, foreign 0) |
| Frame hitches (> 2x median 16.7 ms) | 0, worst 30.0 ms |
| Map changes | 0, left the hex map 0 (legs within 2 hexes of an exit grid: 0; nearest 15) |

Active walk values: `walk.lookahead_hexes` 4 `walk.detour_factor` 1.5 `walk.detour_add` 2 `walk.slide_deg` 60 `walk.reissue_deg` 20 `walk.reissue_remaining_hexes` 2 `walk.min_issue_ms` 120 `walk.run_on` 0.75 `walk.run_off` 0.65 `walk.always_run` 0 `walk.run_source` 0 `walk.reissue_hex_wait_ms` 600 `walk.blocked_retry_ms` 250.
