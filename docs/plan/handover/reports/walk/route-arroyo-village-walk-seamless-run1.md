# Walk report: arroyo-village, preset walk-seamless

Map `arvillag.map`, save `fo2/arroyo-village`, profile fo2. Measurements only (UX §1.3 step 1); no pass mark on the data rows.

| Property | Value |
|---|---|
| Route completed | yes (78 of 78 legs) |
| Bounds violations (frames) | 0 |
| Stuck events | 0 (deflected 0, after release 0, settle timeouts 0) |
| Path requests | 223 attempts, 138 accepted (75.8% of decided), 0 refused, 44 rejected; candidate points turned down: blocked 510, unreachable 297, detour 77 |
| Release overshoot, hexes (min / median / max) | all 0 / 1 / 2 (n=27); walk 0 / 1 / 2 (n=16); run 0 / 1 / 2 (n=11) |
| Input-to-movement latency, ms (min / median / max) | from rest 33.3 / 33.3 / 150 (n=28); turn 16.7 / 83.3 / 216.7 (n=20) |
| Animation restarts per 20 hexes (steady legs) | 5.34 (31 restarts in 116 hexes) |
| Pose drops per 20 hexes (steady legs) | 3.79 (22 in 116 hexes, 0 after a re-issue: 0 per 20 hexes; all legs 22 events, 101 frames; reissue 0, path end 22, other 0; shown samples 3927 of 3927) |
| Camera steps per frame 0/1/2/3+ | 3854 / 72 / 0 / 0 (multi-step 0, centres 0, foreign 0) |
| Frame hitches (> 2x median 16.7 ms) | 0, worst 18.5 ms |
| Map changes | 0, left the hex map 0 (legs within 2 hexes of an exit grid: 0; nearest -1) |

Active walk values: `walk.lookahead_hexes` 4 `walk.detour_factor` 1.5 `walk.detour_add` 2 `walk.slide_deg` 60 `walk.reissue_deg` 20 `walk.reissue_remaining_hexes` 2 `walk.min_issue_ms` 120 `walk.run_on` 0.75 `walk.run_off` 0.65 `walk.always_run` 0 `walk.run_source` 0 `walk.reissue_hex_wait_ms` 600 `walk.seamless` 1 `walk.blocked_retry_ms` 250.
