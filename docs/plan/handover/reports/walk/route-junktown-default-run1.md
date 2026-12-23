# Walk report: junktown, preset (none)

Map `junkent.map`, save `fo1in2/junktown`, profile fo1in2. Measurements only (UX §1.3 step 1); no pass mark on the data rows.

| Property | Value |
|---|---|
| Route completed | yes (78 of 78 legs) |
| Bounds violations (frames) | 0 |
| Stuck events | 0 (deflected 0, after release 0, settle timeouts 0) |
| Path requests | 237 attempts, 135 accepted (72.2% of decided), 0 refused, 52 rejected; candidate points turned down: blocked 222, bounds 588, unreachable 53, detour 1 |
| Release overshoot, hexes (min / median / max) | all 1 / 1 / 2 (n=23); walk 1 / 1 / 1 (n=15); run 1 / 1 / 2 (n=8) |
| Input-to-movement latency, ms (min / median / max) | from rest 32.4 / 33.3 / 133.3 (n=23); turn 18.7 / 66.7 / 283.3 (n=25) |
| Animation restarts per 20 hexes (steady legs) | 7.5 (45 restarts in 120 hexes) |
| Pose drops per 20 hexes (steady legs) | 8 (48 in 120 hexes, 45 after a re-issue: 7.5 per 20 hexes; all legs 103 events, 116 frames; reissue 97, path end 6, other 0; shown samples 3964 of 3980) |
| Camera steps per frame 0/1/2/3+ | 3853 / 110 / 0 / 0 (multi-step 0, centres 0, foreign 0) |
| Frame hitches (> 2x median 16.7 ms) | 0, worst 32.0 ms |
| Map changes | 0, left the hex map 0 (legs within 2 hexes of an exit grid: 0; nearest 15) |

Active walk values: `walk.lookahead_hexes` 4 `walk.detour_factor` 1.5 `walk.detour_add` 2 `walk.slide_deg` 60 `walk.reissue_deg` 20 `walk.reissue_remaining_hexes` 2 `walk.min_issue_ms` 120 `walk.run_on` 0.75 `walk.run_off` 0.65 `walk.always_run` 0 `walk.run_source` 0 `walk.reissue_hex_wait_ms` 600 `walk.blocked_retry_ms` 250.
