# Walk report: arroyo-village, preset (none)

Map `arvillag.map`, save `fo2/arroyo-village`, profile fo2. Measurements only (UX §1.3 step 1); no pass mark on the data rows.

| Property | Value |
|---|---|
| Route completed | yes (78 of 78 legs) |
| Bounds violations (frames) | 0 |
| Stuck events | 0 (deflected 0, after release 0, settle timeouts 0) |
| Path requests | 236 attempts, 168 accepted (88.4% of decided), 0 refused, 22 rejected; candidate points turned down: blocked 354, unreachable 40, detour 235 |
| Release overshoot, hexes (min / median / max) | all 1 / 1 / 2 (n=28); walk 1 / 1 / 2 (n=18); run 1 / 1 / 2 (n=10) |
| Input-to-movement latency, ms (min / median / max) | from rest 33.3 / 33.3 / 333.3 (n=29); turn 16.7 / 66.7 / 183.3 (n=18) |
| Animation restarts per 20 hexes (steady legs) | 6.59 (55 restarts in 167 hexes) |
| Pose drops per 20 hexes (steady legs) | 9.34 (78 in 167 hexes, 55 after a re-issue: 6.59 per 20 hexes; all legs 138 events, 214 frames; reissue 115, path end 23, other 0; shown samples 4032 of 4032) |
| Camera steps per frame 0/1/2/3+ | 3915 / 116 / 0 / 0 (multi-step 0, centres 0, foreign 0) |
| Frame hitches (> 2x median 16.7 ms) | 0, worst 18.8 ms |
| Map changes | 0, left the hex map 0 (legs within 2 hexes of an exit grid: 0; nearest 25) |

Active walk values: `walk.lookahead_hexes` 4 `walk.detour_factor` 1.5 `walk.detour_add` 2 `walk.slide_deg` 60 `walk.reissue_deg` 20 `walk.reissue_remaining_hexes` 2 `walk.min_issue_ms` 120 `walk.run_on` 0.75 `walk.run_off` 0.65 `walk.always_run` 0 `walk.run_source` 0 `walk.reissue_hex_wait_ms` 600 `walk.seamless` 0 `walk.blocked_retry_ms` 250.
