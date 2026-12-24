# Walk report: arroyo-village, preset walk-seamless

Map `arvillag.map`, save `fo2/arroyo-village`, profile fo2. Measurements only (UX §1.3 step 1); no pass mark on the data rows.

| Property | Value |
|---|---|
| Route completed | yes (78 of 78 legs) |
| Bounds violations (frames) | 0 |
| Stuck events | 0 (deflected 0, after release 0, settle timeouts 0) |
| Path requests | 219 attempts, 171 accepted (94.5% of decided), 0 refused, 10 rejected; candidate points turned down: blocked 291, unreachable 5, detour 145 |
| Release overshoot, hexes (min / median / max) | all 0 / 1 / 2 (n=28); walk 0 / 1 / 1 (n=15); run 0 / 1 / 2 (n=13) |
| Input-to-movement latency, ms (min / median / max) | from rest 33.3 / 33.3 / 366.7 (n=28); turn 16.7 / 83.3 / 283.3 (n=20) |
| Animation restarts per 20 hexes (steady legs) | 6.96 (63 restarts in 181 hexes) |
| Pose drops per 20 hexes (steady legs) | 2.32 (21 in 181 hexes, 0 after a re-issue: 0 per 20 hexes; all legs 21 events, 100 frames; reissue 0, path end 21, other 0; shown samples 3873 of 3873) |
| Camera steps per frame 0/1/2/3+ | 3752 / 120 / 0 / 0 (multi-step 0, centres 0, foreign 0) |
| Frame hitches (> 2x median 16.7 ms) | 0, worst 17.0 ms |
| Map changes | 0, left the hex map 0 (legs within 2 hexes of an exit grid: 0; nearest 20) |

Active walk values: `walk.lookahead_hexes` 4 `walk.detour_factor` 1.5 `walk.detour_add` 2 `walk.slide_deg` 60 `walk.reissue_deg` 20 `walk.reissue_remaining_hexes` 2 `walk.min_issue_ms` 120 `walk.run_on` 0.75 `walk.run_off` 0.65 `walk.always_run` 0 `walk.run_source` 0 `walk.reissue_hex_wait_ms` 600 `walk.seamless` 1 `walk.blocked_retry_ms` 250.
