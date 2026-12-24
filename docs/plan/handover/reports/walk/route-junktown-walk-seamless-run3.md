# Walk report: junktown, preset walk-seamless

Map `junkent.map`, save `fo1in2/junktown`, profile fo1in2. Measurements only (UX §1.3 step 1); no pass mark on the data rows.

| Property | Value |
|---|---|
| Route completed | yes (78 of 78 legs) |
| Bounds violations (frames) | 0 |
| Stuck events | 0 (deflected 0, after release 0, settle timeouts 0) |
| Path requests | 227 attempts, 136 accepted (74.3% of decided), 0 refused, 47 rejected; candidate points turned down: blocked 236, bounds 564, unreachable 51 |
| Release overshoot, hexes (min / median / max) | all 0 / 1 / 2 (n=25); walk 0 / 1 / 1 (n=14); run 0 / 1 / 2 (n=11) |
| Input-to-movement latency, ms (min / median / max) | from rest 33.3 / 33.3 / 133.3 (n=25); turn 33.3 / 50 / 150 (n=23) |
| Animation restarts per 20 hexes (steady legs) | 7.66 (49 restarts in 128 hexes) |
| Pose drops per 20 hexes (steady legs) | 0.63 (4 in 128 hexes, 0 after a re-issue: 0 per 20 hexes; all legs 10 events, 33 frames; reissue 0, path end 10, other 0; shown samples 3910 of 3910) |
| Camera steps per frame 0/1/2/3+ | 3808 / 101 / 0 / 0 (multi-step 0, centres 0, foreign 0) |
| Frame hitches (> 2x median 16.7 ms) | 0, worst 18.1 ms |
| Map changes | 0, left the hex map 0 (legs within 2 hexes of an exit grid: 0; nearest 15) |

Active walk values: `walk.lookahead_hexes` 4 `walk.detour_factor` 1.5 `walk.detour_add` 2 `walk.slide_deg` 60 `walk.reissue_deg` 20 `walk.reissue_remaining_hexes` 2 `walk.min_issue_ms` 120 `walk.run_on` 0.75 `walk.run_off` 0.65 `walk.always_run` 0 `walk.run_source` 0 `walk.reissue_hex_wait_ms` 600 `walk.seamless` 1 `walk.blocked_retry_ms` 250.
