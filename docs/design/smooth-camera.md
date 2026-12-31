# Smooth camera (sub-tile scrolling) — design

Status: approved by the owner, 2026-12-31.

## Why

When the player walks with the stick and the camera follows, the view jumps in whole engine scroll
steps (32 px across, 24 px down). On screen that reads as a jerky camera. The owner wants the follow
camera, and the other pad camera motions, to move smoothly in pixels.

Two causes, both have to go:

1. **Step quantisation.** The engine can only place the view on its tile grid. The finest centre
   steps are 32x0, 0x24 and the 16x12 hex diagonal (`tile.cc:tileToScreenXY:775-812`). Our camera
   (`src/world/camera.cc`, `kStepX/kStepY` at :31-32) issues `FGP_CMD_SCROLL_MAP` in those steps, and
   its "ease" (`ease_steps`, :679-692) just spreads whole steps over time.
2. **The player's on-screen position updates at about 10 Hz.** `player_x/y` = tile centre +
   `gDude->x/y` (`gamepad_walk.cc:134`). The walk animation advances one FRM frame every
   `1000/fps` ms (`animation.cc:_object_animate`, FRM fps 10 by default). A camera locked to it judders
   at 10 Hz even with pixel scrolling.

## Goals

- The pad's follow, return, recentre and look-pan motions move the map view in whole pixels at the
  update rate (60 Hz), with no 32/24 px jumps.
- Every feel parameter is a tunable in `data/tunables.json`. The owner sets the values by playing.
- Mouse, keyboard, scripts, Home, dialog centring and map loads behave exactly as today.
- At rest the view sits on a position vanilla can produce (residual 0).
- This replaces the earlier condition (`research/comparison-cwwkeeler-pr879.md:442`: a pad-only
  offset that leaves `tileSetCenter` and the mouse path byte-identical). #949 edits `tileSetCenter`,
  `mapScroll` and `mapEdgeComputeVisibleArea` for every caller, so that condition can't hold.
  The new condition: with residual 0, which is always the case unless the pad moved the view, every
  non-pad path produces the same view, the same picking and the same redraws as today.
- Small, reviewable engine change. Camera logic stays in the library.

## Non-goals

- Motion at the present rate above 60 Hz (needs an overscan buffer; possible later).
- Smooth scrolling for the mouse and keyboard. #949's ini option for it (`[screen] smooth_scroll`)
  is not ported (see "Port #949").
- Changing scroll limits, scroll blockers, EDG bounds or any other game rule.
- Smoothing the world map (`FGP_CMD_WORLDMAP_SCROLL` is already in pixels).

## Anti-goals (failure even if it "works")

- The view coming to rest off the vanilla grid, or a non-pad scroll that starts from a stale residual.
- Picking, the mouse cursor or overlay positions disagreeing with what's drawn.
- The view showing anything vanilla's limits would not (going past a scroll blocker or map edge).
- The camera reversing or overshooting on its own.

## Approaches considered

| | What | Verdict |
|---|---|---|
| A | Own engine patch: pixel residual in the map origin (`_tile_offx/_tile_offy/_square_offx/_square_offy`), easing in the library | Works, but we'd write and carry the renderer part ourselves |
| B | Offset applied when compositing the map window, oversized overscan buffer | Several hundred engine lines (buffer pitch, margin drawing, mouse-to-map helper at ~5 sites). Rejected |
| C | Upstream PR #949 as is: engine eases each 32/24 step at fixed speeds | Fixed speeds (~970 px/s while stepping, 10/s ease with a 200 px/s floor) aren't tunable. The library can only ask for whole steps, so following surges and stops. Rejected alone |
| **A+C (chosen by the owner)** | **#949 as the engine base, plus a small hook that lets the library drive the residual** | **Uses #949's residual and strip redraw (already reviewed upstream). The library owns speed and easing. If upstream merges #949, our engine change shrinks to the hook** |

## Engine (fork branch `dev/smooth-camera`)

### 1. Port #949

- Source: `refs/pull/949/head` of `fallout2-ce/fallout2-ce` (fetched locally as `pr949`, 5 commits
  on `f76703db`). Our fork's history isn't related to upstream's (squashed), so apply the PR diff
  as a patch.
