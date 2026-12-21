# Walk report: arroyo-village, preset walk-medium

Map `arvillag.map`, save `fo2/arroyo-village`, profile fo2. Measurements only (UX §1.3 step 1); no pass mark on the data rows.

| Property | Value |
|---|---|
| Route completed | yes (78 of 78 legs) |
| Bounds violations (frames) | 0 |
| Stuck events | 0 (deflected 0, after release 0, settle timeouts 0) |
| Path requests | 211 attempts, 148 accepted (78.3% of decided), 0 refused, 41 rejected; candidate points turned down: blocked 344, unreachable 42, detour 237 |
| Release overshoot, hexes (min / median / max) | all 1 / 1 / 2 (n=27); walk 1 / 1 / 2 (n=16); run 1 / 1 / 2 (n=11) |
| Input-to-movement latency, ms (min / median / max) | from rest 33.2 / 33.3 / 333.3 (n=28); turn 16.5 / 66.8 / 283.4 (n=20) |
| Animation restarts per 20 hexes (steady legs) | 7.37 (49 restarts in 133 hexes) |
| Frame hitches (> 2x median 16.7 ms) | 0, worst 17.2 ms |
| Map changes | 0, left the hex map 0 (legs within 2 hexes of an exit grid: 0; nearest 25) |

Active walk values: `walk.lookahead_hexes` 4 `walk.detour_factor` 1.5 `walk.detour_add` 2 `walk.slide_deg` 60 `walk.reissue_deg` 20 `walk.reissue_remaining_hexes` 2 `walk.min_issue_ms` 120 `walk.run_on` 0.75 `walk.run_off` 0.65 `walk.always_run` 0 `walk.reissue_hex_wait_ms` 600 `walk.blocked_retry_ms` 250.
