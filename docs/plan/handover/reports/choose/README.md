# Choosing audit, live (R02)

The five drill scenes (UX §8.4), audited live by `choose_audit` (architecture §6.7):

- 60 s with no input;
- stepping both ways;
- a 360° sweep per browse page;
- LB + point + release for every thing;
- highlight = A target on every poll;
- nothing but the label drawn while browsing.

Every gate passes on every scene. The scene dumps are committed in `scenes/<profile>/<scene>.json`;
the offline `choose-audit` ctest runs on them too. Scripts:
`harness-scripts/<profile>/r02-scene-<scene>.fgps`. Saves: `harness-scripts/saves.md`.

| Scene | Profile, map | Things | Browse pages | Pointed choices right | Focus changes in 60 s still |
|---|---|---|---|---|---|
| Sparse | fo2, Vault 15 entrance (`V15SENT.MAP`) | 5 | 1 | 5 / 5 | 0 |
| Row | fo1in2, Killian's store (`junkkill.map`) | 25 | 3 | 25 / 25 | 0 |
| Crowd | fo1in2, Gizmo's casino (`junkcsno.map`) | 30 | 3 | 30 / 30 | 0 |
| Stacked | fo1in2, Necropolis hotel (`hotel.map`) | 9 | 1 | 7 / 7 (7 things were on the page when LB first went down; the ghouls walk about) | 0 |
| Fight | fo1in2, Vault 13 cave, rats in combat (`v13ent.map`) | 13 | 2 | 13 / 13 | 0 |

## Notes

- **Scene stand-ins.** Stacked is the scanned map whose things lie closest together by direction;
  no map has the item-under-a-critter arrangement of UX §8.4. Row uses Killian's shelves and
  lockers, not a single row of 8.
- **Audit fixes, not module defects.** The first live runs failed the pointing gate on the
  three-page scenes, and once on the Stacked scene:
  - The audit's second page press came one poll after the first, so the two taps merged. Presses
    are now spaced.
  - A ghoul that walked off during its sweep is now a note, not a failure.
- **Module defect fixed.** The first live run found the A hint ("A <verb>") drawn while LB
  browses. A is ignored while browsing, so the hint is now hidden then.
