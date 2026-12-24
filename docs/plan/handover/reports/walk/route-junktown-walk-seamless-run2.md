# Walk report: junktown, preset walk-seamless

Map `junkent.map`, save `fo1in2/junktown`, profile fo1in2. Measurements only (UX §1.3 step 1); no pass mark on the data rows.

| Property | Value |
|---|---|
| Route completed | yes (78 of 78 legs) |
| Bounds violations (frames) | 0 |
| Stuck events | 0 (deflected 0, after release 0, settle timeouts 0) |
| Path requests | 225 attempts, 138 accepted (76.7% of decided), 0 refused, 42 rejected; candidate points turned down: blocked 217, bounds 532, unreachable 42 |
| Release overshoot, hexes (min / median / max) | all 0 / 1 / 2 (n=26); walk 0 / 1 / 1 (n=15); run 1 / 1 / 2 (n=11) |
| Input-to-movement latency, ms (min / median / max) | from rest 33.3 / 33.3 / 133.3 (n=26); turn 16.7 / 33.3 / 216.7 (n=22) |
| Animation restarts per 20 hexes (steady legs) | 7.91 (53 restarts in 134 hexes) |
| Pose drops per 20 hexes (steady legs) | 0.45 (3 in 134 hexes, 0 after a re-issue: 0 per 20 hexes; all legs 7 events, 28 frames; reissue 0, path end 7, other 0; shown samples 3939 of 3939) |
| Camera steps per frame 0/1/2/3+ | 3835 / 103 / 0 / 0 (multi-step 0, centres 0, foreign 0) |
| Frame hitches (> 2x median 16.7 ms) | 0, worst 16.8 ms |
| Map changes | 0, left the hex map 0 (legs within 2 hexes of an exit grid: 0; nearest 15) |

Active walk values: `walk.lookahead_hexes` 4 `walk.detour_factor` 1.5 `walk.detour_add` 2 `walk.slide_deg` 60 `walk.reissue_deg` 20 `walk.reissue_remaining_hexes` 2 `walk.min_issue_ms` 120 `walk.run_on` 0.75 `walk.run_off` 0.65 `walk.always_run` 0 `walk.run_source` 0 `walk.reissue_hex_wait_ms` 600 `walk.seamless` 1 `walk.blocked_retry_ms` 250.
