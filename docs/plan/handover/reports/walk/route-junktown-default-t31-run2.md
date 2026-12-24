# Walk report: junktown, preset (none)

Map `junkent.map`, save `fo1in2/junktown`, profile fo1in2. Measurements only (UX §1.3 step 1); no pass mark on the data rows.

| Property | Value |
|---|---|
| Route completed | yes (78 of 78 legs) |
| Bounds violations (frames) | 0 |
| Stuck events | 0 (deflected 0, after release 0, settle timeouts 0) |
| Path requests | 235 attempts, 142 accepted (75.1% of decided), 0 refused, 47 rejected; candidate points turned down: blocked 225, bounds 549, unreachable 49 |
| Release overshoot, hexes (min / median / max) | all 1 / 1 / 2 (n=25); walk 1 / 1 / 2 (n=19); run 1 / 1 / 1 (n=6) |
| Input-to-movement latency, ms (min / median / max) | from rest 33.3 / 33.3 / 133.3 (n=25); turn 16.7 / 66.7 / 233.3 (n=22) |
| Animation restarts per 20 hexes (steady legs) | 7.5 (48 restarts in 128 hexes) |
| Pose drops per 20 hexes (steady legs) | 7.97 (51 in 128 hexes, 48 after a re-issue: 7.5 per 20 hexes; all legs 109 events, 129 frames; reissue 102, path end 7, other 0; shown samples 4010 of 4010) |
| Camera steps per frame 0/1/2/3+ | 3891 / 118 / 0 / 0 (multi-step 0, centres 0, foreign 0) |
| Frame hitches (> 2x median 16.7 ms) | 0, worst 16.7 ms |
| Map changes | 0, left the hex map 0 (legs within 2 hexes of an exit grid: 0; nearest 14) |

Active walk values: `walk.lookahead_hexes` 4 `walk.detour_factor` 1.5 `walk.detour_add` 2 `walk.slide_deg` 60 `walk.reissue_deg` 20 `walk.reissue_remaining_hexes` 2 `walk.min_issue_ms` 120 `walk.run_on` 0.75 `walk.run_off` 0.65 `walk.always_run` 0 `walk.run_source` 0 `walk.reissue_hex_wait_ms` 600 `walk.seamless` 0 `walk.blocked_retry_ms` 250.