- **Port only the rendering core** (decision: AGENTS.md "never change the original game's behaviour"):
  - Ported: `tile.cc`, `tile.h`, `scheduler.cc/.h` (frame callback) and `map_edge.cc` (the
    visible-area fix). `git apply --3way` applies these cleanly. None of #949's `map.cc` hunks is
    ported: they all sit inside `mapScroll`, which stays vanilla. The engine adds its own
    `// FORK:` full-refresh condition to `mapScroll` (see the hook section).
  - Not ported:
    - the `smooth_scroll` setting (`settings.cc/.h`, README, `fallout2.cfg`);
    - the `mapScroll` smooth branch and `tileSmoothScrollCanStep` use;
    - held-arrow polling (`game.cc`);
    - the `keyboardLookupLogicalKey` refactor (`kb.cc/.h`);
    - the unconditional `keyboardReset()` on `SDL_WINDOWEVENT_FOCUS_LOST` (`input.cc` ~1092), which
      would change keyboard behaviour for everyone and conflicts with our run-in-background code.
  - `tileSmoothScrollIsEnabled()` returns false (no setting), so nothing outside the pad hook ever
    passes `TILE_SET_CENTER_FLAG_SMOOTH`.
  - Cost: if upstream merges #949, the rebase has to take in the parts we left out. They're
    independent of the core, so it should be mechanical.
- One commit, authorship credited to the PR author. Commit message names the PR, the upstream
  commit ids and the hunks left out.
- Still registered at the default even unused: the decay ticker and the scheduler frame callback.
  With residual 0 they return at once.
- What it gives us:
  - `gTileSmoothX/Y`, a float residual added to the four origin values in `tileSetCenter`. Every
    conversion (mouse picking, `tileFromScreenXY`, `objectGetRect`, floaters, stencil, our
    `query_tile`/`screen_to_tile`/sprite rects) reads that origin, so it stays consistent with what's
    drawn.
  - `TILE_SET_CENTER_FLAG_SMOOTH`: the centre jump goes into the residual, so the view doesn't move.
    Any other `tileSetCenter` call zeroes the residual (loads, teleports, elevation, Home, dialog).
  - `tileSmoothScrollShiftWindow`: memmove the iso buffer and render only the exposed strips plus the
    two screen-anchored cursor objects.
  - The `mapEdgeComputeVisibleArea` fix for EDG.
  - A decay ticker (`tickersAdd` and `scheduler.addFrameCallback`) that moves the residual to 0.

### 2. Hook for the library (new, on top of #949, ~40 lines in `tile.cc/.h`)

- `void tileSmoothScrollSetExternal(bool)`: while external, the decay ticker leaves the residual
  alone.
- `void tileSmoothScrollShift(int dx, int dy)`: move the view by (dx, dy) screen px. Subtract from
  the residual, re-apply the origin, then `tileSmoothScrollShiftWindow`.
- `void tileSmoothScrollGetOffset(int*, int*)` already exists.
- External mode ends when a non-SMOOTH `tileSetCenter` succeeds and zeroes the residual (mouse,
  keyboard, Home, scripts, loads). A refused call (mouse resting at a blocked edge) changes nothing:
  the residual and external mode stay, so #949's decay never glides a pad residual away.
- **Mouse or keyboard scroll while a pad residual is non-zero** (during settle, or always with
  `camera.settle_ms = 0`): `mapScroll` copies the buffer by exactly 32/24 px and redraws only the
  exposed strip (`map.cc:670-720`). The real view moved by step + residual, so the image would be off
  from picking. Fix, one condition in `mapScroll`: if the residual was non-zero before
  `tileSetCenter`, do a full `tileWindowRefresh()` instead of the copy. The view snaps by the residual
  (≤ 16/12 px) to the vanilla grid. With residual 0 the path is unchanged.

### 3. Adapter (`src/gamepad/gamepad_camera.cc`, `gamepad_queries.cc`, `gamepad_walk.cc`)

