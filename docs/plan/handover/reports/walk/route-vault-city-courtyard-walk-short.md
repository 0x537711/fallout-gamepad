# Walk report: vault-city-courtyard, preset walk-short

Map `vctyctyd.map`, save `fo2/vault-city-courtyard`, profile fo2. Measurements only (UX §1.3 step 1); no pass mark on the data rows.

| Property | Value |
|---|---|
| Route completed | yes (78 of 78 legs) |
| Bounds violations (frames) | 0 |
| Stuck events | 0 (deflected 0, after release 0, settle timeouts 0) |
| Path requests | 223 attempts, 104 accepted (53.9% of decided), 0 refused, 89 rejected; candidate points turned down: blocked 209, bounds 351, path_bounds 203, detour 129 |
| Release overshoot, hexes (min / median / max) | all 1 / 1 / 2 (n=21); walk 1 / 1 / 2 (n=14); run 1 / 1 / 1 (n=7) |
| Input-to-movement latency, ms (min / median / max) | from rest 33.3 / 33.3 / 133.3 (n=22); turn 16.7 / 33.3 / 200 (n=22) |
| Animation restarts per 20 hexes (steady legs) | 7.17 (19 restarts in 53 hexes) |
| Frame hitches (> 2x median 16.7 ms) | 0, worst 28.1 ms |
| Map changes | 0, left the hex map 0 (legs within 2 hexes of an exit grid: 0; nearest 9) |

Active walk values: `walk.lookahead_hexes` 3 `walk.detour_factor` 1.5 `walk.detour_add` 2 `walk.slide_deg` 60 `walk.reissue_deg` 20 `walk.reissue_remaining_hexes` 1 `walk.min_issue_ms` 120 `walk.run_on` 0.75 `walk.run_off` 0.65 `walk.always_run` 0 `walk.reissue_hex_wait_ms` 600 `walk.blocked_retry_ms` 250.
