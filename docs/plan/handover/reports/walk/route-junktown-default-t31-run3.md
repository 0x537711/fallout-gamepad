# Walk report: junktown, preset (none)

Map `junkent.map`, save `fo1in2/junktown`, profile fo1in2. Measurements only (UX §1.3 step 1); no pass mark on the data rows.

| Property | Value |
|---|---|
| Route completed | yes (78 of 78 legs) |
| Bounds violations (frames) | 0 |
| Stuck events | 0 (deflected 0, after release 0, settle timeouts 0) |
| Path requests | 240 attempts, 141 accepted (71.9% of decided), 0 refused, 55 rejected; candidate points turned down: blocked 228, bounds 611, unreachable 44 |
| Release overshoot, hexes (min / median / max) | all 1 / 1 / 2 (n=24); walk 1 / 1 / 2 (n=15); run 1 / 1 / 2 (n=9) |
| Input-to-movement latency, ms (min / median / max) | from rest 33.3 / 33.3 / 133.3 (n=24); turn 16.7 / 66.7 / 266.7 (n=24) |
| Animation restarts per 20 hexes (steady legs) | 7.69 (45 restarts in 117 hexes) |
| Pose drops per 20 hexes (steady legs) | 8.21 (48 in 117 hexes, 45 after a re-issue: 7.69 per 20 hexes; all legs 109 events, 122 frames; reissue 103, path end 6, other 0; shown samples 3968 of 3968) |
| Camera steps per frame 0/1/2/3+ | 3856 / 111 / 0 / 0 (multi-step 0, centres 0, foreign 0) |
| Frame hitches (> 2x median 16.7 ms) | 0, worst 16.7 ms |
| Map changes | 0, left the hex map 0 (legs within 2 hexes of an exit grid: 0; nearest 15) |

Active walk values: `walk.lookahead_hexes` 4 `walk.detour_factor` 1.5 `walk.detour_add` 2 `walk.slide_deg` 60 `walk.reissue_deg` 20 `walk.reissue_remaining_hexes` 2 `walk.min_issue_ms` 120 `walk.run_on` 0.75 `walk.run_off` 0.65 `walk.always_run` 0 `walk.run_source` 0 `walk.reissue_hex_wait_ms` 600 `walk.seamless` 0 `walk.blocked_retry_ms` 250.