- New command `FGP_CMD_SCROLL_PX` (arg = dx, arg2 = dy, screen px; positive x moves the view right,
  positive y moves it down, the same sense as `SCROLL_MAP`):
  1. Enter external mode.
  2. **Strict limits (invariant):** the view is always between the current grid position and an
     adjacent grid position the engine has already accepted. Before the view moves past its grid
     position in a direction, take the whole step that way first, through the existing `scrollStep`
     (all vanilla limits, EDG side effects as vanilla) with `TILE_SET_CENTER_FLAG_SMOOTH`, so the step
     is view-neutral (the residual takes up the full step). The shift then glides into it. On
     a reversal the view is already inside an accepted step and needs no engine call until it
     crosses the grid position the other way.
  3. If the step is refused (limit, blocker, EDG), clamp the move on that axis at the grid position.
     The view stops exactly where vanilla would and never shows anything past it. The other axis
     still moves, which slides along a blocked edge as `scrollStep` does today.
  4. Shift by the allowed (dx, dy). The shift is collected per command and applied with one
     `tileSmoothScrollShift`; it is flushed early when the pending shift passes 1024 px on an axis,
     so a very large move keeps the real residual far from tile.cc's maximum.
  5. **Normalise onto O:** per axis the view lies on the segment between the centre's grid position
     G and the previous centre O (both accepted). When a command leaves the view exactly on O, and
     O came from a step on that same axis (a whole step away), step the centre onto O with a
     view-neutral SMOOTH step, so the centre tile is the view's grid position and the residual on
     that axis is 0 (the library's settle and the next vanilla scroll rely on it). An O made by the
     other axis' step (an EDG alignment jump, less than a step) bounds the segment but is never
     stepped onto. x is looked at again after a y normalise (a y step can jump x at an EDG edge).
     A refused normalise (scroll limiting moves with the dude) leaves the whole-step residual and
     is retried on every command while the view rests there (counted `px_normalise_refused`).
  6. `gameMouseObjectsHide()` as `SCROLL_MAP` does today. No full `tileWindowRefresh`; the shift
     redraws the strips. (An EDG boundary step does its own full refresh, as vanilla does.)
  7. Returns 1 if the view moved at all, 0 if it didn't move (fully blocked). A command that
     returns 0 can still change the centre tile (a normalise onto O; the view itself stays).
- The request is clamped to ±4096 px per axis (keeps `abs()` defined; real moves are a few px).
- The residual stays within a step plus the largest EDG alignment offset per axis; a residual
  past that is counted (`px_residual_over`) and logged, not asserted.
- Allowed phases and gating: same as `SCROLL_MAP` (WORLD, COMBAT_TURN, COMBAT_WAIT; during enemy
  turns only while `gmouse_scrolling_is_enabled()`, `gamepad_queries.cc:434-447`).
- `SCROLL_MAP` and `CENTER_ON` keep their behaviour. `SCROLL_MAP` doesn't pass SMOOTH, so it zeroes
  the residual. That's correct for the step fallback.
- `host_state`: fill `map_offset_x/y` from `tileSmoothScrollGetOffset` (rounded residual, screen px).
- `query_int("camera.scroll_px")` answers 1.

## Library API (API version 5 → 6)

Appended per the versioning rules (`include/fallout_gamepad/fallout_gamepad.h:72-97`):

- `FGP_CMD_SCROLL_PX` appended to the command enum. Documented as "move the map view by
  (arg, arg2) screen px; the host may take less at scroll limits; returns 0 when nothing moved".
- `fgp_host_state.map_offset_x`, `map_offset_y`: "how far the view currently sits from the host's
  grid position for `camera_center_tile`, in screen px; 0 when the host has no sub-tile offset".
  Default 0 when the host doesn't write it (struct_size).
- Capability: `query_int "camera.scroll_px"`, asked once per map like `move.seamless`
  (`walk.cc:280-282`). No answer → today's whole-step camera, unchanged, with one log line.
- Host contract (stated at `FGP_CMD_SCROLL_PX` in the header): the grid step is 32 × 24 px in the
  camera's whole-step geometry (`SCROLL_MAP`); the move is applied synchronously inside `perform`
  (the next host_state shows it); a view resting on a grid position reports `map_offset` 0 with
  that position's centre tile (otherwise a later vanilla whole-step scroll starts from the wrong
  centre and jumps a step); `FGP_PF_MOVING` is set for the whole walk.

Portable by construction: a free-scrolling engine implements `SCROLL_PX` directly. A tile-grid engine
splits it into steps the way our adapter does.

## Library camera (`src/world/camera.{h,cc}`)

The state machine (follow / look / parked / return), the actions and the triggers stay. The change is
in how the view moves when the host supports `SCROLL_PX`. The step path stays as the fallback.

### View position

- `map_offset` is the residual as drawn: every world point appears at its grid position + `map_offset`
  (moving the view right by d makes `map_offset_x` drop by d).
- The fixed view centre on screen = `query_tile(camera_center_tile).xy − map_offset`, i.e. where the
  centre tile would be drawn with no residual. Replaces the centre-tile position in `read_view`
  (`camera.cc:283-305`). Without this, the centre tile and the player shift together and the camera
  never sees its sub-step progress.
- Subject offset = smoothed subject (screen px, as reported) − view centre. Both move with the
  residual, so the filter runs on a camera-free position (subject − view centre + accumulated camera
  motion) to avoid filtering the camera's own movement.

### Subject smoothing (fixes the 10 Hz stair)

- Low-pass the subject position (the player hot point, or the dest tile from `set_subject_tile`)
  with a critically damped filter. New tunable `camera.smooth_ms` (time constant; 0 = raw).
- Snap the filter on map change, `CENTER_ON` and teleports, i.e. when the subject jumps more than
  a screen-relative threshold (builder's call).

### Motion per state

- **Follow**: dead box as today (`camera.dead_box_w/h`), but continuous. When the smoothed subject
  is outside the box, the camera moves by exactly the overflow. No rounding up, so no overshoot. The
  camera moves at the player's own speed while pushing the box edge.
- **Settle to grid**: when the subject has been still for `camera.settle_delay_ms` and the camera has
  stopped, ease the residual to the nearest grid position that keeps the subject in the box, over
  `camera.settle_ms`. With a box under a step (`camera.dead_box_w` < 32 or `_h` < 24 at 640x480)
  there may be none: then the nearest grid position, and follow waits for the settle and holds
  after it (it would otherwise pull the view back off the grid). Parked (after LT) the settle takes
  the nearest grid position only, at most half a step per axis, wherever the subject is: LT
  released means the camera stays put. The view comes to rest at residual 0. `camera.settle_ms = 0` disables
  settling (the residual stays until something re-centres).
  - "Still" is the host's signal: the player tile, `FGP_PF_MOVING` and the combat destination tile
    unchanged. The reported point is not used for it: the idle animation (`_dude_fidget`) moves
    `player_x/y` by its per-frame offsets, by any amount, with the player standing.
  - Once on the grid the view holds: follow and the settle send nothing until the rest ends (new
    tile, walking, new destination), look, a return, a map change, `CENTER_ON`, or the view moves
    by something else (then it settles again). So at rest the subject may sit past the dead box by
    an idle excursion and the view stays on the grid.
  - A settle step refused at a map limit keeps that axis where it got and finishes the other; it is
    not retried until the subject moves, or a combat turn boundary (turn generation change, or the
    base switching between `combat.turn` and `combat.wait`) finds the view off the grid. The
    adapter refuses `SCROLL_PX` in enemy turns while the engine's own scrolling is off, so a settle
    that starts then is retried at the turn change. The boundary also forgets the refused follow
    directions.
  - The settle also waits for the subject filter to arrive (within 1 px of the reported point on
    both axes). A target picked on a lagging point would be pushed past the box by the rest of the
    filter's travel, and follow would then move the view back (a reversal).
  - The view moved by something else (mouse or keyboard scroll) during a settle or the hold: the
    settle starts again once the view has been still for `camera.settle_delay_ms`, so the view
    never rests off the grid and a mouse that keeps scrolling is never fought.
  - Hosts should set `FGP_PF_MOVING` for the whole walk; without it rest falls back to the player
    tile alone.
- **Look / pan**: the existing float accumulators (`acc_x/acc_y`) are sent as px each tick, with no
  whole-step extraction. On LT release the camera parks as today. The settle runs at rest (nearest
  grid position only, see above).
- **Return**: ease the px offset to centre over `camera.recenter_ms` with an ease-in-out curve,
  instead of spreading steps. The end condition becomes "within 1 px". Keep the second-ease-time
  guard against blocked ends.
- **Tap recentre / turn recentre**: today these are a `CENTER_ON` cut. With `SCROLL_PX` they use the
  return ease (`recenter_ms`; 0 = cut via `CENTER_ON`). An ease that ends short (a refused
  `SCROLL_PX`, or the guard time-out with the player still outside the view) falls back to the
  `CENTER_ON` cut, so tap LT always brings the player on screen.
- **Refusals**: a `SCROLL_PX` that returns 0 is treated like a refused `SCROLL_MAP` today (follow
  records the blocked pair, return falls back to follow, look clears its accumulators). A partial
  move is not a refusal. The camera re-reads its position from host_state next tick.
- **Per-tick cap**: no limit on px per tick beyond the motion itself; the trace checks it.

### Tunables (`data/tunables.json`)

New, all feel values for the owner to set by playing (starting values only, not verdicts):

| Key | Starting value | Range | Meaning |
|---|---|---|---|
| `camera.smooth_ms` | 120 | 0–400 | subject filter time constant |
| `camera.settle_delay_ms` | 250 | 0–2000 | stillness before settling to the grid |
| `camera.settle_ms` | 300 | 0–1000 | settle ease time, 0 = never settle |

`camera.recenter_ms`, the dead box and `camera.pan_speed` keep their meaning.

## Overlay and other modules

- Positions all come from the host (`query_tile`, `player_x/y`, `enum_objects`), which reads the
  shifted origin, so walk, focus, select, dest and pointer stay consistent. Overlay items are built in
  `fgp_tick` before the safe point scrolls, so they lag one update. That's already true today; the
  error drops from 32 px once in a while to a few px per frame.
- The `2*centre.y` view-height guess (`camera.cc:292`, `walk.cc:336`, `dest.cc:371`) is off by at
  most half a step under a residual. Leave it; a shared view helper is a separate cleanup.

## Verification (objective mechanics only)

- **Unit tests** (`tests/test_camera.cc`): extend `CamRig` with a `SCROLL_PX` model (residual,
  whole steps, refusal at a configurable limit, `map_offset` reporting). Cases:
  - follow with no overshoot
  - stopping settles to residual 0
  - return ends within 1 px
  - pan in px
  - refusal at a limit clamps and reports 0
  - capability absent → step behaviour byte-identical to today (the existing 14 cases must still pass
    unchanged)
  - filter snap on teleport
- **Trace** (`src/harness/trace.cc:163-189`): add a px histogram of camera motion per frame, max
  px/frame, direction reversals per axis while following, and "residual 0 within N ms of rest".
  Keep the existing step bins for the fallback.
- **Engine check (strict limits):** at every update, the view never lies beyond the last grid
  position `tileSetCenter` accepted in the direction of travel. Log the centre tile and residual in the
  adapter trace and assert it at scroll blockers and EDG bounds.
- **Live runs** through `tools/fo-dev-run` (muted): `harness-scripts/fo2/k01-camera-trace.fgps`
  plus a new script that:
  - walks a long straight and a diagonal line
  - stops, then checks residual 0 within settle time
  - mouse edge-scroll and Home after pad motion, including mid-settle with a non-zero residual
    (residual 0 afterwards, vanilla stepping, a screenshot plus a hover-pick check that the drawn
    image and picking agree)
  - goes through a map exit and an elevation change
  - covers an enemy turn
  - covers a scroll blocker in FO2 and an EDG map in FO1in2 (no view past vanilla limits: compare
    the centre tile and offset against vanilla-reachable bounds)
- **Cost**: record update time while the camera moves (T1.1 `frames.presented`, plus an update-time
  probe if none exists) at 640x480 and the largest resolution on this machine.
- Before pushing library code: `tools/check-format.sh --fix`, `tools/check-format.sh`, `ci` and
  `asan` presets; CI green after push.
- The feel itself goes to the owner to play, with the tunables listed.

## Landing order

1. Library: API 6, camera px path, tests, trace (works against hosts without the capability, so safe
   alone). Push to `main`.
2. Engine `dev/smooth-camera`: #949 port commit, hook commit, adapter commit, pin the library commit.
   Push the branch to `origin`, never `upstream`.
3. Docs:
   - `docs/design/architecture.md` §3.9 and risk 9
   - `docs/design/ux-spec.md` camera rules
   - the decision note at `research/comparison-cwwkeeler-pr879.md:442` (the owner revisited "not
     worth it now")
   - feature inventory

## Left to the builder

- Filter form (critically damped spring vs. two-pole low-pass) and the teleport threshold.
- Whether `tileSmoothScrollShift` takes float or int (library sends ints; keep int unless rounding
  drift shows up in tests).
- The exact settle target when several grid positions keep the subject in the box (nearest wins).
- Splitting the `map.cc` hunks of #949 into ported (visible area, refresh) and left out (the
  `mapScroll` smooth branch).

## Risks

- **#949 is unmerged.** If upstream changes it before merging, rebase our hook onto the merged form
  and take in the hunks we left out. If it never merges, we carry the core (~300 lines), most of it
  upstream-reviewed.
- **Strip redraw edge cases** (EDG clipped areas, transparent floor, the two `tile == -1` cursor
  objects). #949 handles the known ones. Live runs on EDG maps check the rest.
- **Object table parity under an arbitrary residual** (`_obj_render_pre_roof:819`). EDG already
  renders off-grid origins in production, so this is expected to be fine. A visual check is in the
  live runs.
