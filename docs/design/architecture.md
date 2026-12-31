# fallout-gamepad — architecture

Status: design v5 (2026-12-19). Audience: implementation agents, the owner, and engine-fork maintainers. The behaviour authority is [`ux-spec.md`](ux-spec.md) (v4; the architect now owns both documents). Where this document and the UX spec disagree, **the UX spec wins** and this document gets fixed. The public header [`include/fallout_gamepad/fallout_gamepad.h`](../../include/fallout_gamepad/fallout_gamepad.h) is the authority on the API. The task backlog lives in [`../plan/tasks.md`](../plan/tasks.md).

Engine references point at `fallout2-ce/fallout2-ce` `18f44fa`, plus our `dev/run-in-background` (`a13b4adf`).

Clean-room rule: this library is original work. Engine source is read only to find hook points. The gamepad forks are known only through the behavioural notes in `research/`.

## Changelog

**v5 (2026-12-19)**: owner decisions A and B (UX v4 §9). Data and the bindings module were updated in `fede072`; no header change.

1. **One browse mode** replaces the two held selections: `select.browse` on hold LB (§3.7). Scope is every candidate on screen within `select.radius_hexes` of the player (0 = no limit, the default). Every candidate keeps its true screen bearing from the character; the closest bearing to the stick wins, the nearest among near-ties (`select.tie_deg`). (Until the browse-bearing fix, farther things in a crowded direction were spread to slots beside the nearest; that moved them off their real direction and is gone.) `select.near_radius_hexes`, `select.near` and `select.screen` are gone.
2. **The action wheel opens two ways** (§3.2, §3.14): **hold A** past `hold.action_wheel_ms` (300) with the **left** stick steering, or **hold RB** with the **right** stick. One wheel, same slots. Releasing the opening button picks; a centred release closes it with nothing done (`wheel.action_stay_open`, default off). **Tap RB does nothing**, so an under-length hold never acts. While the wheel is open the walk stick reads zero (stick-walk stops at the next hex), and after it closes both sticks are gated until neutral (`gesture::gate_ls`, `gate_rs`).
3. **Combat:** hold A / hold RB work the same on the player's turn, on the focused target, never on the destination hex. Not in `combat.wait`; not in `targeting.*` (A confirms there).
4. The **shortcuts wheel** (hold Menu) keeps either-stick steering and the stay-open rule (`wheel.stay_open`, `wheel.steer`).
5. **Stick-click rule** re-checked: L3 unbound everywhere; R3's dynamic rule now covers LT, LB (browse) and RB (wheel).
6. §9 split into decided (A, B), batch 4 (C, D) and data-only defaults. The `provisional` flags are gone except `combat.turn` (C) and `worldmap` (D).

**v4 (2026-12-19)**: aligned with UX spec v3 ("no cursor creep"). Appendix A items 17, 22, 31–33 are absorbed, and the four new owner questions (UX §9.7–9.10) are designed so their answers change data only; §9 says where that is not possible.

1. **The right-stick picker is gone** (v3 §3.7: cone, score, settle, resteer, same-direction stepping, pins, beam, every `pick.*` tunable). §3.7 is now **world focus**: one focused thing, set four ways:
   - **automatic focus** (the v3 ambient pick, unchanged rules)
   - **stepping** on D-pad ←/→ (`target.prev`/`target.next`): a frozen order, groups in combat, the "3 / 7" label
   - **held selection** (`select.near` on hold RB, `select.screen` on hold LB; merged into one browse mode on LB in v5): while the bumper is held the right stick maps to candidates by screen direction, with spreading into minimum slices, paging on the D-pad, a boundary margin and a release latch. It draws nothing but the normal highlight.
   - A thing chosen by stepping or a held selection is the **chosen focus**; it lapses by the UX rule.
2. **The right stick is idle in the world** unless LT (camera), RB/LB (held selection) or an open wheel claims it. Stick roles per context are data, and they drive the new **stick-click rule** (§3.3): a stick's click is never bound where that stick steers; the validator and the remapper refuse it, and R3 is ignored at run time while a held mode or wheel owns the right stick.
3. **Wheels** (formerly radials, §3.14): the **action wheel** on hold A and the **shortcuts wheel** on hold Menu. Either stick steers; released with nothing highlighted, the wheel stays open and A picks, B closes. The API keeps the name `radial` (`fgp_radial_item`, `FGP_CMD_RADIAL_PICK`) for ABI stability.
4. **Bindings** follow UX §2.3: View = Inventory, D-pad ↑ = swap hands, D-pad ↓ tap = attack mode and hold = Sneak, LT + LS = camera (UX v4.3; LT + RS before), LB/RB = tabs and regions on screens only.
5. **Combat destination steps hex by hex** (§3.10, replacing the continuous marker): the stick picks one of twelve screen directions, holding repeats at a rate that follows deflection, and the destination is **fenced into the hexes reachable with the AP left**, checked per step with `query_path`. It never selects a thing. It is shown with the **engine's own hex cursor** (`msef000.frm`) and AP number, placed through the pointer path. (The `dest.motion = glide` comparison mode was cut by the owner, 2026-12-19: hex steps only.) Use-on and attack targeting have **no marker** at all.
6. **World map has no marker** (§3.12): the left stick **steers the party** (a destination re-issued a short way ahead, stop on release); D-pad ←/→ step through known places; D-pad ↑/↓ walk the location list; settling on a place when stopping inside its circle; cruise is T2. The contingent fallback (a destination by map square) is designed, not built.
7. **Hex outline shape fixed** (§3.16): `FGP_DRAW_HEX_OUTLINE` is Fallout's own tile hexagon, pointy-top in a 32×16 box (the engine's `_tile_grid` art), not a generic flat-top hexagon. The destination itself uses the engine's hex cursor art, so the overlay outline is only for secondary marks.
8. **§2 replaces the v3 sketch** with a summary of the landed header (API version 1, v3.1 changes) and the list of what v4 needs from it. v4 needs **no header change**: every new feature uses existing callbacks, named queries or phase-specific command meanings.
9. **Harness** (§6.7): the picker audit becomes the **choosing-things audit** (stepping reach, pointing reach per page, highlight = target, no unprompted change, nothing drawn) and two drills (choose a thing, pick a verb).
10. **Telemetry** (§3.17) adds focus source, steps per choice, held-selection use and wheel use (A#33).
11. New §9: the owner questions and what each answer changes.

**v3 (2026-12-19)**: aligned with UX spec v2. Every Appendix A item (1–30) is absorbed, and the five resolved disagreements follow the UX spec.

1. **Exploration is stick-walk** (`world.walk`, new §3.8), built early behind a mechanical walk report. The owner accepted it on 2026-12-19 and it ships with its current values; the hold-RT path walk is dropped. The path query and the path-line widget serve the combat marker (§3.10, §3.11).
2. **Right-stick picker** (§3.7) replaces v2's `target_flick` and the "world focus" heuristic. It covers the cone with one widening, the distance-and-angle score, settle, lock-while-held, resteer, same-direction stepping, pins and the beam. The **ambient pick** adds a switch margin and time plus a press guard. **LB/RB cycling** is a distance-ordered ring. The same engine serves combat hostiles, use-on targets and world-map locations.
3. **Camera module** (§3.9): follow with a dead box, the **LT hold** (`camera.look`: LS pans and does not walk (UX v4.3), Survey), return on the subject's next move with an ease, **tap LT** to recentre or bring the marker home, and an off-screen arrow. There is no engine hook. The engine has no automatic follow, so the camera is driven by adapter scroll commands.
4. **Hex marker is continuous** (§3.10). Its position is sub-pixel, its speed follows deflection along the stick angle, and only what is drawn is quantised to a hex. The D-pad does not move it. In use-on targeting, the left stick is the marker immediately. There is no six-direction stepping.
5. Bindings follow UX §2. Changes:
   - **Shortcuts radial on hold Menu**; tap Menu opens Options.
   - **Aimed shot on hold RT** (450 ms trigger hold).
   - **L3 and R3 unbound.**
   - No chords except the **View+Menu recovery chord**.
   - **Hold-to-confirm** with a drawable progress value.
   - A per-reply-set **dialogue guard**.
   - Two-press movie skip.
6. Focus model additions:
   - **adjuster** nodes
   - **regions** with LB/RB and per-region memory
   - **computed neighbours** with a ring fallback (town map)
   - `nav.commit` (`hints.peek` was retired with the hint bar, 2026-12-19)
   - **entry rules** (`fixed`, `memory|…`, `rule:`)
   - info nodes and text fields
   - validator additions: D-pad-only reachability, reach budget, glyph-anchor completeness, badge/binding consistency, interface-bar coverage, both profiles
7. World map: one marker. The location list, RS, LB/RB and settling all move it.
8. Overlay additions:
   - glyph badges only: no hint bar, no collapse/peek (owner decision 2026-12-19, UX §6.2)
   - radial icons taken from game data
   - monochrome (tintable) and coloured glyph sets
9. **Tuning** (§3.15), owner-facing:
   - every feel value is a named, ranged tunable
   - the tunables file is hot-reloaded
   - an in-game **Tuning** page in library-drawn Controller settings
   - named **presets**
   - per-session **measurement reports**

   Agents never judge feel.
10. Harness (§6):
    - runs **only through `tools/fo-dev-run`**; it gets `-x script -o outdir` and propagates the exit code
    - **scene dumps** for the picker audit
    - **pick-drill** mode
    - **mechanical walk report**
    - fixture saves live in `~/Games/fo-ce-dev/saves/`, never in git
11. Host API (§2) additions:
    - path query
    - scroll-bounds and walkability on tiles
    - player and camera state
    - generic handle/int queries
    - engine cursor visibility
    - engine icon fetch
    - object names
    - move and stop commands
12. Steam Input double-input handling: a flap detector, and mouse motion during stick deflection is ignored for mode switching.
13. Licensing: new adapter files are MPL-2.0; edits inside existing engine files stay under the SUL. Commits carry no AI attribution.
14. The plan moved out to `docs/plan/tasks.md`. §7 here is a phase overview only.

**v3.1 (L02)**: the public header is implemented; the §2 table lists where it differs from the v3 sketch, and why.

**v2**: no pad cursor; focus graphs first-class; fallback ladder; agent harness.

**v1**: first draft.

---

## 0. Decisions at a glance

| Topic | Decision |
|---|---|
| Language | **C++17 implementation behind a C99 public header**. No STL, exceptions or RTTI cross the boundary. |
| Core deps | **None.** No SDL in the core. Optional `fallout_gamepad_sdl2` provides the device backend and the overlay renderer. cJSON (MIT) is vendored; so are stb_truetype (MIT / public domain) and the Go fonts (BSD-3-Clause) for the overlay's crisp text (`overlay/ttf.h`). |
| Engine coupling | One host vtable (`fgp_host`). All engine knowledge lives in the **adapter** inside the engine fork. |
| Engine footprint | About **60 changed lines in 12 existing files**, plus a ~25-line window visitor and a ~20-line world-map accessor block. |
| Pointer | **No gamepad pointer, and nothing that behaves like one.** The library *places* the engine cursor only to activate UI elements and to show the native hex/AP cursor on the combat destination hex. A real mouse, trackpad and touch keep working, with arbitration on each event. |
| World model | One **world focus**, set by automatic focus, **D-pad ←/→ stepping**, or **browsing** (a bare push of RS since UX v4.3, hold LB + RS before; nearest wins a direction, nothing drawn). Acting: tap A default action; hold A (LS steers) or hold RB (RS steers) = action wheel. Exploration: **stick-walk**. Combat: the same focus for targets, plus a **destination hex that steps** within reachable hexes. Use-on and attack targeting: focus only, no marker. World map: **the left stick steers the party**, D-pad steps places, no marker. |
| Menus | **Declared focus graphs** on every original screen. The fallback ladder (geometric → keys → cell grid) is for unmapped and mod screens only, and it is a release gate that no original screen reaches it. |
| Overlay | A renderer-agnostic draw list, composited as an RGBA layer after the game texture (`svga.cc renderFrame`). Margins are allowed. It never draws into the 8-bit framebuffer. |
| Glyphs | Our own CC0 SVG set → checked-in atlas. **Monochrome tintable** (default, green/amber) plus **coloured** sets. Wheel wedge icons and the destination hex come from the player's game data at run time. |
| Wheels | Exactly two drawn wheels: the **action wheel** (hold A, left stick; or hold RB, right stick; release picks, a centred release cancels) and the **shortcuts wheel** (hold Menu; either stick; stays open if released with nothing highlighted). |
| Sticks | The left stick always moves the subject (character, destination hex, party, focus). The right stick is idle in the world unless LT (camera), LB (browse) or RB (action wheel) claims it. **A stick's click is never bound where that stick steers.** |
| Feel | **The owner's call.** Every feel value is a tunable with a range, hot-reloaded, editable on the in-game Tuning page, with presets and session reports. Agents verify mechanics only. |
| Actions | Never run from the input poll. Commands are queued and run at **safe points**. Objects are referenced by opaque handles and revalidated before use. |
| Harness | A **script device** below the device layer. It works unfocused, with no SDL background hint. State/scene JSON, PNG frames, live `walk_graph`, walk report, pick audit and drill. Launched only via `tools/fo-dev-run`. |
| Vendoring | FetchContent pinned to a tag (the engine's own SDL2 pattern). Static. |
| License | MPL-2.0 (no "Incompatible" notice, so GPL engines can combine with it). Data/art CC0. New adapter files in the fork: MPL-2.0. Engine-file edits: SUL. |

Later (not a module, not a task): an opt-in hold-to-point cursor for raw-mouse mod screens could be added as one more stick role feeding the pointer driver (UX Appendix B).

---

## 1. Library boundaries

```
+---------------------------------------------------------------+
| Engine fork (fallout2-ce, SUL; branch dev/<topic>)            |
|  hooks in existing files (~60 lines, SUL)                     |
|  adapter: src/gamepad/*  (new files, MPL-2.0)                 |
|   - fgp_host: state, queries, inject, perform, capture        |
|   - GameMode/windows -> conditions & screen tags              |
|   - named int/handle queries; host actions without hotkeys    |
|   - path/tile/camera/world-map queries; walk primitives       |
|   - harness glue: env vars, frame capture (lodepng), exit     |
+---------------------------|-----------------------------------+
                            | C ABI: fallout_gamepad.h
+---------------------------v-----------------------------------+
| libfallout_gamepad (MPL-2.0, C++17, no SDL)                   |
|  device | gestures | contexts & bindings | pointer driver     |
|  focus graphs + validator + fallback ladder                   |
|  world: focus (auto/step/held select) | stick-walk | camera  |
|         destination hex | path line | world-map steering      |
|         targeting | use-on | commands                         |
|  widgets: wheels, library screens (settings, tuning,     |
|           help) | overlay: badges, toasts, draw list          |
|  tuning (tunables, presets, hot reload, reports) | telemetry  |
|  harness: script device/runner, dumps, walker, walk report,   |
|           choosing audit/drills                               |
+-----------------|---------------------------------------------+
| fallout_gamepad_sdl2 (optional): device backend, renderer     |
+---------------------------------------------------------------+
  data/ (CC0): bindings, contexts, wheels, tunables, presets,
  screens/<profile>/, glyphs, strings, schema
```

- **Library:** all behaviour policy and maths, everything drawn, data formats, validation and the harness. It sees rects, event codes, flags, opaque handles, tiles and names, and never engine types.
- **Adapter:** translates engine state into that vocabulary and performs commands with native engine functions, so AP, scripts and XP stay native. It holds no policy.
- **Hooks:** the minimum to give the adapter control at the right moments.

### Language

- **C++17 inside.** fallout2-ce/fallout1-ce are C++17, and Vita, Switch and Android toolchains build them, so it costs adopters nothing.
- **C ABI outside.** It can be adopted from any C/C++ engine, a future GPL engine (falltergeist), Rust or Zig. It enforces a versioned POD surface (`struct_size`, `FGP_API_VERSION`).
- **Build flags.** The library builds with `-fno-exceptions -fno-rtti`; errors are return codes.

### Licensing

- **MPL-2.0 file-level copyleft.** SUL forks link it and must publish *our* files' source, which the pinned tag satisfies. Without the "Incompatible" notice, MPL §3.3 lets GPL engines combine with it.
- **Adapter files** we create in the fork are MPL-2.0, so other forks can reuse them. Edits inside SUL files remain SUL.
- **Third party:** cJSON (MIT), stb_truetype (MIT / public domain) with the Go fonts (BSD-3-Clause) for crisp overlay text, doctest (MIT, tests), and the engine's lodepng (adapter only).

---

## 2. Host adapter interface

**The header is the authority**: [`include/fallout_gamepad/fallout_gamepad.h`](../../include/fallout_gamepad/fallout_gamepad.h) (API version 1, landed by L02) and [`fallout_gamepad_sdl2.h`](../../include/fallout_gamepad/fallout_gamepad_sdl2.h). Their doc comments define conventions, call order, ownership, lifetime, threading and versioning. This section summarises the shape and records design decisions; it no longer repeats the declarations. Coordinates are **engine logical screen pixels** unless a field says output px. Note that the logical size is not always 640×480: the dev game dirs run at 1280×720 (E03's main-menu dump), so nothing may assume 640×480 except where UX sizes are scaled from it.

### 2.1 Shape (v3.1, as landed)

| Area | Header items | Used by |
|---|---|---|
| Device | `fgp_device_state` (positional `fgp_button`, `fgp_axis`, `fgp_family`, `FGP_CAP_*`), `fgp_feed_device`, `FGP_MAX_DEVICE_SLOTS` | §3.1 |
| Host state | `fgp_host_state` via `get_state` once per tick: viewport and output rects, conditions, screen tag, cursor, map and palette generations, `overlay_suppressed`, player tile/position/flags, AP, camera tile | everything |
| UI | `enum_windows`, `enum_elements` (`fgp_ui_window`, `fgp_ui_element` with six event codes and `FGP_EL_*`) | §3.5, §3.6 |
| World | `enum_objects` (`FGP_Q_*` filters), `query_object`, `query_target`, `query_object_actions` (`fgp_radial_item` = wheel entries), `query_tile`, `screen_to_tile`, `query_path`, `set_object_highlight` (`FGP_HL_FOCUS`, `FGP_HL_FAINT`), `set_engine_cursor` (`fgp_cursor_mode`), `query_worldmap`, `enum_map_points` | §3.7–§3.13 |
| Named queries | `query_int`, `query_text`, `query_handle`: names come from data files and are resolved at load | screens, badges, targeting |
| Actions | `resolve_key` + `inject_key` (logical keys, work unfocused); `resolve_action` + `FGP_CMD_HOST_ACTION`; other `FGP_CMD_*` world commands; `perform` runs only inside `fgp_safe_point(phase)` | §3.2, §3.7–§3.14 |
| Presentation | `rasterize_text`, `fetch_icon`, `free_buffer`, `warp_os_cursor`, `rumble` | §3.14, §3.16 |
| Files | `read_file`, `write_file`, `file_mtime` (hot reload) | §3.15, §3.17 |
| Harness | `capture_frame`, `dump_host_json`, `request_exit`, `intercept_actions` | §6 |
| Pointer | `fgp_get_pointer` (`fgp_pointer`, `owned = 0` leaves the engine mouse alone) | §3.4 |
| Overlay | `fgp_get_draw_list` (`fgp_draw_cmd` ops, `FGP_SPACE_LOGICAL/OUTPUT`, images, points, strides) | §3.16 |
| Tuning, events, debug | `fgp_tunable_get/set`, `fgp_preset_apply`, `fgp_set_event_sink`, `fgp_debug_state_json`, `fgp_debug_dump_screen`, `fgp_debug_dump_scene`, `fgp_debug_set_overlay`, `fgp_harness_running` | §3.15, §6 |
| SDL2 | `fgp_sdl2_init/shutdown/handle_event/update/render_overlay`, plus `fgp_sdl2_rumble` (appended by L15 so the host's `rumble` callback can forward to the backend) | §3.1, §3.16 |

### 2.2 How L02 differed from the v3 sketch, and why

| Change | Why |
|---|---|
| Struct fields that held an enum (`family`, `type`, `op`, `space`) are `int32_t`, and so are the `kind` of `fgp_notify` and the `phase` of `fgp_safe_point`. The enums stay as named constants. | The size of a C enum is compiler-defined, so enum-typed fields are not a stable ABI. Also, in the C++ implementation an out-of-range enum value is undefined behaviour before it can be validated (UBSan caught this). |
| `struct_size` added to `fgp_command`, `fgp_pointer`, `fgp_draw_list`. `fgp_init` gains `api_version`. `fgp_draw_list` gains `cmd_stride`, `image_stride` and a `points` array. | "Every boundary struct is versioned" applied consistently. Array elements and small callback out-structs cannot carry a useful size, so `fgp_init.api_version` (the header version the adopter compiled against) versions them, and the draw list states its element strides. `FGP_DRAW_POLYLINE` needs a point array the sketch lacked. |
| `free_pixels` renamed `free_buffer`. | It also has to release `read_file` data and `dump_host_json` text, which the sketch left without a deallocator. |
| `fgp_host_state.palette_generation` appended. | §3.16 caches rasterised text by palette generation, and nothing reported it. |
| Constants the sketch named but did not define are now defined: `fgp_result` codes, `fgp_log_level`, `fgp_cursor_mode` (shared by `cursor_mode` and `set_engine_cursor`, which the library must be able to set), `FGP_CAP_*`, `FGP_PF_*`, `FGP_IF_*` (plus `FGP_IF_NO_EMBEDDED_DATA`), `FGP_HL_*` highlight styles, `FGP_MP_*`, `FGP_PTR_*`, `FGP_DBG_*`, `FGP_MAX_DEVICE_SLOTS`, `FGP_PATH_MAX_TILES`. | An "adapter enum" for cursor modes would leave the library unable to request crosshair or move. |
| Added `fgp_api_version()`, version macros, and the `static inline` helpers `fgp_host_defaults()` / `fgp_init_defaults()`. | Zeroing plus `struct_size` is what makes appends source-compatible; the helpers make it the default. |
| **Configuration phase.** `fgp_register_condition` is allowed only before the first `fgp_tick`. Data is layered and names are resolved at the first tick. `fgp_load_data` reports JSON syntax errors at once. | Embedded data references condition names, so the names must exist before data resolves. |
| `fgp_last_error(NULL)` returns why the last `fgp_create` on this thread failed. The message is also sent to `host->log`. | When creation fails there is no context to hold the message. |
| Callback return conventions are fixed: 1/0 for queries, `enum_*` returns the **total** count so the library can retry with a bigger buffer, -1 for unknown key and action names. | The sketch mixed conventions. |
| `fgp_sdl2_*` signatures: `int fgp_sdl2_init(ctx)`, `void fgp_sdl2_shutdown(ctx)`, `int fgp_sdl2_handle_event(ctx, const union SDL_Event*)` (returns 1 for controller events), `void fgp_sdl2_update(ctx)`, `int fgp_sdl2_render_overlay(ctx, struct SDL_Renderer*)`, `void fgp_sdl2_render_reset(ctx)` (before the host destroys that renderer, §3.16). SDL is referenced by tag only. | The header compiles in C99 without SDL's include path. |

### 2.3 What v4 needs from the API

UX v3 and v4 changed behaviour, not the engine vocabulary. **No header change is needed**; everything below uses API version 1.

| v4 feature | Uses | Notes |
|---|---|---|
| Stepping, browsing, automatic focus | `enum_objects`, `fgp_object.hot_x/hot_y` (direction), `hex_distance` (order), `set_object_highlight` | `hot_x/hot_y` was documented for the picker angle; it is now the browse direction point. The `FGP_DBG_CANDIDATES` and `fgp_debug_dump_scene` comments still say "picker"; fix the wording when those functions are next touched (comment only, no ABI change). |
| Combat destination fence (A#32) | `query_path(next_hex)`: reachable **and** `ap_cost ≤ fgp_host_state.ap` | One query per step, at most `path.query_hz`. If W01/M02 measure it as too slow, the fallback is an appended optional callback `enum_reachable_tiles` (API version 2); designed, not added. |
| Hex directions | `query_tile(t).x/y` + `screen_to_tile(x + dx, y + dy)` with the lattice from profile data (§3.10) | Keeps engine tile numbering out of the library. |
| Destination display | `fgp_get_pointer` placement on the hex centre + `set_engine_cursor(1, FGP_CURSOR_MOVE)` | The engine draws its own hex cursor and AP number. |
| World-map steering | `FGP_CMD_WORLDMAP_TRAVEL` re-issued ahead of the party; `FGP_CMD_STOP_MOVE` **run at the `FGP_PHASE_WORLDMAP` safe point means "stop travelling"** | Phase-specific meaning; the header's comment on `FGP_CMD_STOP_MOVE` is amended by WM1 (comment only). |
| World-map list sync | `query_int("worldmap.list_index", point_id)` | Named query. |
| Wheels | `query_object_actions` (fixed `slot`), `fetch_icon`, `FGP_CMD_RADIAL_PICK`; shortcuts entries are `host:` actions | Slot directions are data (§3.14). |
| Approach (T2) | `query_path` toward the target's neighbour hexes, truncated to the AP left; `FGP_CMD_MOVE_TO_TILE` | Library-side. |
| Telemetry A#33 | event sink | — |

Internally (`src/core/ctx_internal.h`) each module is a `fgp::Module` descriptor with optional hooks: `init`, `start` (first tick), `tick`, `notify`, `safe_point`, `reset` (release-all, with a reason), `dump_state` (its section of the state JSON) and `shutdown`. `src/core/ctx.cc` lists modules in pipeline order, one `X(name)` line each. Placeholder entry points live in `src/core/api_stubs.cc` and are deleted by the task that implements them.

### 2.4 Interface rules

- **Re-entrancy.**
  - `perform` is called only from `fgp_safe_point`.
  - `capture_frame` is fulfilled by the adapter inside the overlay hook. The library only sets a request.
  - Queries and `inject_key` may be called during `fgp_tick`.
- **Handles.**
  - `query_object` resolves a handle with `objectFindById`, then verifies pid, elevation and map generation. It never dereferences cached pointers.
  - A stale handle returns 0.
- **Budgets.**
  - `enum_objects`: ≤ 10 Hz, plus on demand when stepping or browsing starts.
  - `query_path`: ≤ 15 Hz, and only when the destination is about to step to a new hex, the walk projects a new destination, or the path line needs a new path.
  - `enum_elements`: once per tick, only in UI contexts.
- **Struct versioning.** Fields are only appended. Single-instance boundary structs carry `struct_size`. Array elements and callback out-structs are versioned by `fgp_init.api_version`. See the header's VERSIONING section.
- **Names.** All names are resolved at data load. An unknown key, action, query or condition is a load error naming the file and JSON path.
- **Engine-side constraint (run_in_background).**
  - With the window unfocused, the engine still ignores SDL keyboard and mouse events. That is intended.
  - `inject_key` therefore uses `enqueueInputEvent` (logical keys), not SDL events.
  - The pointer path goes through hook 9 (`_mouse_info`), which runs regardless of focus. **Batch-1 task E02 verifies both unfocused.**

---

## 3. Internal modules

```
core/ctx.cc               orchestration, C API
device/device.cc          slots, active-device choice, analog->digital w/ hysteresis, deadzones
device/script.cc          script device (harness)
device/sdl2/*.cc          SDL2 backend + renderer (separate target)
input/gesture.cc          press/tap/hold/hold-confirm/hold-release/trigger-hold/repeat, latch, suppression
input/bindings.cc         binding tables, held mode, recovery chord, dispatch
context/context.cc        rule evaluation, inheritance, context stack
pointer/driver.cc         places the engine cursor; click sequencing
pointer/arbiter.cc        pad vs mouse/touch/keyboard mode per event; Steam double-input handling
focus/graph.cc            graph model + compiler
focus/validate.cc         static, snapshot and live validators
focus/runtime.cc          resolve, nav, lists, adjusters, regions, entry rules, memory, modal stack, guards
focus/computed.cc         computed neighbours (direction + ring fallback)
focus/fallback.cc         fallback ladder
world/candidates.cc       candidate sets from enum_objects, revalidation
world/focus.cc            the one world focus: source, chosen vs automatic, lapse, press guard, label
world/ambient.cc          automatic focus (heading score, switch margin/time)
world/cycle.cc            D-pad stepping: frozen order, groups, wrap, "3 / 7"
world/select.cc           browse (bare RS): true screen bearings, near-tie to nearest, pages, hysteresis, latch
world/hexgrid.cc          hex lattice from profile data, twelve directions, neighbour via screen_to_tile
world/walk.cc             stick-walk
world/camera.cc           follow, LT look, Survey, return, recentre, edge arrow
world/dest.cc             combat destination hex: steps, reach fence, engine hex cursor
world/pathline.cc         path query cache + path-line widget (shared)
world/worldmap.cc         party steering, place stepping, settle, list sync, cruise (T2)
world/use_on.cc           targeting.use flow
world/targeting.cc        targeting.attack / combat target list, target panel
world/commands.cc         command queue, phases, staleness
widgets/wheel.cc          action and shortcuts wheels: fixed slots, either-stick steering, stay-open, latch
widgets/libscreens.cc     library-drawn screens: Controller settings, Tuning page, Controls help
overlay/drawlist.cc, overlay/badges.cc, overlay/toasts.cc, overlay/font.cc
tuning/tunables.cc        registry, ranges, hot reload, presets
tuning/report.cc          session measurement report
config/*.cc               cJSON wrapper, schema, layering
telemetry/telemetry.cc
harness/script.cc, runner.cc, walker.cc, probe.cc, route.cc (walk_route), audit.cc (choose_audit), drill.cc
tools/fgp-validate.cc, tools/fo-dev-run (extended), tools/build_glyphs.py, tools/choose-audit.cc
```

### 3.1 Device layer

**Contract.** The core consumes `fgp_device_state` only, and each backend is at most ~400 lines.

**SDL2 backend:**
- Uses `SDL_GameController` and handles hot-plug.
- Maps paddles via a per-VID/PID table; they are unbound by default.
- Sets `SDL_HINT_GAMECONTROLLER_USE_BUTTON_LABELS=0` for positional buttons.
- **Never** sets `SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS`.
- **Mapping files.** At init, after the subsystem is up and before the first device scan, it feeds
  `gamecontrollerdb.txt` to `SDL_GameControllerAddMapping` line by line from three directories, in
  this order (`sdl2::load_mapping_files`); a later line for a GUID replaces an earlier one:
  1. the executable's directory (`SDL_GetBasePath()`);
  2. the game dir (the working directory);
  3. the user dir (`config::read_user_file`), so the user's line wins.

  A directory that is also a later one (same `realpath`; by default the user dir is `"."`, the
  game dir) is read once, in its later role. Lines whose `platform:` field names another OS are
  skipped; lines without one are used (`sdl2::add_mapping_text`). Each file found logs
  `added / updated / rejected` counts (WARN when any is rejected). Read once: edits need a restart.
- **SDL's own variables.** SDL loads its built-in mappings and `SDL_GAMECONTROLLERCONFIG_FILE`
  when the subsystem starts, before the files above, which therefore win over them.
  `SDL_GAMECONTROLLERCONFIG` lines are added with SDL's USER priority, which no
  `SDL_GameControllerAddMapping` call replaces (SDL 2.32 `SDL_gamecontroller.c`
  `SDL_PrivateAddMappingForGUID`, "Only overwrite the mapping if the priority is the same or
  higher"), so it beats every file.
- **Bundled SDL_GameControllerDB.** The library vendors the community database
  (`third_party/sdl_gamecontrollerdb/`, zlib licence, pinned commit, refreshed with
  `tools/update-gamecontrollerdb.sh`). The host's build copies it next to the executable as
  `gamecontrollerdb.bundled.txt` (CMake `fgp_bundle_gamecontrollerdb(<target>)`), and release
  packages ship it there. At init the backend keeps its lines for this platform
  (`sdl2::platform_lines`) but adds none. Only when a joystick has no mapping at all (init scan or
  `SDL_JOYDEVICEADDED`) does it try the lines for that joystick (`sdl2::bundled_candidates`: GUID
  equal apart from SDL's name CRC, same version first). A line is added only while its own GUID has
  no mapping, and the first one that makes the joystick a game controller is kept (INFO log). So
  every pad that works without the bundle keeps its mapping: on Linux the DB lists about 290 GUIDs that
  SDL 2.32 already maps, many with different button layouts. The distinct file name keeps the
  bundle from being read as a user's `gamecontrollerdb.txt` when the executable sits in the game
  folder.
- **Unmapped joysticks.** A joystick neither SDL nor the bundled DB can map (init scan and `SDL_JOYDEVICEADDED`,
  which is not consumed) logs a WARN with its name, VID:PID and GUID, and calls
  `device::note_unmapped`: one `{"event":"device.unmapped",...}` per GUID per session. Wheels,
  flight sticks, throttles, guitars, drum kits and dance pads are only logged, as is everything
  under `FGP_IF_DISABLE_REAL_DEVICES` (harness runs). The hud toasts "Controller not recognised:
  add it to gamecontrollerdb.txt" when the count rises, once a `ui` or `world` context is up and
  the overlay is not suppressed (a pad found at init is announced at the main menu).

**Devices and processing:**
- All pads feed one input state (single player). The glyph family follows the last pad used.
- Deck detection: VID `0x28DE`, the physical device scored above Steam's virtual pad, plus the `SteamDeck=1` env.
- Radial inner/outer deadzones per stick (tunables `stick.l.deadzone` …) are applied here.
- After the deadzone rescale, the magnitude is raised to the response exponent `stick.curve`, one value for both sticks (default 1.0 = linear; direction kept; F3). The old per-stick keys `stick.l.curve` / `stick.r.curve` are aliases of it: within one file or preset the key beats an alias and `stick.l.curve` beats `stick.r.curve` whatever their order (`name_rank` in `src/tuning/tunables.cc`, the losing name is logged), and a save writes `stick.curve` only. Every consumer and every threshold (menu directions, run, select, radial) sees the curved value; the activity/drift rule and the pointer arbiter stay on raw input.
- Analog-to-digital conversion uses hysteresis. Triggers engage at 0.35 and release at 0.20; menu stick directions engage at 0.5 and release at 0.35. All are tunables.
- A disconnect releases everything and shows the toast.

**Script device.** See §6.

### 3.2 Gestures

UX §2.2 is normative; implemented by L05 (`src/input/gesture.h` names the shapes `Press`, `TapHold`, `HoldConfirm`, `HoldRelease`, `HeldMode`). Per-button state:
- `down`, `t_down`, `t_up`
- the binding latched at press
- `suppressed`, `consumed`
- repeat state
- hold progress

| Gesture | Rule |
|---|---|
| press | Fires on down when the button has no hold meaning in the active context. |
| tap / hold | Tap fires on release if held < `hold.face_ms` (300). Hold fires once at the threshold. |
| trigger hold | A separate threshold per trigger: `hold.rt_ms` = 450 (aimed shot). |
| hold-to-confirm | Progress 0..1 is exposed to the overlay as a ring. It fires on completion, and an early release does nothing. Per action: end turn / end combat 400 ms, enter combat 600 ms. |
| hold-release | For wheels. **Hold A**: threshold `hold.action_wheel_ms` (300; shorter = tap A, `world.interact`), aim stick **left**. **Hold RB**: aim stick **right**; RB has no tap meaning. **Hold Menu**: `hold.face_ms`, aim stick left. Opens at the threshold and pushes the wheel overlay; the release reports the latched aim. An aimed release picks; an unaimed release of the action wheel closes it (unless `wheel.action_stay_open`), of the shortcuts wheel keeps it open (`wheel.stay_open`). When a wheel ends, both sticks are gated until they return to neutral (`gate_ls`, `gate_rs`), so a stick still pushed at a wedge never starts a walk or a browse. |
| held mode | **LT**: pushes `world.look` (LS → pan since UX v4.3); a tap of LT (< `camera.tap_ms`, no panning) → `camera.center`. **LB** (exploration, `world.walk` only; T3.3): pushes `world.loot` (`target.loot`; D-pad ←/→ → `target.prev_loot` / `target.next_loot`, loot-only stepping, §3.7). `world.select` (`select.browse`, RS → browse) is no longer bound by default (UX v4.3) and stays for layers. Only one held mode at a time: the first keeps the right stick until released, and a second (or RB) is ignored. LB has no tap meaning in the world. |
| repeat | Navigation: 350 ms, then 120 ms, then 60 ms after 1 s. Adjusters: 350 ms, then 80 ms. Activations never repeat. |
| recovery chord | View + Menu held for 1 s: releases all synthetic input, resets focus to the entry node, toasts the context. While both are down, neither button's own gesture fires. |

All hold thresholds scale by `hold.scale` (0.5–2.0). Toggle alternatives (wheels, camera, end turn) are per-action tunable enums.

**Latch, suppression, release-all.**
- The binding chosen at press time owns the release.
- On any context, screen-stack or modal change, held buttons are suppressed until released, synthetic outputs are released, and timers are cancelled.
- Release-all also runs on focus loss, disconnect, text input, map change, and script start/end.
- In addition, both sticks must return to neutral before they count in a new context (UX "Interrupts"; `gesture::Engine::ls_live` / `rs_live`, state JSON `gestures.ls_live` / `gestures.rs_live`). Neutral is 0 after the stick's radial deadzone, read from a connected pad (a disconnect's empty frames do not open the gate). Held triggers, and the RS up/down, need no extra gate: as held inputs they are suppressed until released.

**Action vocabulary.** The UX action ids are used verbatim:
- `world.move`, `dest.move`, `camera.look`, `camera.center`
- `select.browse`, `target.prev|next`
- `world.interact`, `radial.open:object`, `radial.open:shortcuts`, `world.cancel`, `world.look`
- `attack.aimed`, `nav.*`, `nav.commit`, `log.focus`
- `host:<name>` (e.g. `host:inventory`, `host:swap_hands`, `host:attack_mode`, `host:sneak`, `host:reload`, `host:combat_button`, `host:use_active_item`, `host:options`), `key:<name>`, `cmd:<type>`, `seq:[…]`, `none`

Removed in v4: `marker.move`, `target.pick_dir`. Removed in v5: `select.near`, `select.screen`. The `radial.open:*` ids keep their v3 spelling because UX §2.3 uses them; the UI calls them wheels.

### 3.3 Contexts

- **Context list.** The contexts of UX §2.8 are data (`data/contexts.json`), with parents for inheritance.
- **Resolution.** An ordered rule list. The first match wins.
- **Rule inputs.** Condition bits, screen tag, top-window tag or contents, engine cursor mode, and mode variables.
- **Mode variables.** Hold library state (the `targeting.attack` variable is declared but never set: RT never enters an attack mode).
- **Contexts** (UX §2.8) include `world.loot` (overlay, `pushed_by: target.loot`, default hold LB in `world.walk` only: D-pad ←/→ bind `target.prev_loot` / `target.next_loot`; everything else inherited), `world.select` (a layer-bound held `select.browse`, browse: the right stick chooses a thing; face buttons and RB ignored except B) and `radial.object` / `radial.shortcuts` (a wheel is open; parent `global`; `radial.object` gives **both** sticks the `wheel` role, so the walk stick reads zero while it is open).
- **Stick roles per context** are data: each context declares `sticks: {ls: <role>, rs: <role>}` with roles `walk`, `dest`, `steer_party`, `select`, `pan`, `scroll`, `nav`, `wheel`, `off`. Held modes and wheels override the right stick's role while active. The Southpaw preset swaps the roles as UX §7 describes; the v3 *Camera stick* preset is gone.
- **Stick-click rule** (UX §2.2, §5.4, A#30). A stick "steers" in a context when its role is anything but `off`.
  - **Static:** the validator (and the T2 remapper, through the same check) refuses a binding on `l3` in any context where `ls` steers, and on `r3` in any context where `rs` steers. Because the left stick steers everywhere, L3 can never be bound. R3 may be bound only in world contexts whose static `rs` role is `off`.
  - **Dynamic:** an R3 binding is ignored while a held mode (LT, LB) or a wheel (RB, Menu, A) owns the right stick.
  - The default bindings bind neither click.

**Status: implemented by L06.** The authorities are `src/context/context.h` (stack, overlays, rule predicates `condition`/`screen`/`window`/`cursor`/`var`/`in_map`/`all`/`any`/`not`), `src/input/bindings.h` (entry shapes, variants, action kinds, layering) and the schemas `data/schema/{contexts,bindings}.schema.json`. Notes:
- Held modes and wheels are **overlay contexts** pushed by the action named in their `pushed_by`; they do not count as a context change. Only a change of the rule-resolved base context runs release-all.
- Toggle alternatives are `variants` of a binding entry, selected by the `hold.*_mode` / `guard.movie_skip_mode` / `hold.aimed_shot_on_hold` tunables.
- Presets are `data/bindings/<name>.json` (`southpaw`, `x-wheel`), chosen by `"bindings": {"preset": …}` in any layer; `remap` (physical → logical input) and `swap_sticks` are applied in the gesture frame, so consumers read sticks by role (`bindings::stick`). Glyph badges name the physical input through the same mapping (`bindings::physical_input`, `bindings::sticks_swapped`): under Southpaw a walk or menu-focus badge is an RS glyph, the scroll controls' badge and the RS steps are LS.
- Context `requires` lists the actions that must stay bound (Confirm, Back, Options); a user/mod layer that unbinds one is reverted for that context chain.
- Only `combat.turn` (UX §9 C) and `worldmap` (§9 D) remain `provisional` (decide in batch 4); many actions are `pending` until their modules exist. Host commands are queued in the bindings module until `world/commands.cc` exists.
- Unregistered condition names are warnings (`ctx.unknown_condition`) and never match, so the rules need no edits while the adapter grows.

### 3.4 Pointer driver and arbitration

The pad never steers a cursor. The driver **places** the engine cursor only in these cases:

1. **UI activation.** Move to the node hotspot, wait one poll for hover/enter, then button down, wait one poll, then button up. When the move changes the pointer's spot, wait one more poll before the press: GNW makes one hover transition per poll (leave the old button, then enter the new one) and takes a press only on the button it already hovers (`pointer.click_leave_polls`). The cursor also follows focus, so GNW hover art and tooltips work.
2. **Destination hex** (combat). The engine cursor sits on the destination hex's centre in move mode, so the engine draws its own hex cursor and AP cost (§3.10). It moves only in hex steps and only within the reach fence, so it never behaves like a pointer.
3. **Engine use mode.** When the engine itself waits for a target (`targeting.use` entered from the engine), A clicks the focused target's hot point once. Nothing is shown at that position before the click.

In `world.walk`, `targeting.*` and combat without a destination, the adapter **hides** the engine cursor (`set_engine_cursor(0)`) while the pad is the active device. All world actions there are commands. World-context placements are clamped 1 px inside the screen, so the engine's exact-border edge scroll never fires.

**Arbiter** (UX §6.4/§6.5):
- **Mode switches per event.**
  - Physical mouse motion over 3 px, a click, a key or a touch switches to mouse mode: overlay fades after 1.5 s, the engine cursor is shown, the pointer is not overridden.
  - Any pad input above the deadzone switches back. Focus resumes from the element under the mouse if one is bound, else from memory.
- **Warp echoes.** Motion events produced by our own `warp_os_cursor` are filtered.
- **Engine cursor moves** are adopted.
- **Double-input handling (Steam desktop layout): dropped (owner, 2026-12-19); not built.**
  - mouse motion arriving only while a stick is deflected does not switch modes
  - flap detector: 6 or more mode flips in 2 s with a stick deflected → one-time notice, logged
  - T2: drop Enter/Escape within 30 ms of an A/B press

### 3.5 Focus navigation

**Scope.** Every original screen has a declared graph: `data/screens/<profile>/<screen>.json`, where profile `fo1in2` `extends` `fo2` per file.

**Schema.** JSON Schema in `data/schema/screen.schema.json`. Example:

```jsonc
{
  "screen": "mainmenu", "context": "mainmenu",
  "match": { "screen_tag": "mainmenu" },
  "entry": { "rule": "saves.exist", "then": "load", "else": "new" },   // fixed | memory|<node> | rule
  "fallback_chain": ["new", "exit"],
  "regions": [],                                   // ordered, cyclic; LB/RB; per-region memory
  "nodes": {
    "intro":   { "type": "button", "bind": {"element": {"code_up": "key:i"}},
                 "edges": {"up": "exit", "down": "new", "left": "edge", "right": "edge"},
                 "glyph": {"focus": "nav.activate", "anchor": "on_button"} },
    "new":     { "type": "button", "bind": {"element": {"code_up": "key:n"}}, "edges": {"up":"intro","down":"load","left":"edge","right":"edge"}, "glyph": {"focus":"nav.activate","anchor":"on_button"} },
    "load":    { "type": "button", "bind": {"element": {"code_up": "key:l"}}, "...": "..." },
    "options": { "type": "button", "bind": {"element": {"code_up": "key:o"}}, "...": "..." },
    "credits": { "type": "button", "bind": {"element": {"code_up": "key:c"}}, "...": "..." },
    "exit":    { "type": "button", "bind": {"element": {"code_up": "key:e"}}, "edges": {"up":"credits","down":"intro","left":"edge","right":"edge"}, "glyph": {"focus":"nav.activate","anchor":"on_button"} }
  },
  "back": "edge",                                  // main menu: B never quits
  "ignore": []
}
```

The codes are the real ones from E03's Fallout 2 dump: six 39×39 transparent buttons whose left-up codes are 105/110/108/111/99/101 (`i n l o c e`) and whose shared left-down code is 1111 (the click sound). `key:<name>` and the integer are interchangeable in `code_up`. D01 confirms them for Fo1in2 with a snapshot.

**Node types** (UX §3.2):

| Type | Behaviour |
|---|---|
| `button` | A activates. |
| `list` | Dynamic items, focus tracked by identity. |
| `toggle` | A flips. |
| `adjuster` | `left`/`right` edges may be `adjust:-1` / `adjust:+1`, or an element/key activation. `page_up/page_down` give larger steps. Uses adjuster repeat. |
| `info` | Focusable, with no A. |
| `text_field` | A focuses or clicks the field (physical keyboard types). The OSK was dropped (owner, 2026-12-19); `focus::set_osk_provider` remains as an unused seam. |

**Binding to engine elements:**

| `bind` | Resolves to | Examples |
|---|---|---|
| `element: {code_up: …}` | The GNW button whose left-up event code matches. Value is an integer or `key:<name>`. | Done/Cancel, main menu, tabs |
| `element: {code_enter: {from,to}}` | One runtime item per matching element. | inventory `1000+i`, barter `2000/2300/2400+i`, dialogue `1200+i` |
| `element: {…, nth: k}` | Disambiguation by z/rect order. | twin arrows |
| `region: {window, rect}` | Window-relative rect. | inventory hand/armour slots |
| `region_list: {window, origin, step, count_query}` | N synthetic rows. | save slots, Pip-Boy lines |
| `scroll_control_of: <list>` | Covered by the list; never a focus stop. | scroll arrow pairs |
| `virtual: {anchor_node, offset}` | Glyph anchor only. | "Controller" tag under Options |
| `adjust_control_of: {node, role, element}` | An adjuster's +/− button; covered by the adjuster, never a focus stop. | SPECIAL +/−, quantity +/− |

**Highlight vs click rect.** A node's `focus_rect` sets the highlighted rect when it differs from the clicked one: `pad` grows the bound rect, `element_rect` is relative to it, `window_rect` to its window. Example: the main menu's 39×39 round buttons are the click rects, the plaque with its label is the highlight. Region/tab switching is not in the graph: screens declare `regions`, and which gesture steps them is a binding (`nav.region_prev/next`, screen or node `bindings` overrides).

The compiler (`src/focus/graph.{h,cc}`, schema `data/schema/screen.schema.json`) is the authoritative reference for every key and string form.

**Activations:**
- `click` (default), `right_click`, `hold_click`
- `key:<name>`, `host:<action>`, `cmd:<…>`, `open_osk`
- `seq:[…]`

Per-node `secondary` (X), `tertiary` (Y) and `bindings` overrides produce badges automatically.

**Edges.** All four directions are mandatory. Allowed values:
- `"<node>"`, `"<list>[i]"`, `"<list>@memory"`, `"<list>@nearest"`
- `"<region>@memory"`
- `"edge"`: a declared edge; it nudges the frame 2 px, plays a tick, and emits `nav.bump` telemetry
- `"wrap"`
- `"scroll"`
- `"adjust:±n"`
- `"exit:<node>"`
- `"computed"`: nearest in that direction within the node's ring (its region, else the whole screen), else the next in ring order; a run of presses in one direction skips what it already visited, so it reaches every member; used by the town map. A list whose ↑/↓ are `computed` has no row order

**Lists:**
- ↑/↓ move between items. At the visible boundary the list scrolls via its scroll control and focus stays on the boundary row. At the true end the declared edge applies.
- Focus is tracked by identity (element code or `item_key` query).
- When the list shrinks, focus clamps. An empty list goes to `empty_fallback` (required).
- Short fixed menus wrap; scrolling lists never wrap.
- RS scrolls and LT/RT page.

**Regions and tabs:**
- `regions` is an ordered, cyclic list of node groups. LB/RB move to a region's remembered node.
- Tabs are regions whose content swaps; they are also ordinary nodes.
- A screen with a single region has LB/RB as edges.

**Entry rules** (UX §3.3):
- `fixed`
- `memory|<node>`, with a memory key: screen, plus a subject query such as the container id, trader id or town
- `rule:` a host query expression with then/else
- Absent or disabled entry → `fallback_chain`, which must end at an always-present node. Held buttons on entry are suppressed.

**Modal stack:**
- Each tick the top-most window chain is matched against screens. A matching new top window **pushes** its graph; closing it **pops** and restores the parent's focus.
- The press that closes a popup cannot act on the parent.
- Destructive confirms enter on the safe button (`entry.rule`).
- An unmatched modal window gets the fallback ladder, scoped to that window.

**Guards:**
- `reply_guard_ms` (dialogue, 350 ms): starts **whenever the list's identity set changes**, not only on entry.
- Death screen: 1 s guard.
- Movies and slides: two-press skip with a 3 s window, implemented by the `movie` context, which injects Esc on the second press.

**Library-drawn screens.** Controller settings, the Tuning page and Controls help are focus graphs whose nodes are virtual elements owned by the library. They use the same runtime, validator and walker. Controls help is generated from the live bindings.

#### 3.5.1 Runtime (per tick, UI contexts)

1. Enumerate windows from the top down to the first modal one, plus their elements.
2. Match the screen stack.
3. Resolve nodes. An absent node's incoming edges follow its `fallback`, else the nearest node in the graph in that direction.
4. On `nav.*`, follow the edge and place the cursor.
5. On activate, run the activation.
6. `nav.commit` activates the node flagged `commit`.
7. (Retired: `hints.peek`; there is no hint bar.)
8. Emit the focus frame and badges.

**Status: implemented by L11** (`src/focus/runtime.{h,cc}`, module `focus`, between `pointer_arbiter` and `pointer_driver` so a pad press already owns the pointer and a click starts in the same poll). `runtime.h` is the authority; notes:
- Runs only while the context chain contains `ui`. The screen stack is keyed by screen id: the top-most matching screen is pushed if new, or pops everything above it if already on the stack (focus restored, cursor put back). Any push/pop or graph↔fallback switch inside the UI runs `reset_all(ContextChange)` unless the base context changed in the same tick (that already released everything).
- List focus follows the item's identity: `item_key` is asked as `query_int(item_key, <identity code>)`; without it the element code (or row) is the identity. At the visible end ↑/↓ click the list's `scroll_control_of` (focus stays on the row); with `item_key`, a scroll that left the identity set unchanged counts as the true end and the declared edge applies.
- Absent or disabled targets: the node's `fallback`, else nearest in the pressed direction (`nav.geo_*`, the §3.6 rung-1 rule). Nothing is re-homed while the pointer driver is busy.
- Regions, adjusters (`inc`/`dec` activations or `adjust_control_of` clicks, `adjust:±n` on ←/→ and page edges) and `computed` edges are implemented, not stubbed.
- **R01 completion.** Adjusters: `value_query` (`name`, `name(arg)`, `lib:<node>`; rows of a list pass their identity) feeds `modules.focus.value` and the limit rule (a step that leaves the value unchanged bumps); a code-range `adjust_control_of` binds one +/- pair per row; held steps grow by `repeat.adjust_accel_x` / `repeat.adjust_page_accel_x` after `repeat.adjust_accel_ms`. Regions: the per-region and per-list memory is kept with the screen memory, so a screen entered by memory gets every region's node back; a tab region lands on its content, never on the tab as memory. Computed: ring scope and the visit-every-member run (above). Text fields: `open_osk` goes through the OSK seam in `runtime.h` (provider registered by O01; the runtime sets var `osk`, routes nothing to the graph while open, closes the keyboard when its screen goes; without a provider it clicks the field). Lists: the last scroll per list and direction is the end test (a stale signature from an earlier scroll no longer ends a list early), a press while a scroll click is in flight queues instead of taking the edge, a page without a page control is visible rows − 1 line clicks, RS scrolling keeps the item and clamps it to the visible rows, and the cursor follows a focused item that a refill moved. Authoring guide: [`screen-authoring.md`](screen-authoring.md).
- `host:`/`cmd:` activations go through `bindings::run_text` and are performed at the next `fgp_safe_point`.
- `back: "edge"` emits `nav.bump` with `dir: "back"` and nothing else (no nudge). `entry` guards drop nav actions; `reply_set` guards drop A and Menu.
- Resume from mouse ignores the first pad takeover in UI contexts (the default mouse mode is not evidence of mouse use), so scripted runs start from the entry node; later takeovers focus the bound element under the cursor and swallow that tick's actions.
- Badges are drawn by the overlay hud from `focus::live_view()` (§3.16, G02, G02c).
- Not yet applied: screen/node `bindings` overrides (logged once per screen), RS smooth scrolling (only `nav.scroll_*` actions step), adjuster-specific repeat (←/→ use the nav repeat of the `ui` bindings).
- **RS steps (S-dialog).** The device turns the right stick's up/down into the digital inputs `rs_up` / `rs_down` (the menu hysteresis and dominant-axis rule; Southpaw takes them from the left stick). Only the `dialog` context binds them (`nav.scroll_*`), so other screens' RS is unchanged. A screen's `text_scroll` (the dialogue's speech) takes `nav.scroll_*` and `nav.page_*` from any node that does not scroll or page itself and runs its up/down activation (`key:arrow_up` / `key:arrow_down`: the engine pages the speech one arrow key at a time, `_gdProcess`); `modules.focus.text_scrolls` counts the steps.
- State JSON `modules.focus`: `mode`, `screen`, `node` (the harness `focus` alias), `item`, `identity`, `rect`, `focus_rect`, `stack`, `fallback`. Events: `focus`, `nav.bump`, `nav.fallback_used`, `toast`.

#### 3.5.2 Validator

One implementation, used by the `fgp-validate` CLI, data load, the debug overlay and the live walker. UX §3.8 is normative.

| Check | Severity |
|---|---|
| Unknown references; malformed edge; any missing direction | error |
| Reachability from entry over D-pad edges plus LB/RB | error |
| **D-pad-only reachability** on screens without adjusters | error |
| **↑/↓ plus LB/RB reachability** on screens with adjusters | error |
| B path on every non-root screen | error |
| `wrap`/`scroll` misuse; list without `empty_fallback`; fallback chain not ending at an always-present node | error |
| Unresolvable names | error |
| Duplicate element binding | error |
| **Coverage** vs snapshot or live: every enabled element is a node, a `scroll_control_of`, or `ignore`d **with a reason** | error |
| **Glyph anchor or explicit `"none"` with a reason** on every node | error |
| **Badge/binding consistency**: every badge maps to an action bound in that context (`glyph_unbound`); every button a shortcut presses wears it as an always-on badge (`shortcut_badge`); an always-on badge covers no other control in a snapshot (`badge_overlap`) | error |
| **Interface-bar coverage**: every element of the `ifacebar` window maps to an action bound in `world` | error |
| **Stick-click rule**: no `l3` binding anywhere a context's `ls` steers, no `r3` binding where `rs` steers (default bindings and user diffs) | error |
| Both profiles pass | error |
| Symmetry (unless `asym`) | warning |
| Geometry direction sanity (with snapshot) | warning |
| **Reach budget**: ≤ 8 presses from entry, or ≤ 3 after one LB/RB | warning |
| Live: node unresolved for 2 s while its screen is active | warning |
| `adjust:±n` with no way to make that step (`inc`/`dec`, or an `adjust_control_of` with that role) (`adjuster_step`) | error |
| A text field whose A and X both skip `open_osk` (`text_field_osk`) | error |
| A `computed` edge whose ring holds no other focus stop (`computed_ring`) | error |
| A scrolling list without `item_key` (`list_true_end`: its end shows only as a disabled arrow) | warning |

**Debug overlay:** element rects (green bound, red unbound), node ids, edge arrows, context chain, screen signature. `fgp_debug_dump_screen` emits the same as JSON, in the **snapshot** fixture format.

#### 3.5.3 Authoring workflow

1. Run a harness script that reaches the screen and runs `snapshot ui <name>`.
2. Write the graph from the UX §4 neighbour table, using the snapshot's codes.
3. Run `fgp-validate --profile fo2 --snapshots snapshots/fo2`.
4. Add the generated replay test.
5. Run a live `walk_graph`.
6. Commit and push.

### 3.6 Fallback ladder (unmapped and mod screens)

UX §3.9 is normative. It is chosen per modal window scope.

| Rung | Behaviour |
|---|---|
| 1. Geometric | Over enabled, non-catch-all elements (a catch-all is > 25% of the window). Score `along + 2·across` with `along > 4`. If nothing lies in the cone, the nearest in that half-plane. LB/RB cycle **all** elements in reading order. A clicks; B sends Esc. |
| 2. Keys | D-pad with no candidate → arrows. A → Enter. B → Esc. LT/RT → PgUp/PgDn. X steps through digits 1–9. Menu → Enter. |
| 3. Cell grid | When the screen has no usable elements. ~48 logical px cells over the modal window. Starts at the centre; remembers the last cell per signature. A clicks; Y right-clicks. |
| Escape guarantee | Hold B for 1 s → Esc, always. |

- Every use emits `nav.fallback_used` with the rung and the **screen signature**: top-window size plus a hash of its sorted element codes.
- The first landing per signature shows a toast; the focused control or cell wears the A badge.
- T2: key palette (a send-one-key grid; no text keyboard).
- **Release gate:** no original screen ever reaches the ladder.

**Status: implemented by L11** (`src/focus/fallback.{h,cc}`). The ladder takes over in any `ui` context whose top scope has no matching graph (including the `fallback` context). The numbers are tunables: `fallback.catch_all_pct` (25), `fallback.area_max_pct` (90), `fallback.cell_px` (48), `nav.geo_across_weight` (2), `nav.geo_min_along_px` (4).

**F01 additions** (`fallback.h` is the authority):
- **Areas.** A catch-all covering at most `fallback.area_max_pct` of its window is not dropped: it is an *area*, a focus stop for a list that reads the mouse position (the Load/Save slot list, 26 % of its window). With no focus memory for the signature, entry goes to the largest area, else to the first element in reading order. While an area has focus the D-pad sends arrow keys and A sends Enter (reported as rung 2), so the game's own list keys move its selection; LB/RB (reading order, areas included) leave it. Larger catch-alls are backgrounds and never focused. Resume from mouse focuses the smallest element under the cursor. The owner's first session report showed why: on the Load screen the D-pad only moved between the two 11×14 scroll arrows and Done/Cancel (26 rung-1 moves, then the mouse).
- **Confirm boxes enter on the safe button**, ignoring focus memory, so a stray A never confirms (quit, overwrite, drop): with no area, the button whose left-up code is the Escape key; else, in a modal scope with exactly two buttons, the rightmost (Fallout's dboxes carry Yes/Done = 500 first and No/Cancel = 501 last, and nothing in the element marks the cancel role).
- **Toast and badge.** The toast event (with the signature) is emitted when a signature first *lands* on the ladder (UX §3.9), not on its first use, and the HUD (G02, `overlay::hud::toast`) shows it. The hud puts the A badge at the focused control's or cell's top-left corner (G02c); the ladder draws no hint line. The state JSON `modules.focus.fallback` has `area` and `rung`.
- **Escape guarantee.** Ungraphed screens of a named context (`prefs`, `saveload`, `dbox`, …) use the `ui` bindings, where B is a press of `nav.back`, which the ladder turns into Escape at once; the `fallback` context's hold-B binding covers the rest.
- **Live acceptance:** `harness-scripts/{fo2,fo1in2}/f01-fallback.fgps` (Preferences: change Game Difficulty, Done; Load Game: slot 2 with the pad, map 0 → 126 / 35 in the host JSON; the quit confirm and Q01's quick-load Yes/No box: entry on No, A at once answers No). Sliders on Preferences only take a click at their centre (no adjuster on the ladder); a graph fixes that.
 Key names asked of `resolve_key`: `arrow_up|down|left|right`, `return`, `escape`, `page_up`, `page_down`, `1`…`9` (E02's key table must answer them). The signature is `<w>x<h>:<fnv1a of the scope's sorted element codes>`.

### 3.7 World focus: candidates, automatic focus, stepping, browsing

UX §4.3 is normative ("One focus, three ways to set it"). All values are `ambient.*`, `cycle.*`, `select.*` and `focus.*` tunables, and contexts may override any key (combat, `targeting.*`).

**Candidates** (`candidates.cc`).
- Sets are built from `enum_objects` at ≤ 10 Hz, and on demand when stepping or browsing starts: `interactable` (everything with a default action other than Look, exit grids included), `targets` (combat and `targeting.attack`: hostiles, then other critters, then attackable or usable objects), `use_on:<skill|item>` (UX §4.5 table, Self first where listed).
- On screen only. Each candidate has a hot point (`hot_x/hot_y`, a pixel the engine's hit test accepts), `hex_distance`, flags and a name.
- Revalidation runs before any act and at 8 Hz. A vanished thing drops out of every set; the focus on it lapses.

**The focus** (`focus.cc`). Exactly one focused thing at a time:

| Field | Meaning |
|---|---|
| `handle` | The focused object, or none |
| `source` | `auto`, `step`, `near`, `screen` (and `wheel` when a wheel picked the target) |
| `chosen` | True for `step`, `near`, `screen`. The automatic focus never replaces a chosen focus |
| `chosen_at_tile` | Player tile when chosen, for the lapse rule |

- Output: native outline via `set_object_highlight(FGP_HL_FOCUS)`, the overlay name label with the A badge and live verb (`query_target`), and "[A] <verb>" beside the label (hud, G02c). With no focus there is no A badge and A does nothing.
- **Lapse.** A chosen focus stays until another choice, B, the thing is gone or off screen, or the player has walked `focus.release_hexes` (5) since choosing **and** the thing is beyond `ambient.radius_hexes`. Then the automatic focus resumes.
- **Press guard.** If the focus changed **automatically** within `ambient.press_guard_ms` before an A press, A goes to the previous focus if it is still valid.
- **Invariants (tested):** the outlined object is always the object A acts on; with no input, focus never changes.

**Automatic focus** (`ambient.cc`, `ambient.enabled`). Unchanged from v3:
- Candidates within `ambient.radius_hexes` of the player.
- Score `hex_distance + ambient.angle_penalty_hexes × sin²(Δheading)`; beyond `ambient.back_angle_deg` (110°) only candidates within `ambient.back_radius_hexes` (2) count. The heading is the walk direction, or the last one when standing.
- A newcomer must beat the incumbent by `ambient.switch_margin_hexes` for `ambient.switch_ms`. Standing still never changes it.

**Stepping** (`cycle.cc`, `target.prev` / `target.next` on D-pad ←/→, A#31).

| Aspect | Rule |
|---|---|
| Order | `cycle.order`: `distance` (hex distance, nearest first, ties clockwise from screen-up), `clockwise`, or `left_to_right`. Combat and `targeting.attack`: three **groups** in order (living conscious hostiles, other critters, objects), each ordered by the same rule; the first selection of a turn is `query_handle("combat.last_target")` if valid, else the nearest hostile in line of sight |
| Start | From the current focus: → the next farther, ← the next nearer. With no focus: → the first, ← the last |
| Frozen order | Snapshotted at the first press. Kept until `cycle.freeze_ms` after the last press or until the player has walked `cycle.freeze_hexes`. Newcomers append at the end; vanished entries drop out. It never reshuffles while stepping |
| Wrap | After the last comes the first, with a bump tick. In combat, crossing from the last hostile into "others" gives a tick and a short "Others" label |
| Feedback | The normal highlight moves; "3 / 7" beside the name for 2 s (`cycle.count_label`) |
| Repeat | Navigation repeat (§3.2). Stepping never acts |
| Filter | `cyc::step_filter()` (pure) narrows the set before it is ordered, outside `targeting.use` (there an empty container is a valid target for a skill or an item). `cycle.empty_loot` (default `off`): `demote` maps each group `g` to `2g + empty`, so empty containers and empty corpses (`candidates::is_empty_loot`: a container, or a dead critter, without `FGP_OF_HAS_LOOT`, and never one with `FGP_OF_LOCKED`: owner, 2026-12-24, so the filter does not leak what a locked container holds; the adapter sets that flag from the engine's `objectIsLocked`, which `objectUseContainer` also checks before it refuses with "It is locked.") go last within their group (exploration: after everything; combat: after the other objects, before Ground); `skip` leaves them out, except those browsing cannot reach (`sel::unpointable`: behind a nearer thing within `select.tie_deg`, or beyond `select.radius_hexes`), which stay, last within their group, so nothing becomes unreachable on the pad. A `cyc::Filter` (`All`, or `Loot`: only `candidates::is_lootable`, for loot-only stepping: ground items, containers and dead critters with `FGP_OF_HAS_LOOT`, and containers with `FGP_OF_LOCKED` whatever they hold, owner F8, the same no-leak rule; always with a default action) is passed per press; a press with another filter than the frozen order's resets the order. `target.next/prev` step with `All`, `target.next_loot/prev_loot` (the `world.loot` overlay, T3.3) with `Loot`; both page while the right stick points; an empty loot set bumps `nothing` and toasts "Nothing to loot"; `Loot` in combat or `targeting.use` (only through a user binding) bumps `no_loot_here` and steps nothing. `focus::Info` carries `step_count` and `step_filter` (the dump's `step.count` / `step.filter`). The audits' `loot_stepping` gate (exploration scenes) holds the button `bindings::physical_button_for_held(ctx, "world.walk", "target.loot")` returns, steps a round each way over `step_set(ctx, Loot)` (every visit `is_lootable`, each once, `step.count` = n), and checks that the next plain step after the release counts the full stepping set. The module's set itself stays whole: browsing, the automatic focus, lapse and draw see every candidate, so pointing still reaches an empty container. `focus::step_set(ctx, filter)` returns the filtered set (the audits' stepping gate uses it; their pointing gate also fails a candidate that pointing cannot reach and that is not in the stepping set). Changing `cycle.empty_loot` needs no reset: under `skip` the dropped entries fall out of a frozen order as vanished ones do |

**Browse** (`select.cc`, A#17). **UX v4.3 (2026-12-21): started by a bare push of the right stick** wherever the context gives it the `select` role (`world`, `combat.turn`, `combat.wait`, both targeting contexts): `world/focus.cc stick_browse` begins a browse when the stick passes `select.engage`, ends it when `Browser::update` reports the stick centred (the latch keeps the last highlight, so the release chooses it), cancels it on B (`world.cancel`) or when a held button aims with the right stick (RB / Menu wheels), and starts at most one browse per push. Below, "LB down" reads "the push that starts the browse" and "LB release" "the stick centring". The older held mode (`select.browse`, the `world.select` overlay) is kept for layers that bind it and is unbound by default. **It draws nothing but the focus highlight, its name label and "[A] <verb>".**

1. **On LB down**, snapshot:
   - the set `S`: candidates on screen with `hex_distance ≤ select.radius_hexes` (0 = no limit, the default). In combat and targeting the context's target set is used.
   - the origin `O`: the player's own hot point, computed from its sprite rect (`enum_objects(FGP_Q_SELF)`) the way the adapter's `hotPoint` places it (middle column, 3/5 down), also when the camera is panned and the player is off screen; without that rect `player_x/y` (hex centre), and the view centre only with no player position (`player_tile < 0`).
   - the previous focus `F0`.
   - If `S` is empty: bump plus the toast "Nothing here"; the mode stays active but inert.
2. **Pages.** `S` sorted by screen distance from `O` (hex distance, bearing, handle break ties). `select.max_slots` = 0 (the default): one page with everything. Otherwise pages of `max_slots`; D-pad → / ← while LB is held change page; the state JSON's `browse.status` reads "1–12 of 31" (nothing draws it).
3. **Bearings.** For each candidate, `θ = atan2` (screen pixels, clockwise from screen-up) from `O` to its hot point (the same kind of point as `O`). `θ` is never moved. A candidate is *shadowed* when a nearer one lies within `select.tie_deg` of it (pointing at it highlights the nearer one; D-pad steps reach it). Slices (state JSON, audit) are the stick angles nearest to each bearing.
4. **Stick.** The right-stick angle is smoothed over `select.smooth_ms`. It engages at `select.engage` and lets go below `select.release`. Engaged, the highlighted candidate is the one whose bearing is closest to the stick, provided it is within `select.max_angle_deg`; of those within `select.tie_deg` of that closest one, the nearest. Otherwise nothing is highlighted, the focus highlight shows `F0`, and `browse.status` reads "Nothing that way" (state JSON only). Moving from A to B needs B to be closer by `select.hysteresis_deg`, capped at half the angle between A and B.
5. **Stability.** Angles are recomputed only when the stick itself moves (angle change above the hysteresis), never because things or the player moved.
6. **Release.** If the stick was engaged within the last `select.latch_ms`, the highlighted thing becomes the chosen focus (`source = browse`). If the stick is centred, the highlight has already returned to `F0`, and releasing changes nothing.
7. **While held:** the left stick still walks (or moves the destination); A, X, Y, RB and RT are ignored; B restores `F0` and ignores LB until released.

The algorithm is a pure function of (page, origin, stick history, tunables) so the audit (§6.7) can replay it offline on scene dumps.

**Status: implemented by P01** (`src/world/{focus,ambient,cycle,select,geometry}.{h,cc}`, module `world_focus` after `candidates`, before `overlay`; the headers are the authority). Notes:
- **Source names.** `auto`, `step`, `browse` (v5 merged near/screen), `wheel` (for `focus::choose`, Q01/X01). `chosen` is true for `step`, `browse`, `wheel`.
- **Set.** `interactable` in exploration; `targets` when the chain descends from `combat.turn` or `targeting.attack` (stepping then orders by target group). The combat "last target first" rule and the Ground pseudo-candidate stay with X01.
- **Outside the world contexts** (a screen, someone else's turn) the outline is hidden and the focus kept; a map change clears it. The automatic focus acquires once per map (and after B or a lapse), otherwise it changes only while `FGP_PF_MOVING`. Heading and walked distance come from player tile changes (`query_tile` of both tiles: the on-screen direction), so they need nothing from the walk module.
- **Score.** `hex + penalty × sin²(off)` up to 90°, the full penalty beyond; beyond `ambient.back_angle_deg` only within `ambient.back_radius_hexes`. With no heading yet, hex distance only.
- **Press guard.** `focus::press_target()` is the A entry point for A01: within `ambient.press_guard_ms` of an automatic change it puts the focus and the outline back on the previous thing (if still valid), so the outline never disagrees with what A acts on.
- **Browse details.** Bearings are the true screen bearings from the player's hot point to each thing's hot point (select.h "THE RULE"); no spreading. The scene dump's `player.rect` lets the offline audit use the same origin. The stick angle is a vector average with time constant `select.smooth_ms`; the hysteresis is capped at half the gap between the two bearings, so a stick held on an unshadowed thing's bearing always reaches it. Bearings are fixed at LB down and never recomputed while LB is held. D-pad paging (only with `select.max_slots` > 0) wraps. LB release before the gesture threshold still ends browsing (held mode Exit).
- **Drawing.** The focus label (debug font, `overlay.focus_color` on `overlay.focus_rim_color`) above the sprite, with "3 / 7" for `cycle.count_label_ms` (new tunable, 2000) after a step; no hint line (G02c): "1-12 of 31" and "Nothing that way" are in the state JSON only (`focus::browse_status()`). `focus::label_rect()` tells the hud where to put "[A] <verb>".
- **State JSON** `modules.world_focus`: `handle`, `name`, `source`, `chosen`, `shown`, `shown_style`, `set`, `set_count`, `walked`, `lapse_walked`, `heading_deg`, `ambient`, `step.{frozen,pos,count,order}`, `browse.{active,page,pages,total,engaged,stick_deg,highlighted,nothing_that_way,status,slots}`, `drawn_items`, `counts.*`. Events: `world_focus` on every change, `bump` (`wrap`, `nothing`, `one_page`), `toast`.

**Survey.** While LT is held (§3.9), every candidate gets `FGP_HL_FAINT` and a small name label; the focused one keeps its full label.

**Combat specifics.** The same focus is the combat target. A "Ground" pseudo-candidate is appended to the target list only when `query_int("combat.tile_attack_legal")` is true; it means the destination hex, without the reach fence (tier 3, UX §5.4).

**Approach and reach (T3.2).** The host reports `FGP_RADIAL_APPROACH` in `query_object_actions` only while it would start a move now (in combat, on the player's turn, a living critter that is not adjacent, AP + free move left); the wheel's down-right wedge sends it as `FGP_CMD_RADIAL_PICK`. The fallout2-ce adapter runs it as a mouse move-click on the critter's own hex (`dudeMoveToTile(obj->tile, run)`: the mouse's AP + free-move budget, its Shift/Running walk-run choice, and the engine's stop on the hex before an occupied destination). The action `combat.approach` (unbound by default) sends the same entry after the attack press guard. The library never chains an attack. For the target panel, `query_int(name, target tile)` answers `combat.approach.steps` / `.ap` (the engine's requireEmptyDest-0 path minus the last hex; AP after free move) and `.landing_steps` / `.landing_ap` (`dudeMoveGetLandingTile`, what a press walks now), and `combat.melee_mode` (arg ignored) says whether the current mode is melee or unarmed. The combat module asks the path figures only when (target, its tile, player tile, AP, map generation) changes, and again at each turn start. `walk.run_source` does not apply to the approach.

**As built (X01).** Module `combat` (`src/world/combat.{h,cc}`, after `world_act`; the header is the authority):
- Actions in `combat.turn`: `attack.fire` (RT tap; with `hold.aimed_shot_on_hold` off, RT press), `attack.aimed` (hold RT), `combat.end` (Y hold-to-confirm). `FGP_CMD_ATTACK` (phase `COMBAT_TURN`) on `focus::press_target()` only when it is a living critter (any other focus: bump `not_critter`, nothing sent, not the item button either; owner feedback 2026-12-21: RT kept attacking doors); arg 1 aimed; arg2 1 when the target lacks `FGP_OF_HOSTILE` and `combat.confirm_nonhostile` is on: the host shows its own Yes/No box (entry No). No target: the press only selects `first_target()`. A focus replaced automatically because the old target died or left (not a turn-start pick over a thing still there) drops presses for `combat.retarget_guard_ms`. `combat.end`: `query_int("combat.can_end")` 1 → host `end_combat`, else `end_turn`.
- First selection (`combat::first_target`, pure): `query_handle("combat.last_target")` if a living critter in the set, else the nearest living conscious hostile with `FGP_OF_IN_LOS`, else the nearest hostile. `world_focus` uses it as the automatic focus in combat (no walking heuristics): at turn start unless the focus is chosen, and whenever there is none. Stepping from the last hostile into the others emits `bump` `others` and adds "Others" to the count label.
- Panel: `query_target` → "75%  4 AP" + "blocked" / "out of range" below the name label (`combat.panel`); not while the right stick browses (browsing draws only the label and its badge).
- Ground: `combat::kGroundHandle` (`~0`), offered by `candidates(Targets)` last (group 3) while the turn's `combat.tile_attack_legal` was 1, `combat.ground_target` is on and the destination is shown; no outline; RT queues `FGP_CMD_ATTACK_TILE` with the destination tile; the wheel and tap A treat it as no object. The reach fence is not lifted for it yet. The fallout2-ce adapter reports 0.
- Tap A on a living hostile in combat does nothing (no `[A]` badge either).
- State JSON `modules.combat`: active, target, panel, can_end, tile_attack_legal, ground, last{type, target, aimed, confirm, tile}, counts{attacks, aimed, selects, dropped, end_turns, end_combats, ground_attacks}.
- Exploration (`world.walk` binds RT tap `attack.fire`, hold `attack.aimed`): RT never attacks (owner feedback 2026-12-21; X01 had RT attack a focused critter or door here, which hit doors all the time). Tap RT queues host `use_active_item` (the item button; with a weapon or unarmed the engine then enters combat without an attack, fallout2-ce `interface.cc` `_intface_use_item`), hold RT does nothing. Attacking starts from combat (hold Y, or the item button), the action wheel has no Attack slot. The `targeting.attack` context is not used.
- Ground: the fallout2-ce engine attacks only objects (a critter or a door), never a hex, so its adapter reports `combat.tile_attack_legal` 0 and Ground never shows there.
- **Turn boundaries (B3).** The library ticks only from the engine's input poll, and in combat that poll runs only during the player's turn (measured by the T1.5 soak: `context.entered.combat.wait` 0, `camera.counters.centers` 1, `dest.measure.clears.turn_end` 0). So no tick sees `combat.wait` between two player turns. The host sends `fgp_notify(FGP_N_PLAYER_TURN_END)` (appended in API version 2) right after the player's turn stops taking input and `FGP_N_PLAYER_TURN_BEGIN` right before the next one does (fallout2-ce: around `_combat_input()` in `_combat_turn`). The `context` module counts them (`modules.context.turn_notify.{begin,end,generation}`) and `context::turn_generation()` changes on each. It changes no context. `camera`, `world_focus`, `combat` and `dest` compare it with the value they saw last; on a change they do what a tick out of the turn would have done: the camera treats the next `combat.turn` tick as a turn start (`camera.recenter_on_turn`), the focus re-picks its automatic target and cancels a browse, `combat` re-reads `combat.tile_attack_legal`, and a shown destination is cleared with `turn_end`. A host that sends neither keeps the old behaviour. Since F1 the host also ticks during the other turns (below), and the notifications still cover turns with no tick (combatants that never animate).
- **Enemy-turn ticks (F1, owner decision).** fallout2-ce ticks the library once per frame in its animation wait loops `_combat_turn_run` and `waitForGorisAnimation` and in the HP/AC counter animation (`gamepadAdapterCombatWaitTick`), never inside the player's `_combat_input` (between the B3 notifications) and never outside combat, so the base context during an enemy turn is `combat.wait`, the overlay is drawn from live state and the gesture engine keeps tracking the pad. After that tick the host runs `fgp_safe_point(FGP_PHASE_COMBAT_WAIT)` (appended in API version 4). Vanilla reads no player input in an enemy turn (`gameUiDisable(1)`: keyboard and interface bar off) except the mouse's map edge scroll (`_gmouse_scrolling_enabled`, `gameMouseRefresh` ticker), so: only `FGP_CMD_SCROLL_MAP` carries the `COMBAT_WAIT` bit (camera pan under LT, follow, return); the bindings queue **drops** everything else queued meanwhile at that safe point (`modules.bindings.wait_dropped`) and toasts "Enemy turn", instead of keeping it for the player's next turn; the camera ignores tap LT and the look-toggle double tap in `combat.wait` (`camera.counters.wait_ignored`) and keeps an automatic recentre pending until the player's turn. The adapter adds a second guard: while the wait tick runs, `inject_key` is dropped and `perform` runs only a scroll, only while the engine's edge scroll is on. A turn change (`combat.turn` ↔ `combat.wait`) is not a release by default: `combat.release_on_turn_change` (default false, today's behaviour) keeps the overlays and calls no `reset_all`; on, both changes call `reset_all(TurnBoundary)` (and a B3-only boundary does once). `modules.context.turn_notify.{changes,resets}` count them. Not ticked: the end-turn button slide at combat start and end (once per fight). Measured (soak, wait-live): see `harness-scripts/saves.md`.

### 3.8 Stick-walk (`world.walk`)

UX §1.3 contract. All values are `walk.*` tunables.

1. **Projection.** Each update projects a screen point `walk.lookahead_hexes` (4) hex-widths from the player's screen position along the stick angle, and converts it with `screen_to_tile`.
2. **Validity.** `query_tile`: walkable **and** `in_scroll_bounds` (the clamp uses the scrollable area, not the current view, so walking works while the camera is panned away). Otherwise shorten hex by hex along the ray. If nothing is valid → `STOP_MOVE`.
3. **Detour limit.** `query_path`: reject if `length > walk.detour_factor (1.5) × straight + walk.detour_add (2)`. Then try the two rays at ±`walk.slide_deg` (≤ 60°) for a wall-slide. Otherwise stop.
4. **Re-issue cadence.** Issue `MOVE_TO_TILE(run = deflection ≥ walk.run_on (0.75), release at walk.run_off (0.65), or Always run; with walk.run_source = game_pref and the game's Running preference on (query_int "prefs.running", asked once per tick and only then) the band is walk.pref_run_on (0.35) / walk.pref_run_off (0.25) instead, so a light push walks and a fuller one runs (F3, the mouse's Shift inverted onto deflection); never run when sneaking forbids it)` when:
   - no move is running, or
   - the angle changed by > `walk.reissue_deg` (20°), or
   - ≤ `walk.reissue_remaining_hexes` (2) remain, or
   - walk/run changed.

   Minimum interval `walk.min_issue_ms` (120).
5. **Release** → `STOP_MOVE` (stop at the next hex).
6. **Interrupts.** Any screen, dialogue or combat start stops walking and requires the stick to return to neutral.
7. **Exit grids.** Walking onto one leaves the map, as a click would. No guard: the owner declined the T2 exit-grid guard (2026-12-19). Map changes during a walk are counted in the measurements.
8. **Measurement hooks** for the walk report (§6.6): every issue, its acceptance or rejection with the reason, position per frame, and stop events.

**As built (W02, `src/world/walk.{h,cc}`).**
- "Hexes" are lattice hexes (`hex_length` on `data/profiles/hex.json`), so the look-ahead is the same number of hex steps in every screen direction.
- Points that fail the detour limit also fall back to the next shorter point on the ray, so pushing at a wall walks up to it; slides are tried only when the stick's own ray has no point. Path queries per attempt are capped (8).
- The clamp also applies to the **path**: every hex of the accepted path must be `in_scroll_bounds`. Without EDG data the host's bounds are lines of scroll-blocker tiles (W01 pitfall 6); the first live run crossed such a line in Arroyo and took the temple exit grid.
- With no valid destination the walk is *blocked* until the stick turns by `walk.reissue_deg`, walk/run changes, or `walk.blocked_retry_ms` passes.
- A re-issue onto the running destination, or a "remaining" re-issue whose path is not longer than what is left, is skipped: live, a 2-hex destination by a wall otherwise restarted every 120 ms without the player entering a hex.
- Tap A (`world.interact`) or a wheel pick while walking hands over: no stop, no further destination, the left stick gated until neutral.
- Hooks: `walk::Observer` (issue, stop, frame records), `walk::measure()` aggregates, state JSON `modules.walk.measure` (bounds violations with tiles, stuck, overshoot and latency samples, rejections by reason), `{"event":"walk"}` events and `report::add("walk", ...)`.
- Exit-grid guard (item 7): dropped by owner decision, not to be built.
- **Exit grids pass the clamp** (owner bug "impossible to approach area exit grids with the stick"). Fallout 2 maps without EDG data put their exit grids beyond the scroll-blocker line (Klamath downtown: the line about five hexes short of the grids), so the path clamp above refused every way out, and the slide rays then walked the player along the line. Now a destination on an exit grid, and a path that enters one, pass the clamp (an exit grid is `query_tile`'s occupant with `query_object` kind `FGP_OBJ_EXIT_GRID`): the engine changes the map on the first exit-grid hex entered (`objectSetLocation`, object.cc), as after a click. When the clamp refuses every point of the stick's ray, the ray is followed past the look-ahead (up to `FGP_PATH_MAX_TILES` hexes, before the slide rays) to the first exit grid along it. No new tunable; where no exit grid lies along the stick, the line holds as before. Out-of-bounds hexes of such a path are counted as `exit_path_frames`, not bounds violations; `exit_moves` and `exit_reach` count the moves. Live: `harness-scripts/fo2/exit-grid-walk.fgps` (temple foyer, a map change) and `exit-grid-walk-worldmap.fgps` (Klamath, the world map).
- **The view rule** (owner bugs "can't approach Tandi in NCR using stick", "can't leave the room using stick"; owner saves, local fixtures `fo2/ncr-tandi-owner`, `fo2/cant-leave-room`). The NCR council map (map 43, no EDG) has a line of scroll-blocker objects between the hallway and Tandi's office, and another through a side room's doorway. Scroll blockers only limit the camera centre (`tileSetCenter`, tile.cc); the pathfinder and the move ignore them (`pathfinderFindPath` with `_obj_blocking_at`, animation.cc and object.cc: only critters, scenery and walls block, and a scroll blocker is a misc object, `MiscProtoTypeId::Id0x0C`, `_obj_scroll_blocking_at`), so a click walks in. The path clamp refused every path across the line (`path_bounds`), so the stick stopped in the hallway and slid along the line inside the room. Now (`path_clamp_ok`, `path_view`): a path whose hexes are all on screen passes, across a line too (`cross_moves`; its hexes on the line are `cross_path_frames`, not bounds violations). A path leaving the screen passes only when it is in bounds and the camera is not following the player (look, parked, return, or `camera.follow` off): a following camera keeps the player near the view centre, so leaving the view means the camera is held at a scroll limit, typically with the player past a line where tiles count as in bounds again; no click reaches there either. View = the camera module's (screen width, twice the camera centre tile's y). No new tunable. Live: `harness-scripts/fo2/ncr-tandi-walk.fgps`, `cant-leave-room-walk.fgps`.
- **R02 changes** (found by the live walk report):
  - A change of direction or of walk/run while a move of ours runs is sent on the tick the player enters a hex, waiting at most `walk.reissue_hex_wait_ms` (600; 0 = at once, the W02 behaviour). A new move restarts the hex in progress, so a stick turning every 300 ms re-issued mid-hex every time and the player stood on one tile for over a second (a stuck state, Arroyo village).
  - Fork (`dev/walk-stop-no-repath`): a `MOVE_TO_TILE` move, and a move shortened by `STOP_MOVE`, end on their tile when the next hex becomes blocked (`ANIM_SAD_KEEP_PATH`), instead of the engine re-pathing to the old target. That re-path ignores the scroll limits (the player stood on a scroll-blocker tile in Vault City, then took the exit grid) and undid stops (W01 pitfall 4). The walk then sends a new, validated destination. Click moves re-path as before.
  - **Seamless re-issue (T3.1, `walk.seamless`, default on since F2, owner decision).** T1.1 measured one standing frame per accepted mid-walk re-issue (re-issue pose drops 8.86 / 7.5 per 20 steady hexes, arroyo-village / junktown): the engine's clear stands the player (`reg_anim_clear` → `_anim_set_end` → `_dude_stand`) and the new move starts at the hex centre on frame 0. With `walk.seamless` on and the host answering `query_int("move.seamless")` = 1 (asked once per map), a re-issue over a running move of ours sends `MOVE_TO_TILE` with `arg2 = FGP_MOVE_RUN | FGP_MOVE_SEAMLESS` (API version 3; `FGP_MOVE_RUN` = the old `1`). Fork (`dev/seamless-walk`): `dudeMoveToTile(tile, run, seamless)` runs the vanilla clear-and-register sequence, but the running pad move (`ANIM_SAD_PAD_MOVE`, set only on `dudeMoveToTile` moves) ends without its stand (the engine's `ANIM_SEQ_NO_STAND`), and the new move's first step (`ANIM_SAD_CONTINUE`) keeps the sub-hex offset, rotation, frame index and frame cadence when the heading is kept; with a new heading it is placed on the hex centre as the vanilla start places it (a turn at the centre when within 4 px, else the vanilla mid-hex snap, `snapped`) but keeps the frame index and cadence, so no re-issue restarts the cycle at frame 0. A re-issue before the continued move's first step continues from the same snapshot (`chained`). Walk or run, the overloaded message, the sneak cancel, AP, doors and blockers come from the same engine code as before; a re-issue that starts no move gets the vanilla stand. Combat ignores the bit (dest moves never set it). Mouse moves (`_dude_move` / `_dude_run`) reset the state and never set the flags. Counters: `walk.measure.seamless_sent`; host JSON `walk.seamless`. Live (3 R02 runs per map, `-T walk-seamless`): re-issue pose drops on the steady legs 0 / 0 / 0 (arroyo-village) and 0.15 / 0 / 0 (junktown: one path end in the same loop as the re-issue), cycle resets 0, snap-backs 25–28 / 17–18 per run against 76–129 / 74–77 off; reports and numbers in `docs/plan/handover/reports/walk/README.md` ("T3.1 seamless re-issue"). `-T walk-seamless-off` (`data/presets/walk-seamless-off.json`) gives the plain re-issue for comparison runs.
  - **Run requests and the engine's run rules (F2, owner decision).** The pad asks for a run whenever the stick does (deflection, `walk.always_run`, the game's preference with `game_pref`), except while sneaking without Silent Running (`FGP_PF_CAN_RUN` clear: a run request would end sneaking, W01 pitfall 2). Overloaded or with a crippled leg the engine walks the run request itself (`animationRegisterRunToTile`, animation.cc), and overloaded it prints its own "You are overloaded." (`reportOverloaded`, message 8000 of `misc.msg`), as for a mouse run click. The mouse prints it once per run click; the stick re-issues several times per push, so a run request that repeats the accepted run of the same engagement carries `FGP_MOVE_RUN_REPEAT` (API version 5) and the fork skips the dude's message for it (`dudeMoveToTile(..., runRepeat)` sets a flag that `reportOverloaded` reads; nothing else changes, the walk is the engine's decision either way). The engagement ends when the stick is released or the walk loses its role, and when the walk decides to walk (below `walk.run_off`, or `walk.pref_run_off` with `game_pref`): the next run request is a new "click". Combat destination moves (one per A) never carry the bit. Counters: `walk.measure.runs_sent`, `run_repeats_sent`; host JSON `walk.runs.{requested,repeats,overloaded_skipped}`, `player.encumbered`. Live: `harness-scripts/{fo2,fo1in2}/f2-overloaded-run.fgps` on the `overloaded` fixtures.
  - The fork runs the animations between the library's tick and the safe point, so the player can enter a hex between choosing a destination and sending it. The engine then paths from the new hex. At the safe point the walk now queries the path again from there and holds it to the same clamp; if it fails, the move is dropped and the next tick chooses again (`walk.rechecked` counts these).

**Adapter primitives.**
- `MOVE_TO_TILE` uses the same native path a move click uses, so pathing, run rules and sneak behave identically. `arg2` carries `FGP_MOVE_*` bits: `FGP_MOVE_RUN` asks for a run, `FGP_MOVE_SEAMLESS` (only after the host answered `move.seamless`) asks the host to continue the running pad move's walk cycle (T3.1). `FGP_MOVE_RUN_REPEAT` marks a run re-issue of the same stick engagement, so the host gives its once-per-click run notices once per push (F2). The library's run request is gated by `FGP_PF_CAN_RUN`, which the adapter clears only while sneaking without Silent Running (`canRun`, `gamepad_walk.cc`); overloaded and crippled-leg players ask for a run and the engine's own rules walk them, with its "You are overloaded." (F2; before it the adapter's copy of those rules hid that message).
- `STOP_MOVE` clears the player's animation queue at the next hex boundary.
- `in_scroll_bounds` uses the map-edge bounds (`mapEdgeTileInBounds` when map edges are loaded, else the tile-scroll limits).
- These are **spike task W01** before the walk module. Its findings may add one small engine accessor.

### 3.9 Camera

UX §4.3 camera rules. All values are `camera.*` tunables. Fallout's engine **does not follow the player by itself**, so following is entirely ours, using `FGP_CMD_SCROLL_MAP` and `FGP_CMD_CENTER_ON` at safe points. No hook is needed.

| State | Behaviour |
|---|---|
| follow (default) | Exploration: keep the player inside `camera.dead_box` (100×75 at 640×480, scaled). Combat: keep the destination hex in view when one is shown, else the player, scrolling minimally. |
| look (LT held) | Follow suspended. LS pans (UX v4.3; `world.look` gives the left stick the `pan` role) at `camera.pan_speed` × deflection; tile-step scrolls are accumulated from sub-tile velocity. The character does not walk (nor the destination move); on leaving look the left stick is gated until neutral. **Survey**: every candidate gets a faint outline and a name label. |
| parked (after LT release) | The camera stays put. On the subject's next move, ease back over `camera.recenter_ms` (400), or immediately if already walking. Combat: the next destination step scrolls just enough. |
| tap LT | Recentre on the player now. In combat this also clears the destination. |
| always | An off-screen arrow at the screen edge points to the subject. Recentre on combat start and turn start (setting). |

Two paths. **Pixel path** (the host answers `query_int "camera.scroll_px"` = 1; `FGP_CMD_SCROLL_PX`, `host_state.map_offset_x/y`, API 6): follow, look, return, recentre and settle move the view in whole px each tick (design: `smooth-camera.md`). **Tile-step path** (no capability, or off the hex map): the original behaviour, below. Without the capability the camera is the tile-step camera unchanged, with one log line per session. `camera.follow` can be turned off (comfort).

In the tile-step path, easing is a sequence of tile-step scrolls over the ease time, because engine scrolling is discrete.

**As built (K01).** `src/world/camera.{h,cc}`, module `camera` after `candidates`; header comment is the contract. Steps are `mapScroll`'s (32 px in x, 24 px in y); the view centre comes from `query_tile(camera_center_tile)` and the view is the screen width by twice that centre's y. Look follows the `world.look` overlay (held LT, or pushed by `camera.look_toggle`); a pan step calls `gesture::mark_used` so the release is not a tap (`camera.tap_ms` is the LT threshold). The return spreads steps over `camera.recenter_ms` with the fraction carried; a refused scroll ends it (map limit). Survey uses Interactable (Targets in combat), skips a thing outlined `FGP_HL_FOCUS`, and labels with `rasterize_text`. Combat follows `camera::set_subject_tile` (for M02) else the player, with the same dead box. Adapter: `gamepad_camera.cc` steps `tileSetCenter(tile, 0)` per step (the engine's limits, no 33 ms rate limit) and redraws once. Scrolls run at `WORLD`, `COMBAT_TURN` and (F1) `COMBAT_WAIT` safe points; a recentre only at the first two, so in an enemy turn the LT pan, follow and return scroll but tap LT does nothing and an automatic recentre waits for the player's turn. The turn-start recentre runs at the first tick of the player's next turn (a tick out of the turn, or the host's B3 notifications). (That paragraph is the tile-step path.)

**Pixel path, as built.** Same file; `camera.h`'s header comment is the contract. The module works on camera-free px from an anchor tile (subject S, view centre C). S is low-passed by a critically damped filter (`camera.smooth_ms`, 0 = raw), snapped on a map change, a new anchor, CENTER_ON and a jump of more than half the screen height. Follow moves the view by the part of S − C outside the dead box, whole px towards zero (no overshoot), every tick. Look sends the pan accumulators as whole px (the fraction carries). Return, and the tap/turn recentre when `camera.recenter_ms` > 0, ease S − C to 0 with smoothstep, tracking the subject; in combat the tap/turn recentre ends on the player, not the destination (the CENTER_ON cut's target); a recentre ease that ends short (a refused `SCROLL_PX`, or the guard time-out with the player still off the view) falls back to the `CENTER_ON` cut. At rest (`camera.settle_delay_ms` with the player tile, `FGP_PF_MOVING` and the combat destination unchanged, and the view still) the view eases over `camera.settle_ms` to residual 0, i.e. a position vanilla can produce, once per rest, cancelled when the rest ends or the view moves by something else (mouse scroll). Follow picks the nearest grid position that keeps the subject in the dead box, else (a box under a step) the nearest, and waits for it; parked picks the nearest only (≤ half a step per axis), so the camera stays put after LT. A settle refused in an enemy turn (the adapter's gate) is retried at the next combat turn boundary. Then it holds there until the rest ends (the idle animation's point offsets never move it). Refusals (a SCROLL_PX that moved nothing) are held per direction at that (centre, player) pair, so a slide along a map limit keeps the free axis moving; a combat turn boundary forgets them. Host contract (grid step 32 x 24 in the whole-step geometry, applied synchronously inside `perform`, `map_offset` 0 for a view on a grid position): the `FGP_CMD_SCROLL_PX` comment in `fallout_gamepad.h`. The fallout2-ce adapter (`gamepad_camera.cc`) is described in `docs/design/smooth-camera.md`, "Engine → 3. Adapter". The values of `camera.smooth_ms`, `camera.settle_delay_ms` and `camera.settle_ms` are starting points; the owner sets them by playing. Trace (`harness/trace.h` item 8): px-per-frame histogram, max px/frame, Follow reversals per axis and `settle_ms_measured`, all measured from the frame records (the camera's `scroll_px_requested` counter is px asked, not px moved).

### 3.10 Combat destination hex (`dest.cc`, `hexgrid.cc`)

UX §4.4 "Destination hex" and §1.3 "Hex steps" are normative (A#2, A#32). The destination names a floor hex to walk to and nothing else: it never selects, highlights or acts on a thing.

**Fallout's hex lattice** (`hexgrid.cc`). Read from the engine's `tileToScreenXY` and its debug grid art (`tile.cc`, `_tile_grid`): hexes are **pointy-top**, drawn in a 32×16 box, and the six neighbours of a hex sit at these screen offsets (logical px, +y down):

| Neighbour | Offset | Screen angle |
|---|---|---|
| E / W | (+32, 0) / (−32, 0) | 0° / 180° |
| NE / NW | (+16, −12) / (−16, −12) | 37° / 143° |
| SE / SW | (+16, +12) / (−16, +12) | −37° / −143° |

The six "between" directions alternate two neighbours: N = NE, NW, NE, … (net (0, −24) per two steps), ENE = E, NE, … (net (48, −12)), and so on, giving **twelve directions** at uneven screen angles (0°, 14°, 37°, 90°, 143°, 166°, 180°, …). The lattice is **profile data** (`data/profiles/<p>/hex.json`, shared by fo2 and fo1in2; fallout1-ce uses the same grid), never engine tile arithmetic: the neighbour of tile `t` in direction `d` is `screen_to_tile(query_tile(t).x + dx, query_tile(t).y + dy)`.

**Stepping.**
- The destination appears on the player's hex when the left stick is first pushed (`dest.move`).
- The stick angle maps to one of the twelve directions. `dest.sectors`: `screen` (nearest true direction; N and S get wide sectors) or `even` (twelve equal 30° sectors in lattice order). The owner compares both.
- One step fires on engage, then steps repeat while held at a rate that follows deflection, up to `dest.step_rate` (12 hexes/s), with `dest.repeat_delay_ms` before the first repeat. For a "between" direction the first step goes to the neighbour closer to the stick angle, then they alternate.
- ~~`dest.motion`: `step` or `glide`~~: cut by the owner (2026-12-19). Only hex steps are built; `dest.motion` and `dest.glide_speed` are not tunables.
- Nothing glides on screen and nothing warps on release.

**Reach fence.** Before every step to hex `h`: `query_tile(h).walkable`, then `query_path(h)`: `reachable` **and** `ap_cost ≤ ap`. A failing hex is **skipped over** when a passing hex lies within `dest.skip_hexes` (default 1) further along the same direction (so a barrel does not wall off the hex behind it); otherwise the step is refused with a bump tick and a 2 px nudge of the destination tag. The fence is checked per step, so its cost is one path query per step at ≤ `path.query_hz`. The fence is off for the "Ground" pseudo-target (§3.7) and in the contingent path walk outside combat, where only `reachable` is required.

**Display.** The library places the engine pointer on the hex centre (`fgp_tile_info.x/y`) and calls `set_engine_cursor(1, FGP_CURSOR_MOVE)`. The engine then draws **its own hex cursor** (`msef000.frm`) and AP number, exactly as a mouse player sees it; the overlay adds only the tag below it ("A Walk 3 AP", from the same path query). When no destination is shown, the engine cursor is hidden. (`FGP_DRAW_HEX_OUTLINE`, §3.16, is not used for the destination.)

**Commit and clear.** A with a destination shown issues `FGP_CMD_MOVE_TO_TILE` (combat AP rules are native). It walks (`arg2` 0), unless `walk.run_source` = `game_pref`, the game's Running preference is on and `FGP_PF_CAN_RUN` is set: then it runs, as the mouse's move click does (`game_mouse.cc:1081-1093`), at the same AP. The destination is cleared by B, by a tap of LT, by the walk itself and at the end of the turn. Combat start shows no destination until the left stick is pushed again.

**Camera.** In combat the camera keeps the destination in view, scrolling only as far as needed (§3.9).

**Approach** (T2, action-wheel down-right wedge): walk next to the focused target, or as far towards it as the AP allows. Computed in the library from `query_path` to the target's six neighbour hexes, choosing the cheapest reachable one, truncated to the AP left.

**As built (M02).** `src/world/hexgrid.{h,cc}` (pure: direction for an angle in either sector mode, the alternation stepper, the host neighbour) and `src/world/dest.{h,cc}`, module `dest` after `candidates` and before `world_focus` / `world_act` / `camera` / `pointer_driver`; the headers are the authority. Notes:
- Active only in the base context `combat.turn`, in pad input mode. The first push shows the destination on the player's hex and steps at once; a change of direction steps at once; `dest.sector_hysteresis_deg` (4) keeps a direction until another is nearer by more than that. Repeat interval `1 / (dest.step_rate × deflection)`, and never sooner than `q / path.query_hz` after a step that made `q` path queries.
- Fence: `query_tile` valid, walkable **and `in_scroll_bounds`** (the camera must be able to show it), then `query_path` reachable with `ap_cost <= ap`. The player's own hex passes (cost 0). Results are cached per hex until the player's tile, AP or map changes; then the shown destination is checked again and cleared if it no longer passes ("lapsed", e.g. AP spent on an attack). A refused step keeps the destination and the alternation, emits `{"event":"bump","module":"dest"}` and nudges the tag `dest.bump_nudge_px` towards the step for `dest.bump_nudge_ms`.
- Claims: tap A with a destination queues `MOVE_TO_TILE` (phase `COMBAT_TURN`, walk, or run with the game's Running preference under `walk.run_source` = `game_pref`) and `world_act` skips its interact; B clears it and `world_focus` keeps the target (`dest::claimed`). Also cleared by tap LT, the player moving, leaving `combat.turn`, a map change and mouse input mode; after any clear the stick must pass through neutral. Overlays (LT look, LB browse, the hold-A wheel) keep it.
- Display: pointer placed on the hex centre only while it is inside the view (screen, above twice the camera centre's y), else the engine cursor is hidden; `camera::set_subject_tile` is set on change only. The hud draws "[A] Walk n AP" centred below the hex instead of the focus badge (A walks then).
- Measured live (fo2 Temple of Trials, fo1in2 Vault 13 cave): at most 2 `query_path` calls per step (1 without a skip-over), the per-turn cache answering most repeats; the engine's `path_us` (host JSON `walk`) 6-31 µs per query, mean 16-21 µs. The engine's own AP preview of the hex cursor is in the host JSON (`hex_cursor.preview`, fork hook `gamepadAdapterNoteHexPreview` in `game_mouse.cc`); in both live scripts the AP spent by the walk equals it.

### 3.11 Path line (combat widget): dropped (owner, 2026-12-19)

Not built and not scheduled. The text below is kept as history.

- **`pathline.cc`.**
  - Caches `query_path` results per (player tile, target tile) and calls it at ≤ `path.query_hz` (15) only on hex change. The destination's reach-fence query (§3.10) fills the same cache, so the line costs no extra query.
  - Draws `FGP_DRAW_POLYLINE` through the hex centres: 2 px amber with a dark rim.
  - The part beyond the current AP is dimmed (it cannot occur in combat while the fence is on, but it can for "Ground").
  - Used by the combat destination (T2).
  - The path drawn is the one the engine will walk, because it is the engine pathfinder's output.

### 3.12 World map (`worldmap.cc`)

UX §4.16 is normative (A#22). Context `worldmap`. **There is no marker.** One chosen place at most.

| Input | Effect |
|---|---|
| LS | **Steer the party.** While deflected past `stick.menu_engage`, issue `FGP_CMD_WORLDMAP_TRAVEL` to the party position plus `worldmap.steer_lookahead_px` along the stick angle, clamped to the world. Re-issue when the angle changes by more than `worldmap.steer_reissue_deg`, when less than half the look-ahead remains, and at most every `worldmap.steer_min_issue_ms`. Release → `FGP_CMD_STOP_MOVE` at the `WORLDMAP` safe point (stop travelling). Steering clears a chosen place. Works over unexplored squares. |
| Settling | When the party stops with its position inside a known place's circle (`worldmap.settle_px`), that place becomes chosen, so A enters without exact steering. |
| D-pad ← / → | Previous / next **known place** (`enum_map_points`), ordered by distance from the party, nearest first, frozen like §3.7 stepping. The place's circle gets an overlay ring (radius `worldmap.settle_px`), its name and the A glyph; the list's focus moves to the row whose `item_key` answers the place's id (WM1: the list graph's own identity query, so no extra round trip; `query_int("worldmap.list_index", id)` gives the position in the whole list, in the state JSON). A row scrolled out of the list is not synced. |
| D-pad ↑ / ↓ | The location-list focus graph (scrolling list, then Town/World). Focusing a list entry also chooses that place. One selection throughout. |
| A | With a place chosen: travel to it (`WORLDMAP_TRAVEL` to its coordinates). With none chosen and the party on a location: enter it. While travelling to a chosen place: stop. |
| X | Town/World |
| LT + RS | Scroll the map (`FGP_CMD_WORLDMAP_SCROLL`); tap LT centres on the party |
| B | Stop travelling; otherwise clear the chosen place |
| RS alone, LB, RB | Nothing. No browsing or action wheel here: stepping and the list reach every place |
| Cruise (T2) | A while steering latches the heading; any stick movement, A or B ends it |

The camera keeps the party ≥ `worldmap.edge_margin_px` inside the view while steering.

**Contingent replacement** (UX §4.16 "Mechanical risk", §5.4): if steering cannot be made to work mechanically (stuck states, positions off the map), a destination chosen **by map square** with the left stick, snapped to the squares the map already draws, stepping square by square like §3.10. Designed here, not built, and the owner is told before it is.

**Adapter.** A ~20-line accessor block in `worldmap.cc/.h` for `query_worldmap` and `enum_map_points` (the state is `static`), plus the travel and stop entry points used by `perform` at the `WORLDMAP` safe point: setting a destination the same way a map click does, and stopping travel. As built (WM1, fork `dev/gamepad-wm1`): `wmGamepadView`, `wmGamepadPlaces`, `wmGamepadTravel`, `wmGamepadStopTravel`, `wmGamepadListIndex` in `worldmap.cc`, wrapped by `src/gamepad/gamepad_worldmap.cc`. A place's coordinates are where its list button sends the party (`wmAreaGetMarkWorldPos`). `FGP_CMD_WORLDMAP_TRAVEL` to within the map's click radius (5 px) of the party is the map's click on the party: it **enters** the location the party is on (town map if visited, else its first map), so A's "enter" needs no command of its own and steering never sends a destination that close. The town map (`wmTownMapFunc`, same window) is tagged `townmap` with `GamepadScreenScope`; query `townmap.area` keys its focus memory. Harness-only host actions `worldmap` and `worldmap_all` leave a map for the world map. Settling and the stuck/off-map/runaway counters are in `src/world/worldmap.h`.

### 3.13 Use-on and attack targeting

**There is no marker in either context** (UX v3). The left stick does nothing in them.

**`targeting.use`** (UX §4.5):
- Entered when the engine waits for a use target (the cursor mode and `use_on` condition), or from library flows (Skilldex from the shortcuts wheel).
- Candidates by mode (UX table). **Self first** for First Aid, Doctor and usable items.
- First selection: the current exploration focus if legal, else Self, else the nearest.
- Choosing: D-pad ←/→ stepping and browsing (§3.7) over the legal set only. If play finds a legal target the list misses, the list rule is corrected; no free marker is ever added.
- A applies: `FGP_CMD_USE_SKILL_ON` / `FGP_CMD_USE_ITEM_ON` for library flows; when the engine itself is waiting, one click on the target's hot point in the engine's use mode, so native rules apply. B cancels at no cost.
- When entered from the action wheel with a known object, the context is skipped entirely.
- **Built (U01)**, module `world_use` (`src/world/use.{h,cc}`, between `candidates` and `world_focus`). The mode and label come from `query_text("use.mode")` / `("use.label")` (no answer = item mode). The set is enumerated with `FGP_Q_INTERACTABLE | FGP_Q_SELF | FGP_Q_SCRIPTED | FGP_Q_ONSCREEN_ONLY` and filtered per mode; `FGP_Q_SCRIPTED` / `FGP_OF_SCRIPTED` add scenery that only has a script (a scripted well or console takes items without being "usable"). Self is listed as "Self" on hex 0 and comes first in the step order (group 0); stealing lists containers last. Browsing never offers Self (it sits on the browse origin); stepping does. The badge reads "[A] <label>". **A sends the direct command in every case** (`FGP_CMD_USE_SKILL_ON` / `FGP_CMD_USE_ITEM_ON`, `arg = -1` = "what the engine's use cursor is waiting with"): a click on the hot point was tried first and lost targets whose hot point lies in the engine's clipped map edge; the adapter mirrors the engine's click branch (combat AP charge for items, a refused skill keeps the mode), so the native rules still apply. B runs host action `cancel_use` (back to move mode, nothing spent).

**`targeting.attack`** (designed, not built: exploration RT never attacks, see §3.7 Combat specifics):
- The target list: every on-screen critter, hostiles first, then attackable objects; chosen by stepping or browsing.
- RT or A attacks, with the non-hostile confirm. B leaves.
- Aimed shot: hold RT → `FGP_CMD_ATTACK(arg = 1)`. If the weapon cannot aim, the engine shows its native refusal.

**Target panel** (`query_target`): name, hit %, AP cost, and "blocked" / "out of range". Outline colour and bracket shape differ by hostile, neutral and party.

### 3.14 Wheels, library screens

**Wheels** (`wheel.cc`, UX §2.4/§2.5/§4.10, A#10). In the world exactly two: the **action wheel** (`radial.open:object`, hold A or hold RB) and the **shortcuts wheel** (`radial.open:shortcuts`, hold Menu). On focus screens, the **item wheel** (`radial.open:item`, hold A in the inventory). All use one widget; the action wheel is the same (slots, labels, target) whichever button opened it.

- **Item wheel.** Opens on the focused node's `hold_wheel` (screen file): `focus::wheel_target` snapshots the target and evaluates each verb's `when` rule; `data/wheels/item.json` places the verbs. Its context `radial.item` (parent `ui`, so the focus runtime keeps the screen) blocks every input but the left stick, A and B. A pick hands the verb id back to the focus runtime (`focus::run_wheel_verb`), which runs its activation on the same target if it still has focus. `menu:<query>` verbs pick an icon of the engine's own press-and-hold menu with the held pointer: `hold_menu.prepare`, press, wait for `<highlight>.count`, step `pointer.menu_step_px` at a time until `<highlight>.index` is the icon `<query>(element code)` names, release, `hold_menu.restore` once idle; past `pointer.menu_timeout_ms` it heads for the last icon (Cancel). A node without `hold_wheel` opens nothing: the hold runs its A activation. The older `nav.hold_menu` (the player steers the held menu) stays implemented and unbound.

- **Slots are data.** `data/wheels/object.json` maps verbs to the eight directions (Up default action, Right use item, Down use skill, Left look, Up-right push, Up-left rotate, Down-right approach, Down-left adapter/mod verb). `data/wheels/shortcuts.json` maps eight `host:` actions (Inventory, Skilldex, Pip-Boy, Automap, Rest, Quick load with confirm, Quick save, Character with a level-up badge). Entries an object does not offer are **dimmed, not removed**.
- **Content.** Action-wheel entries come from `query_object_actions`; the library places each by its verb into the data slot. Icons come from `fetch_icon` (the player's game data). With no focus, the wheel targets the player (Rotate, Look, Use item on self, Use skill on self). Shortcut entries that are illegal in combat are dimmed.
- **Steering.** Action wheel: the aim stick of the opening button (**A → left**, **RB → right**). Shortcuts wheel: `wheel.steer` (`either` default, `left`, `right`). Deadzone `radial.deadzone` (0.5); the highlight latches `radial.latch_ms` (120) after the stick drops.
- **Picking, action wheel:**
  - Release the opening button over a highlighted wedge → pick.
  - Release with the stick centred → close, nothing done (`wheel.action_stay_open = true` keeps it open instead; then A picks).
- **Picking, shortcuts wheel:** release over a wedge → pick; released with nothing highlighted → **stays open** (`wheel.stay_open`, default on), then either stick and A.
- B closes at any time. A closed or cancelled wheel never falls through to a world action.
- `hold.radial_mode = toggle`: a hold only opens the wheel; picking is always by A.
- **While open:** context `radial.object` / `radial.shortcuts` (parent `global`, both sticks `wheel`). The walk stick reads zero, so stick-walk stops at the next hex as on a release (no extra command). On close both sticks are gated until neutral (`gesture::gate_ls`, `gate_rs`), so walking or browsing resumes only from a fresh push.
- **Combat:** the same on the player's turn (`combat.turn`), on the focused target; never on the destination hex. `combat.wait` binds neither; `targeting.*` bind RB to `none` (A confirms there).
- **Output:** `FGP_CMD_RADIAL_PICK` (object verbs) or the entry's `host:` action, at the next safe point.
- Drawn by the overlay: eight wedges, engine icon plus a word each, the name in the centre, the highlighted wedge amber, dimmed wedges for verbs that do not apply.

**Status: wheels implemented by Q01** (`src/widgets/wheel.{h,cc}`, module `wheel` after `world_act`; `wheel.h` is the authority). Notes:
- The binding layer keeps the overlay push/pop and the left-stick gate; the module follows the `radial.open:*` Open / Tap / Release / Cancel events and `radial.pick` / `radial.close`. A release is a pick exactly when the gesture reports it aimed (the same rule that pops the overlay), so what is highlighted is what is picked; a wheel whose overlay disappears for another reason (release-all, map change) closes with nothing done.
- `fgp_radial_item.slot` is the verb (`FGP_RADIAL_DEFAULT`, `_USE_ITEM_ON`, `_USE_SKILL_ON`, `_LOOK`, `_PUSH`, `_ROTATE`, `_APPROACH`, `_EXTRA`); `data/wheels/object.json` places verbs into directions. The fallout2-ce adapter reports the verbs of the engine's own long-click action menu (`game_mouse.cc`) with its menu art as icons; the default wedge is tap A's action, a second engine "Use" on a talker (party trade, steal) goes to the down-left wedge. Use item on / Use skill on open the engine's use-item-on inventory and Skilldex for the wheel's target, as the engine's menu does, so they need no `targeting.use`. Approach is dimmed (combat tier 2). Without `query_object_actions` the wheel still offers the default action and Look.
- Shortcut entries resolve their `host:` action at start; one the host does not know is dimmed. The adapter adds `rest` (Z) and `quickload_ask` (a native Yes/No box, then F7); `player.level_up` (query_int) drives Character's badge. Quick save emits the toast event "Quick saved" (drawn once G02's toasts land).
- Steering: the deflection `radial.deadzone` highlights the nearest of the eight directions; a highlighted wedge keeps it until the stick is `wheel.hysteresis_deg` past its edge; `radial.latch_ms` latch. While the opening button is held its binding's aim stick steers (A left, RB right, Menu per `wheel.steer`, which bindings.cc also applies to the gesture's aim); once released (stay-open, toggle mode, tap-opened) either stick steers the action wheel and `wheel.steer` the shortcuts wheel.
- Drawn: the labelled wedges round the target's hot point (the player for the shortcuts wheel), kept inside the screen above the interface bar. Every wedge has the same box: the largest icon area (a plain fallback box where the host has no icon) over the longest word. The radius starts at `wheel.radius_px` and grows until no two wedges, and no wedge and the centre box, come within 2 px (`wheel::layout()`, tested for every set of 2 to 8 slots). The centre shows the target's name and the opening button's glyph (G02; `center_glyph()` text when the atlas has no art), or the dimmed wedge's reason / the badge text when one is highlighted. The highlighted enabled wedge wears the glyph of the button that picks it (the held opener, else `radial.pick`; `Layout::pick_glyph`). No text line (G02c).
- Wedge art where the host reports none (a dimmed verb, every shortcut): a slot's `icon` in `data/wheels/*.json`. `game:<name>` asks `query_int("icon.<name>")` for a `fetch_icon` id (the fallout2-ce adapter maps names to `InterfaceFrameId`: action-menu icons for the verbs, the move cursor `msef003` for Approach, the interface bar's INV/CHA/PIP/MAP buttons, the Skill icon for Skilldex, the Pip-Boy alarm clock for Rest); `lib:<glyph>` draws one of our atlas icons (`common/wheel_quicksave`, `wheel_quickload`, 28×28, through `hud::draw_glyph`), for the shortcuts the game has no art for. Neither found: the fallback box. The state JSON's `wheel.slots[i].icon` says what the last draw showed (`host`, `lib`, `box`).
- `drill verb` is not built yet (it belongs with R03's drill runner); each pick or close emits `{"event":"wheel", ...}` with opener, stick, steps (1 = release picked, 2 = opened then A), wedges passed and time open.

**OSK:** dropped (owner, 2026-12-19). Text fields take A as a focus or click; custom text comes from a physical keyboard. The runtime seam `focus::set_osk_provider` (and the `osk` spec on text fields) still exists in code, unused. The `osk` binding context, its rule and its `osk.*` actions were deleted (owner, 2026-12-24, F4); the runtime still sets the `osk` variable while a provider's keyboard is open, but no rule reads it.

**Library screens:**
- Controller settings: a minimal MVP page (glyph family, swap confirm, hold time, exploration options, rumble, badges, large badges).
- The **Tuning** page (§3.15).
- Controls help, generated per context.

**Status: Controls help implemented by T3.4** (page `help`, screen `lib_help`; table built by `src/widgets/help.{h,cc}`, words in `data/help.json`, schema `data/schema/help.schema.json`; `help.h` is the authority). One section per shown context (rule-resolvable base contexts, overlays whose `pushed_by` action is bound; minus `help.hidden`), contexts with identical effective tables merged; every bound input in exactly one row (groups such as the D-pad first, then inputs, then stick roles other than off/nav). Glyphs and input names come from `bindings::physical_name` (the full inverse of remap and `swap_sticks`). The model is rebuilt when the config, `bindings::generation` or `tunables::generation` changes; a rebuild with other node ids bumps `libscreens::sources_generation`, which makes the focus module recompile. Every layer's `help` object is merged key by key, so mods and users relabel or translate it. Ways in: Controller settings → "Controls help..." (`b_settings_help`), `libscreen.open:help` (in the vocabulary, unbound by default), `open_screen help`.

**Status: Controller settings (minimal) and Tuning implemented by T01** (`src/widgets/libscreens.{h,cc}`, module `libscreens` after `focus`; `libscreens.h` is the authority). Notes:
- Each page is generated as a screen document (`lib_controller`, `lib_tuning`, match `window_tag fgp.<page>`, context `libscreen` = var `libscreen` set while a page is open) and compiled with the data screens, so the runtime, `fgp-validate` (which adds them to every profile; `--no-library` skips them) and `walk_graph` treat them like any screen. The page's elements are listed ahead of the host's windows by `enumerate_ui`; their actions are `lib:<verb>` strings (`ActKind::Lib`, routed to `libscreens::run`). An adjust step that changes nothing bumps (the runtime's `adjust` now reports "no change"), so the end of a range is a declared-edge bump, which the walker accepts.
- Ways in: in-game Options → Y (`options` binding `libscreen.open:controller`) → "Tuning..." or "Controls help..."; the harness `open_screen controller|tuning|help`; any binding to `libscreen.open:<page>`. B goes back one page.
- Controller settings has glyph family and style, button badges, large badges (G02, G02c), hold time (`hold.scale`), rumble, button layout (binding preset) and swap confirm/cancel (an a↔b remap in the user settings layer). Layout and swap apply when the page closes through Done/B (a live swap would turn the next press into the other button); the page's tunables are then written to the tuning file. Exploration options sit on the Tuning page.
- Drawn into the overlay draw list with the built-in 6×10 font (scale 2 from 700 px of screen height), not the game font. Rows have fixed slots per group, so changing group never scrolls.

### 3.15 Tuning (owner-facing)

**Registry.**
- `data/tunables.json` declares every feel value: key, type, default, range, unit, the UX section it implements, and the group (`walk`, `camera`, `ambient`, `cycle`, `select`, `focus`, `dest`, `worldmap`, `hold`, `repeat`, `stick`, `trigger`, `radial`, `wheel`, `guard`, `overlay`, `pointer`).
- **v4 key changes** (task L16): add `cycle.*` (`order`, `freeze_ms`, `freeze_hexes`, `count_label`), the rest of `select.*` (`radius_hexes` (v5; replaced `near_radius_hexes`), `max_angle_deg`, `min_sep_deg`, `max_slots`, `hysteresis_deg`, `smooth_ms`), `focus.release_hexes`, `dest.*` (`sectors`, `step_rate`, `repeat_delay_ms`, `skip_hexes`; M02 dropped `motion` and `glide_speed` with the glide mode and added `sector_hysteresis_deg`, `bump_nudge_px`, `bump_nudge_ms`), `pathwalk.step_rate`, `worldmap.steer_lookahead_px`, `worldmap.steer_reissue_deg`, `worldmap.steer_min_issue_ms`, `wheel.steer`, `wheel.stay_open`; v5 adds `hold.action_wheel_ms` and `wheel.action_stay_open` (landed in `fede072`). Remove `marker.*` and `pathwalk.marker_speed` (`dest.glide_speed` replaces them for the glide comparison). No `pick.*` key ever landed.
- Code reads values only through the registry. There are **no feel constants in code**, and a CI grep check enforces this.

**User file.** `<user_dir>/fallout-gamepad-tuning.json` holds only diffs.
- **Hot reload.** `file_mtime` is polled once a second. Changed values apply on the next tick.
- Invalid values are clamped to the range and logged.
- The active values appear in every state dump.

**Presets.**
- Named sets live in `data/presets/*.json`, e.g. `walk-short`, `walk-medium`, `walk-long`.
- They apply from the Tuning page, from `fgp_preset_apply`, or from the harness `preset <name>` command.
- The Tuning page offers an A/B compare toggle between two presets.

**Tuning page.**
- Reached from Controller settings → Tuning.
- Groups as regions. Each tunable is an adjuster showing its value, range and unit. Changes apply live.
- "Save to file" writes the diff. "Reset group" restores the group's defaults.

**Session report.**
- At exit (and on demand) the library writes `<user_dir>/reports/<timestamp>.json` plus a short `.md` summary.
- Each measurement group from UX §8.1 sits **next to the tunable values that were active**.
- When values changed mid-session, the report is split per value set.
- It contains **no verdicts**.

**Status: Tuning page and session report implemented by T01** (`src/widgets/libscreens.cc`, `src/tuning/report.{h,cc}`). Notes:
- Page layout: a "presets" group (preset A, preset B, Switch A/B, Drop session changes, Save to file, Close) and one group per tunable group in the order above, the rest after. Each group is a region (LB/RB, with memory); the group header row also steps groups with ←/→. In a group, ↑/↓ run a ring header → values → buttons (Reset group, Save to file, Write report, Close). On a value: ←/→ one step, LT/RT ten, A flips bools, X restores the default. The UI step is about range/40 on the 1-2-5 series (a bound that names another tunable counts as that tunable's static bound); it is not a feel value. Values changed this session are marked `*`.
- "Save to file" merges the session values into the tuning file and drops keys equal to the layered value without the file; the hot reload then reads them back as `user` values.
- Report: value sets split whenever any tunable value changes; measurements per set are the events the library already emits (focus moves, nav bumps per screen/node/direction, fallback ladder, context changes, release-all, toasts) plus seconds per context and per input mode. Written at `fgp_destroy` when `user_dir` is set and on demand (Tuning page, harness `report`). The file name stamp is the only wall-clock read in the library. Hosts whose `write_file` cannot create `reports/` (the fallout2-ce adapter today) get `<user_dir>/fallout-gamepad-report-<stamp>.json`/`.md` instead.

### 3.16 Overlay, glyphs, badges

**Composition (decision): an RGBA layer.**
- `fgp_sdl2_render_overlay` runs in `renderFrame` (`svga.cc`) before `SDL_RenderPresent`.
- Logical items use the renderer's logical size. Glyph textures are uploaded at `output_scale`.
- `FGP_SPACE_OUTPUT` items are drawn in output pixels with logical size cleared, then the logical size is restored.
- **Renderer lifetime.** Textures are cached per image id in the renderer they were made for. The engine destroys and recreates its renderer on every window size change and render device reset (`svga.cc` `handleWindowSizeChanged` → `handleRenderDeviceReset` → `destroyRenderer`/`createRenderer`), and the new renderer can get the old one's address, so the pointer cannot tell them apart. The host calls `fgp_sdl2_render_reset` before destroying its renderer (adapter `gamepadAdapterRendererDestroying`, from `destroyRenderer`); the textures are destroyed while their renderer lives and uploaded again on the next frame. Missing it was the owner's "fullscreen → 1:1 → fullscreen loses all text and glyph overlays" bug. The state JSON `render` block (`frames`, `resets`, `uploads`, `images_drawn` in the last frame, `image_failures` in total) lets the harness check it: `harness-scripts/fo2/overlay-window-toggle.fgps` (engine host action `window_cycle`). `harness-scripts/fo2/frame-check.fgps` also checks the pixels after each reset (`frame_check`, §6.3); for it the renderer records one marked frame's geometry (`sdl2_render.mark`/`marked`, harness only, nothing drawn changes). Both run under `fo-dev-run -w`: `fo-dev-run`'s Xephyr has no window manager by default, so SDL's fullscreen-desktop request (an EWMH `_NET_WM_STATE_FULLSCREEN` message) is never carried out. SDL then reports the screen size while the X window and its GL drawable keep the windowed size, and a 1:1 → fullscreen step shows the top 120 rows of the game black (B4). `-w` runs openbox in the Xephyr.

**Rejected: the 8-bit framebuffer.**
- Palette fades and colour cycling would corrupt the colours.
- It would need damage restore around `updateFrameTexture`.
- It would need window-refresh hooks.

**Mitigations for the layered approach:**
- The adapter sets `overlay_suppressed` during fades, movies and slides.
- It forces a present when the draw list's `generation` changes.

**Fonts and art:**
- **Text** uses the game's interface font via `rasterize_text`, converted with the current palette and cached by (string, font, colour, palette generation). A built-in CC0 bitmap font is the fallback.
- **Glyphs:**
  - Own SVGs in `data/glyphs/src/` (CC0).
  - `tools/build_glyphs.py` (resvg, pinned `resvg-py==0.5.0`) produces a checked-in `atlas@{1,2,3}x.png` and `atlas.json` under `data/glyphs/`, embedded as `glyphs/atlas*`. The data CI job and ctest `glyph-atlas` verify byte-identical regeneration; ctest `glyphs:*` checks every binding input has a glyph in every family and set. Details: `data/glyphs/README.md`.
  - Two sets: **monochrome** (white with alpha, tinted green or amber at draw time, the default) and **coloured** (an option).
  - Families: Xbox, PlayStation, Nintendo, Deck, generic. Shapes are generic, with no logos.
  - Hold arcs and progress rings are drawn as `FGP_DRAW_ARC`, not baked into the art.

**Hex outline** (`FGP_DRAW_HEX_OUTLINE`, fixed in v4; task L17). The op draws **Fallout's own tile hexagon**, not a generic one. Fallout hexes are **pointy-top** (the six neighbours lie E, W, NE, NW, SE, SW, §3.10), and the engine's own grid art (`tile.cc`, `_tile_grid`, 32×16) has the vertices (16,0), (31,4), (31,12), (16,15), (0,12), (0,4). For a bounding box `rect` the op therefore draws, with `w = rect.w`, `h = rect.h` and integer division:

```
(x + w/2, y)        (x + w-1, y + h/4)   (x + w-1, y + 3h/4)
(x + w/2, y + h-1)  (x, y + 3h/4)        (x, y + h/4)
```

For 32×16 this reproduces the engine's vertices exactly.

The library always emits it with a 32×16 logical box centred on the tile centre (`fgp_tile_info.x/y` minus (16, 8)), so the outline coincides with the engine's hex. L14's renderer drew a flat-top hexagon (vertices at the left and right ends of the box) and its pixel golden encodes that; L17 corrects both. The op is for **secondary marks only**: the "Ground" target, the end of the path line where the destination is not shown, and the debug overlay. **The destination hex itself is the engine's hex cursor art** (`msef000.frm`, with the AP number), shown through pointer placement (§3.10), so it always matches the game exactly. The adapter converts `tileToScreenXY` (the top-left of the 32×16 box, as the engine's own grid drawing uses it) to the centre by adding (16, 8); task C01 verifies this against a capture with the engine's hex cursor.

**Badges** (UX §6.1):
- Sizes: 11×11 for face buttons and the D-pad; 15×9 for bumpers, triggers, View and Menu. All have a 1 px dark rim.
- Anchors per node (`on_button`, `top_left_overlap`, `left_outside`, `ends`, …), with data offsets to keep text uncovered.
- **Always-on** badges for screen-wide actions; **focus** badges for the focused element only.
- Disabled elements show none.

**No hint bar** (UX §6.2, owner decision 2026-12-19): hints are glyph badges only. A beside the focused control; always-on badges on buttons with their own shortcut (B's back node, X/Y click targets, `activate:` bindings), taken from the screen graph; "[A] <verb>" beside the world focus' name label; the picking button's glyph on the highlighted wheel wedge; the A badge on the fallback ladder's focused control. No peek, coach, verbosity or margin rail.

**Toasts:** one line, 1.5 s, never over the interface bar.

**Device awareness:** everything fades 1.5 s after mouse or keyboard mode begins.

**Status: badges and toasts implemented by G02; the hint bar removed by G02c** (module `hud`, `src/overlay/hud.{h,cc}`, just before `overlay`; `hud.h` is the authority). Notes:
- Glyphs come from the embedded G01 atlas (`overlay/glyphs.h`; the PNG is decoded by `overlay/png.h`), uploaded at ceil(`output_scale` × size) in 1..3. Every glyph is the *physical* button for a logical input (`bindings::physical_input`), so remaps and the A/B swap show what to press. Family `overlay.glyph_set` (auto = last pad), style `overlay.glyph_style` (mono tinted `overlay.badge_color` / `overlay.badge_focus_color`, or coloured). The 1 px rim is eight offset copies tinted `overlay.badge_rim_color`.
- Screens (graph screens and the library pages alike): each node's `glyph.always` badge in green, the focused node's `glyph.focus` in amber; a focused node that also wears an always badge gets its focus glyph beside it (`focus::kBadgeGap`); an activatable node with only an always badge gets A there (`focus::focus_badge_action`). X/Y are shown beside A on the focused node only when no node wears them permanently. Placement is `focus::badge_rect()` (anchor, 2 px overlap/outside), shared with the validator.
- World: "[A] <verb>" (glyph of `world.interact`, verb from `query_target` on the shown thing) right of the world focus' name label (`world::focus::label_rect()`), left of it when there is no room; also while LB browses and in LT Survey (focused thing only); not while a wheel is open.
- Wheels (Q01): the highlighted enabled wedge wears the glyph of the button that picks it (the held opener, else `radial.pick`); the centre keeps the opener's glyph.
- Fallback ladder (F01): the A badge at the focused control's or cell's top-left corner; no text line.
- Toasts scale with the screen height: max(1, (h + 180) / 360), so 2× at 720, +1 with `overlay.large_badges`.
- Host notices (T2.4): each tick the hud asks `query_int("notice.seq")`, a counter the host raises when it skips a modal box for the pad. The first answer is only a baseline; each rise toasts `query_text("notice.text")` (256 bytes, engine codepage, one line), so several notices in one tick give one toast. `overlay.host_notices` (default on) turns the toast off; the counter is still followed, so turning it on later never toasts an old notice. A host that does not answer `notice.seq` has no notices and `notice.text` is never asked. The fallout2-ce adapter's only producer is the character editor's skill refusal (`characterEditorShowRefusal`). State JSON `modules.hud.notice_seq` (-1 = never answered).
- Tunables: `overlay.glyph_style`, `overlay.badges`, `overlay.large_badges` (was `large_hints`), `overlay.badge_color`, `overlay.badge_focus_color`, `overlay.badge_rim_color`, `overlay.toast_text_color`, `overlay.toast_back_color` (were `hint_text_color` / `hint_back_color`). Removed with the bar: `overlay.hint_verbosity`, `overlay.hint_margin_rail`, `overlay.hint_collapse_ms`, `overlay.coach_ms`; `data/hints/`, `data/strings/` and their schemas; the `hints.peek` action (View is unbound in menus).
- Screen graphs: `hints` is accepted and ignored (retired; do not add), `hint_corner` is gone. Activation `label`s (plain words) are drawn beside the focused node's badges (`overlay.badge_labels`, overlay/hud.h; owner request 2026-12-21).
- Validator: `glyph_unbound`, `glyph_art` (G02); `shortcut_badge` (static) and `badge_overlap` (snapshot, at the largest face/shoulder glyph) (G02c). `hint_unbound`, `action_unhinted`, `hint_label` and `hint_overflow` are retired: kept in the enum for stable numbering, never emitted.
- Pixel goldens: `tests/test_hud.cc` renders FakeHost draw lists through the SDL2 software renderer (built-in font, our own art) into `tests/golden/hud_*.png`.
- Not yet: RT's live item name (no host query yet).

**Item description box (owner request 2026-12-21)** (module `describe`, `src/overlay/describe.{h,cc}`, just before `hud`; `describe.h` is the authority). While the pad browses a screen, a focused node with `describe` (screen graphs: the inventory's list, Armor, Item 1, Item 2; the item picker's list) gets a word-wrapped text box beside the screen's window, left by default: host `query_text(describe, <element code or row>)`, lines separated by `\n`, the first a title above a separator. The fallout2-ce adapter answers `inv.describe` with what the engine's inventory examine gives its stats panel (name, description and extra lines, weight), built without drawing and without running scripts. The text is the overlay's own font by default (`overlay.describe_font` sans / mono: the embedded Go fonts rasterised by stb_truetype, `overlay/ttf.h`, at the window's real resolution and drawn 1:1 in output px; size `overlay.describe_text_px` at a 1080-line window, scaled with the window height); `game` keeps the original game-font box scaled with the game. Placement, width, gap, size and colours are the `describe` tunable group (`overlay.describe*`); with no room on either side (640×480) it overlaps the window on the preferred side. State JSON `modules.describe` (shown, text, arg, placement, box, lines, cut, style, space, text_px, line_px). Harness: `harness-scripts/fo2/describe.fgps` + `tools/describe-compare.py` (box text = the engine's own examine, item by item).

### 3.17 Config, telemetry

**Telemetry is dropped (owner, 2026-12-19)**: not built, not scheduled. Config stays.

**Config:**
- JSON via cJSON, with schemas in `data/schema/`.
- Layers, each overriding the previous: embedded defaults → profile → mod data (`fgp_load_data`) → user `fallout-gamepad.json` (bindings and settings diffs) → user `fallout-gamepad-tuning.json` (tunables, hot-reloaded).
- Remapping is a user diff in MVP; the remap screen is T2.
- Engine config: only `fallout2.cfg [gamepad] enabled`.
- User files are written through the host's `write_file`. The fallout2-ce adapter writes them atomically: a temp file `<target>.tmp-<pid>` beside the target, synced, then renamed over it, with a symlink at the path resolved first (the link stays, its destination is replaced; `src/gamepad/gamepad_file.cc`). A crash mid-save leaves the old file or the new one, never a truncated one (T1.2).
- A failed save on Controller settings Done (or the `close` verb) logs the full reason and toasts "Settings not saved: can't write <file>" (or "<file> has an error" when the tuning file doesn't parse and so isn't overwritten). The values stay applied for the session. The Tuning page's "Save to file" keeps its status line instead. Done writes only a real change (F5): the settings file only when the layout or A/B swap changed, the tuning file only when one of the page's own values differs from what the file holds (a missing or unparsable file holds none), so a read-only install doesn't toast on every Done. "Save to file" always writes.

**Telemetry** (UX §8.1), opt-in, local JSONL:

| Metric | |
|---|---|
| pointer-fallback rate | |
| fallback-ladder rate | per signature and rung |
| `nav.bump` | per node and direction |
| path efficiency | |
| regret rate | |
| **focus source** | share of A presses on an automatic, stepped and browsed focus (A#33) |
| **steps per choice** | D-pad presses between the first step and A; wraps per choice |
| **browse** | holds per minute, time held, highlight changes per hold, releases at centre, time on "Nothing that way", pages used |
| **wheel use** | opened by A, RB or Menu; picks vs centred cancels; time open; picks followed by B; walks stopped by an A hold |
| re-choose rate | a choice followed by another within 1 s, or by B |
| unprompted focus changes | must be 0 |
| press-guard hits | |
| camera use and time off-screen | |
| stuck time | |
| hold aborts | |
| accidental wheel opens | closed with B within 600 ms, or left open untouched for 3 s |
| guard hits | |
| unintended exits | |
| mode flaps | |
| recovery-chord uses | |
| task time | |

The session report (§3.15) summarises these.

---

## 4. Engine hook points in fallout2-ce

The adapter lives at `src/gamepad/` in the fork (new files, MPL-2.0 headers):
- `gamepad_adapter.{h,cc}`
- `gamepad_ui.cc`
- `gamepad_world.cc`
- `gamepad_queries.cc`
- `gamepad_harness.cc`

Hooks compile to no-ops when `FALLOUT_GAMEPAD=OFF`. The branch is based on `dev/run-in-background`.

Player-visible glue text (dialog boxes, monitor messages) lives in the fork's
`files/ce.dat/text/<lang>/game/gamepad.msg`, read through `gamepadAdapterText(id, english)`, so it
follows the game's `language` setting like CE's own `ce.msg` (T2.5; the fork's `src/gamepad/README.md`, "Strings").

| # | File | Place | Change | Lines |
|---|---|---|---|---|
| 1 | `CMakeLists.txt` | after `third_party/fpattern` | option, `add_subdirectory(third_party/fallout-gamepad)`, adapter sources, link | ~8 |
| 2 | `third_party/fallout-gamepad/CMakeLists.txt` (new) | — | FetchContent pinned (as `third_party/sdl2`) | ~15 new |
| 3 | `input.cc` | `inputInit()` / `inputExit()` | adapter init/exit | 2 |
| 4 | `input.cc` | `_GNW95_process_message()` switch | `SDL_CONTROLLER*`/`SDL_JOYDEVICE*` → adapter; a one-line notify in the mouse, finger and key cases | ~7 |
| 5 | `input.cc` | same, FOCUS_LOST/GAINED | adapter focus notify | 2 |
| 6 | `input.cc` | after `touch_process_gesture()` | `gamepadAdapterTick();` | 1 |
| 7 | `input.cc` | `beginTextInput()` / `endTextInput()` | notify | 2 |
| 8 | `dbox.cc` | `runTextInput()`, save-name loop | `gamepadAdapterTextField(win, x, y, maxLength)` | 2 |
| 9 | `mouse.cc` | `_mouse_info()` before `_mouse_simulate_input` | pointer filter (absolute target → delta in relative mode; no sensitivity; skipped when touch is active) | 2 |
| 10 | `mouse.cc` | `mouseSampleCursorDrawPosition()` | return the placed position while the pad owns the pointer | 2 |
| 11 | `svga.cc` | `renderFrame()` before `SDL_RenderPresent` | overlay render, plus frame capture for the harness | 1 |
| 12 | `main.cc` | main loop beside `sfall_gl_scr_process_main()` | safe point WORLD | 1 |
| 13 | `combat.cc` | `_combat_input()` beside `sfall_gl_scr_process_main()` | safe point COMBAT_TURN | 1 |
| 14 | `worldmap.cc` | `wmWorldMapFunc()` loop | safe point WORLDMAP | 1 |
| 15 | `window_manager.cc/.h` | **new** `windowManagerVisit(visitor, user)` | read-only walk of the static window list, top-down, yielding `Window*`/`Button*` | ~25 |
| 16 | screens without a GameMode flag | `mainmenu.cc`, `character_selector.cc`, `elevator.cc`, `dbox.cc` (`showDialogBox`), `credits.cc`, `game_movie.cc`, `endgame.cc`; `worldmap.cc` `wmTownMapFunc` (`townmap`, WM1) | `GamepadScreenScope _gps("<tag>");` RAII | 7×1 |
| 17 | `worldmap.cc/.h` | accessor block | world-map view, party and known locations; set a travel destination as a map click does; stop travelling (v4 steering); a pad "enter" taken by `wmWorldMapFunc` like a click on the party (WM1) | ~150 |
| 18 | `map.cc` | static `mapLoad()` before `return rc` (C01) | `gamepadAdapterMapChanged()`: every map load, a loaded save included, bumps `map_generation`, so handles of the old map resolve to 0 | 2 |
| 19 | `mouse.cc`, `game_mouse.cc` | `mouseGetCursorDrawBounds()`; `gameMouseRefresh()` hex-cursor show (C01) | while the library hides the engine cursor (`set_engine_cursor(0, …)`), draw nothing and keep the hex cursor objects hidden. Only drawing is suppressed: `mouseHideCursor` would stop `_mouse_info`, and with it pad clicks | ~6 |

**Total:** about 60 changed lines in 12 existing files, plus the visitor and the world-map accessors. v4 adds no hook: the destination hex is the engine's own hex cursor, shown by pointer placement (hooks 9/10) and `gameMouseSetMode`; held selection, stepping and wheels are library-side over existing callbacks. Stick-walk spike W01 may add one small accessor (stop at the next hex) if `reg_anim_clear` semantics are not enough.

**Public API used by the adapter:**
- `GameMode::getCurrentGameMode()`
- `objectFindFirstAtElevation`/`Next`, `objectFindById`, `objectGetRect`, `objectSetOutline`/`objectClearOutline`, object names
- `tileToScreenXY`, `tileFromScreenXY`, `tileGetTileInDirection`, `tileDistanceBetween`, `mapEdgeTileInBounds`
- `pathfinderFindPath` (path query: rotations → tiles)
- `animationRegisterMoveToTile`/`RunToTile` and the move-click path, `reg_anim_clear`
- `mapScroll`, `tileSetCenter`/`_tile_scroll_to`
- `isInCombat`, `_combat_is_shot_blocked`, `_determine_to_hit`, `interfaceGetCurrentHitMode`, `_combat_attack_this`
- `actionPickUp`, `actionLootCritter`, `_action_use_an_object`, `actionTalk`
- `gameMouseSetMode`/`GetMode`, `mouseHideCursor`/`ShowCursor`
- `enqueueInputEvent`, `mouseGetPosition`, `mouseDeviceSetLogicalPosition`
- lodepng

**Hotkey host actions** need zero hooks: inventory `i`, skilldex `s`, character `c`, pipboy `p`, automap Tab, swap `b`, attack mode `n`, combat `a`, centre Home, options Esc, F6/F7, Space, Enter.

**Host actions with no hotkey** (UX A#13) are adapter functions over public API, each added by the task that needs it:
- reload without cycling modes
- sneak toggle
- open the rest list
- inventory verbs where activating existing elements cannot do it

**Not touched:** edge scrolling, settings code, per-screen input loops, screen internals.

**fallout1-ce differences.**
- Hook equivalents are in `plib/gnw/{input,mouse,svga,gnw}.cc`, `game/main.cc`, `game/combat.cc`, `game/bmpdlog.cc`, `game/loadsave.cc` and `game/worldmap.cc`.
- There are no GameMode flags, so ~15 `GamepadScreenScope` tags supply conditions.
- About 25 lines more. The library is unchanged; profile `fo1ce`.

---

## 5. Build, integration, tests

**Layout.**

```
fallout-gamepad/
  CMakeLists.txt, CMakePresets.json, include/, src/, third_party/cjson/, data/, tools/,
  tests/ (doctest, fake_host/), snapshots/<profile>/, scenes/<profile>/, harness-scripts/<profile>/, docs/
```

**Targets:**
- `fallout_gamepad::core` (static, no SDL)
- `fallout_gamepad::sdl2` (uses the parent's `SDL2_INCLUDE_DIRS`/`SDL2_LIBRARIES` from fallout2-ce's `third_party/sdl2` if defined, else `find_package`)
- `fgp-validate`

**Options:**
- `FGP_BUILD_SDL2`
- `FGP_BUILD_TESTS` / `FGP_BUILD_TOOLS` (ON when top-level)
- `FGP_EMBED_DATA`
- `FGP_HARNESS` (ON; inert without `FGP_SCRIPT`)

The build is clean under `-fno-exceptions -fno-rtti`.

**Engine integration.**
- In the fork, `third_party/fallout-gamepad/CMakeLists.txt` uses `FetchContent_Declare(... GIT_TAG <sha>)`.
- Local development uses `-DFETCHCONTENT_SOURCE_DIR_FALLOUT_GAMEPAD=$WS/fallout-gamepad`.
- Pin bumps are commits on `dev/<topic>`.

**Tests:**

| Layer | How |
|---|---|
| gestures, bindings, contexts, held mode, recovery chord | table-driven device scripts → action log |
| pointer driver, arbiter, double-input | FakeHost event sequences |
| focus model, validator, runtime | one broken fixture per rule; FakeHost scenarios (lists, adjusters, regions, entry rules, modal stack, guards) |
| **snapshot replay** | for every shipped graph, a generated test walks every edge against its snapshot and checks coverage |
| fallback ladder | fake screens per rung |
| focus / ambient / stepping / browse | pure-function tests on synthetic scenes: automatic-focus score, switch margin and time, press guard, chosen-focus lapse; stepping order, freeze, groups, wrap; held-selection angles, spreading, pages, hysteresis, latch, cancel, "nothing that way"; the two invariants; **scene-dump replays** (the audit, §6.7) |
| walk / camera / destination / world map | FakeHost with a fake Fallout hex lattice and path oracle: projection, clamp, detour, cadence, stop; dead box, look, park, ease, tap; twelve-direction mapping, alternation, step repeat, reach fence, skip-over, clear rules; steering re-issue, stop, settle, place stepping |
| wheels | slot placement from data, dimming, either-stick steering, one-motion and two-step picks, stay-open, latch, B close, no fall-through |
| stick-click rule | validator fixtures: `l3` anywhere, `r3` where `rs` steers → error; runtime: R3 ignored while a held mode owns RS |
| tuning | registry ranges, clamping, hot reload, presets, report shape; CI grep for feel literals |
| overlay | draw-list golden JSON; pixel goldens via the SDL software renderer offscreen |
| SDL2 backend | virtual joystick under the dummy video driver (no windows, so no focus gate) |
| C ABI | C99 `-pedantic` smoke |
| live game | harness scripts through `fo-dev-run` (§6); local only (game data is not in CI) |

**CI (GitHub Actions, Linux):**
1. gcc/clang × Debug+ASan/UBSan and Release, then ctest
2. core only, without exceptions or RTTI
3. data: `fgp-validate --all` with snapshots, schema check, glyph regeneration diff, script syntax, feel-literal grep
4. clang-format
5. C99 smoke

---

## 6. Agent harness

**Goal.** Agents launch the real game repeatedly, unattended and unfocused, with no physical pad. They drive the gamepad layer, observe it deterministically, and produce mechanical reports.

### 6.1 Launch: `tools/fo-dev-run` only

The launcher provides Xephyr, mute, i3 workspace 8, `F2CE_RUN_IN_BACKGROUND=1` and the engine debug log. It was extended by task H01 (landed, `bbb5a0d`) with:

| Flag | Effect |
|---|---|
| `-x <script.fgps>` | Sets `FGP_SCRIPT`, enables the script device and disables real devices. |
| `-o <outdir>` | Sets `FGP_DUMP_DIR`, collects `result.json`, the copied `debug.log` and the run log. |
| `-L <save>` | Before launch, copies `~/Games/fo-ce-dev/saves/<save>/` into the game dir's `data/savegame/SLOTnn`. |
| `-T <preset>` | Starts with a tuning preset. |

The exit code is the game's: 0 pass, 1 expectation failures, 2 script error, 3 timeout or watchdog. The outer `-t` timeout is still honoured. The **game's own exit code** is set via the adapter's `request_exit`.

### 6.2 Input injection: the script device

- **Why not SDL virtual joysticks.** SDL2 drops their presses while the app is unfocused unless `SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS` is set. That hint is global, so it would also enable real pads, against the owner's decision.
- **The script device** produces `fgp_device_state` below the device layer. Everything above it is the real pipeline.
- Real devices are ignored during a script.
- Engine keys and mouse events for setup go through the host: `key` uses `enqueueInputEvent`; `mouse` uses the pointer path, marked as "physical" to test arbitration.
- SDL virtual joysticks remain in use for the SDL backend's own unit tests.

### 6.3 Observation

- **`fgp_debug_state_json`:**
  - tick and time
  - context chain and modes
  - screen stack and signature
  - focus (node, index, identity, rect)
  - resolved graph and unbound elements
  - world focus (handle, source, chosen, lapse distance)
  - stepping order and position; browse (page, assigned angles, highlighted, stick state)
  - walk state (last destination, issues and rejections)
  - camera state
  - destination (tile, last step, fence result) and world-map steering (last travel target, chosen place)
  - open wheel (kind, highlighted wedge, stay-open)
  - pending commands, held synthetic inputs
  - **active tunables**
  - log tail
  - script line and failures
- **`dump_host_json`:** GameMode, map, elevation, player tile, HP and AP, cursor mode, top-window tag.
- **`capture_frame`:** composited PNG (the whole output after the overlay, letterbox included, via `SDL_RenderReadPixels`) or the raw frame (the engine's frame surface at logical size, its cursor included, no overlay). Requests queued in one tick are served from the same presented frame.
- **`frame_check NAME` (T1.6):** asks for both captures in one tick and marks that frame; the SDL2 overlay renderer records the frame's geometry (`ctx.sdl2_render.marked`: output and logical size, the logical viewport in output px, the output-px bounds of every overlay command drawn, clipped). `harness/framecheck.h` then compares the composited output with the nearest-scaled raw frame (RGB) outside those bounds grown by `kFrameCheckMarginPx`, and the letterbox with black; any mismatch is a failure, reported in `NAME.frame-check.json`. `exclude=off` is the negative control. The decoder (`overlay/png.h`) reads every colour type lodepng's auto-convert writes. `harness-scripts/fo2/frame-check.fgps` runs it on world, inventory and dialogue, windowed and letterboxed, across forced renderer resets.
- **`fgp_debug_dump_screen`:** the snapshot fixture.
- **`fgp_debug_dump_scene`:** candidates with hot points, hex distances, flags and names, plus the player position. This is the choosing-things audit fixture.
- **Determinism.** Scripts sync on state predicates and poll counts. `step` waits for a drained input queue and a stable screen stack for N polls. Assertions target state, never pixels (`frame_check` compares two captures of the same frame with each other, never with a stored image).

### 6.4 Script language (`*.fgps`)

**Status: core implemented by L12.** The grammar authority is `src/harness/script.h`; the runner contract (exit codes, synchronisation, output files) is in `src/harness/runner.h`, and `result.json` follows `data/schema/result.schema.json`. Predicates take any state-JSON path (a path not found at the root is retried under `modules.`), plus the aliases `screen`, `context` (→ `modules.context.active`, filled by L06) and `focus` (→ `modules.focus.node`, filled by L11). `walk_graph` is implemented by L13 (below); `hold_with BUTTON PART [then PART]...` by P01 (parts `stick`, `press`, `hold`, `wait`; grammar in `script.h`); `walk_route ROUTE [report=NAME] [trace_csv=on|off]` and `choose_audit [report=NAME] [still=DUR]` by R02 (§6.6, §6.7); `trace start NAME` / `trace stop` by T1.1 (the per-tick motion and camera trace of the commands in between, `src/harness/trace.h`: `NAME.trace.json` (`data/schema/trace-report.schema.json`) and `NAME.trace.csv` in the dump dir, the summary in state JSON `modules.harness.trace.{motion,camera}` for `expect`; a nested start, a stray stop, a trace never stopped and a `walk_route` inside a trace are parse errors); `frame_check NAME [margin=N] [margins=black|skip] [exclude=on|off]` by T1.6 (§6.3); `load_save` arrives with its own task (scripts load through the Load screen with keys meanwhile). `hold`, `stick` and `trigger` take a trailing `nowait` (K01) to overlap inputs, e.g. LT held while the right stick pans. `fgps-check` (built with the tools) parses scripts with the runner's parser; CI job 3 runs it over `harness-scripts/`. The adapter enables the runner by passing `FGP_SCRIPT`/`FGP_DUMP_DIR` as `fgp_init.script_path`/`dump_dir` with `FGP_IF_HARNESS_EXIT | FGP_IF_DISABLE_REAL_DEVICES`.

```
# fgps v1
profile fo2
device xbox
timeout 120s
preset walk-medium               # tuning preset
wait_until screen=mainmenu 20s
dump mainmenu                    # state JSON + composited PNG
expect focus=load
press dpad_down                  # down 1 poll, up
hold start 500ms                 # hold Menu -> shortcuts wheel
stick left 0.0 -1.0 400ms        # deflect, then neutral
stick right 1.0 0.0 150ms
trigger rt 1.0 600ms
key escape                       # engine logical key (setup only)
host quickload
load_save f2-arroyo-start        # via the in-game Load screen, driven by the pad
wait_until context=world.walk 30s
expect focus.kind=door
press dpad_right                 # step to the next thing
stick right 0.0 -1.0 300ms               # browse: push the right stick up, let it centre (UX v4.3; was hold_with lb ...)
snapshot ui mainmenu             # screen snapshot -> outdir (copy into snapshots/ when authoring)
snapshot scene arroyo-1          # scene dump -> outdir
walk_graph report=mm-walk.json frames=on activate=safe safe=options
walk_route routes/arroyo-1.json  # mechanical walk report route (§6.6)
choose_audit                     # audit current scene with active tunables (§6.7)
step
exit
```

### 6.5 `walk_graph`: live dead-corner check

On the current screen, the walker:
1. runs the static validator on the live-resolved graph, including live coverage
2. walks the graph BFS with real synthesised nav presses. At each step it checks the expected node is focused, the engine cursor is inside its rect, and GNW reports it hovered (`FGP_EL_HOVERED`)
3. exercises LB/RB region cycles and adjuster edges (by value change, where `query_int` exposes the value)
4. optionally activates whitelisted-safe nodes, then backs out with B and confirms the return

The report is JSON, plus one PNG per node when `frames=on`. The same walker covers fallback-ladder screens per rung, and library screens.

**Status: implemented by L13** (`src/harness/walker.{h,cc}`; `walker.h` is the authority, the report follows `data/schema/walk-report.schema.json`). Notes:
- Syntax: `walk_graph [report=FILE] [frames=on|off] [activate=none|safe] [safe=NODE,...] [screen=ID] [lists=node|run]`. `lists=run` (WM1) also tests a list's up/down: the walker presses the direction again while focus stays in the list without a bump (another row, or a scroll at its end), up to the enabled rows plus `kWalkProbeRun` presses, then judges the declared edge; the world map's Town/World is only reachable past the list's end. The whitelist is the script's `safe=` list (the graph has no "safe" flag); the default report is `walk-<screen>.json`.
- Validation: `validate_screen` with the embedded contexts and bindings (default + the active preset), then `validate_snapshot` against a live `enumerate_ui` with the source `"live"`. Its instant `node_unresolved` is replaced by `node_unresolved_live` (unresolved ≥ 2 s while the screen is on top; the walk lingers until that is decided). Errors are walk failures, warnings walk warnings.
- Walk: greedy over observed transitions rather than a strict BFS (only presses already seen are used to get back to a node), so a misbehaving edge cannot teleport the walk. Presses use the input the active chain binds to `nav.*`, mapped back through `remap`/`swap_sticks` (`bindings::physical_input`). Per landing: focus, engine cursor inside the click rect (`host_state.cursor_x/y`), `FGP_EL_HOVERED`. `"edge"` expects a `nav.bump` (`focus::bump_count`). List nodes with more than one enabled row are walked at node level (their ↑/↓ are skipped without `lists=run`, unless they are `computed`: such a list has no row order); targets absent or disabled at test time are skipped (the runtime's fallback applies), and so are directions the active contexts bind no input to (the world map's D-pad ←/→ step places). A `computed` edge statically reaches its whole ring; when no observed transition leads to a node with something left, the walker probes the focused node's computed directions, one direction for a run of presses (WM1: a town map whose entrances keep landing on each other).
- The start node's landing is checked only when the walk returns to it: before the first pad press the pointer may still belong to the mouse.
- Activation (`activate=safe`): A must change the top screen (focus screen, stack depth or screen tag) within 10 s; B (the `nav.back` input of the new context) must bring the screen back. Focus returning to another node than the activated one is a warning, not a failure.
- `result.json` gets a `walks` summary per walk; the walk's failures and warnings are also listed on the `walk_graph` line.

### 6.6 Mechanical walk report (UX §1.3, step 1)

`walk_route <route.json>` drives scripted stick vectors and durations on a fixture save. It records:
- bounds violations (`in_scroll_bounds` checked every frame)
- path-request success and the reasons for rejection
- stuck states
- release overshoot in hexes (20 trials per map)
- input-to-movement latency
- animation restarts per 20 hexes
- frame hitches (frame time > 2× median)
- unintended exits

Output: `walk-report.json` plus `.md` per map and preset. Crash, bounds violations and stuck states are **defects**. Everything else is data for the owner, with no pass mark.

Maps: Arroyo village, Klamath, Den east, Vault City courtyard, plus two Fo1in2 maps.

**Status: implemented by R02** (`src/harness/route.{h,cc}`; `route.h` is the authority). Notes:
- Route files `harness-scripts/routes/<profile>/<map>.json` (`data/schema/route.schema.json`): legs `stick [x, y] + ms` (a stick leg followed by another hands over without neutral: a heading change while walking; otherwise its end is a release), `settle` (at rest and the walk idle, bounded), `wait`, `repeat`. One template for every map: eight directions walking and running, taps, quick reversals, a circle of 16 headings, steady legs, then long pushes towards the edges: 26 releases before the edge pushes.
- Scripts `harness-scripts/<profile>/r02-walk-<map>.fgps` load the fixture save from slot 1 and run the route; the preset comes from `fo-dev-run -T walk-short|walk-medium|walk-long`. The report is `route-<map>-<preset>.{json,md}` (`data/schema/route-report.schema.json`); `tools/walk-report-table.py` makes the one-table summary.
- Measured from the walk observer and the deltas of `walk::measure`: bounds violations with tiles and the destination that led there; stuck events (deflected 1 s with a destination and no hex entered, still moving 1 s after a performed stop, not at rest by the end of a `settle`); path requests by result and rejection reason; release overshoot (walk / run); input-to-movement latency (first frame of a new heading, from rest or a turn over 20°, to the first frame whose camera-free motion is within 60° of it; also the walk's accept-to-motion); restarts per 20 hexes on stick legs of 2 s or more; frame hitches (> 2× the median frame time while moving); map changes, leaving the hex map, and the nearest exit grid on each leg.
- Bounds violations and stuck events are script failures. A route that loses the walk (a screen, combat, the world map) for 3 s ends early with a warning; the report says how far it got.
- Maps: the Fo1in2 pair is Shady Sands (east) and Junktown (entrance). The Vault 13 entrance cave was dropped: its rats start combat during the route; it is the Fight drill scene instead.
- Reports and the summary: `docs/plan/handover/reports/walk/`.
- **Motion and camera trace (T1.1)** (`src/harness/trace.{h,cc}`; `trace.h` is the authority). The route samples every tick: player tile, hot point and camera-free position; the pose from named queries `player.pose` / `player.anim` / `player.frame` and the host's present counter `frames.presented` (engine glue `gamepad_queries.cc`; a tick sees what the previous loop presented, so only samples whose counter advanced are judged); the walk and camera probes (`walk::probe`, `camera::probe`); and the screen centre of an anchor tile, whose motion is the camera's (no host camera data needed). Report sections `motion` (pose drops = the standing pose shown while the stick walks, by cause reissue / path_end / other, per 20 hexes on the steady legs, where `reissue_per_20_hexes` is the T3.1 gate metric; cycle resets; snap-backs; shown / unshown samples) and `camera` (scroll steps per shown frame 0/1/2/3+, multi-step frames, centres, motion against the pan or walk stick, motion while parked after LT, foreign scrolls); two markdown rows; `NAME.trace.csv` with every sample (`trace_csv=off` skips it). Data only: the route's failures are still bounds and stuck. Without `player.pose` the pose numbers are null ("n/a"), not zero. `harness-scripts/<profile>/k01-camera-trace.fgps` expect `against_pan = 0` and `after_release = 0` on the K01 saves.
- **Seamless re-issue comparison (T3.1).** `fo-dev-run -T walk-seamless` (`data/presets/walk-seamless.json`: `walk.seamless` on, the default since F2; `walk-seamless-off` for the plain re-issue) runs the same R02 scripts; the gate metric is `motion.pose_drops.steady_by_cause.reissue`. The mouse comparison uses `hex_probe click=TILE` (harness/probe.h): one `FGP_PTR_LEFT` press and release through the pointer driver on the tile centre, with the engine's move cursor asked for, so the engine takes it as mouse input (`game_mouse.cc` → `_dude_move` / `_dude_run`). Scripts `harness-scripts/{fo2,fo1in2}/t31-mouse-walk.fgps`, `t31-combat-ap.fgps` and `t31-sneak-walk.fgps`.

### 6.7 Choosing-things audit and drills (UX §8.4)

**Audit** (layer 1, agents). `choose_audit` live, or `tools/choose-audit` offline over `scenes/<profile>/*.json` (scene dumps). It replays the real `cycle` and `select` code with the active tunables:

**Status: live `choose_audit` implemented by R02** (`src/harness/audit.{h,cc}`; `audit.h` is the authority). The same five gates as the offline tool, driven through the script device on the running game: 60 s (or `still=DUR`) with no input, then the right stick held still for 2 s; stepping both ways from the automatic focus (a candidate that left the set during a round is not held against it); a 360° sweep per browse page and point + centre for every thing, using the pages the module itself snapshotted when the push began the browse (`focus::browse_pages`); the old centred-release gate is now "B while pointing changes nothing" (UX v4.3); highlight = A target every poll outside browsing; the draw list while browsing. Report `NAME.json` (`data/schema/choose-audit.schema.json`). The first live run found the A01 hint bar ("A <verb>") drawn while LB browses, where A is ignored: it is now hidden while browsing. (G02c, owner decision 2026-12-19: the browsed thing gets "[A] <verb>" beside its label again; the gate counts it as part of the focus label.) Drill scene scripts `harness-scripts/<profile>/r02-scene-<scene>.fgps` dump the five drill scenes into `scenes/<profile>/` (sparse, row, crowd, stacked, fight) and audit them live; results in `docs/plan/handover/reports/choose/`.

**Status: offline audit implemented by P01** (`tools/choose-audit.cc`, built with the tools; the live `choose_audit` command stays with R02). It loads a scene dump into a stand-in host and runs the whole library on it (every module, the real bindings and `world_focus`), driven by synthesised pad input, so the gates test the code the game runs, not a re-implementation: `choose-audit [--set KEY=VALUE]... [--preset NAME] [--json] SCENE|DIR...`, exit 0 / 1 (a gate failed) / 2. The 60 s no-change gate runs on the static scene there (the live version with moving NPCs is R02's). ctest `choose-audit` runs it over `scenes/` and `tests/fixtures/scenes/` with the default tunables; scene dumps are JSON only.
- stepping from the automatic focus through the whole order, both directions;
- for browsing and **every page**, the stick swept through 360° in 1° steps at full deflection, plus engage/release sequences.

| Check | Kind |
|---|---|
| Reachable by stepping: every candidate appears exactly once in the step order | **gate, 100%** |
| Reachable by pointing: every candidate in scope owns a slice of directions on some page | **gate, 100%** |
| Highlight matches target: the thing an A press would act on is always the one outlined | **gate** |
| No unprompted change: with no input, focus never changes over 60 s of a live scene; with the right stick held still, the highlight never changes | **gate, 0** |
| Nothing drawn: while browsing the draw list holds only the focus label and its "[A] <verb>" badge (checked on the draw list, not pixels) | **gate** |
| Slice widths; share of candidates not on the first page | data |
| Direction error: true angle vs the middle of the assigned slice | data |
| Steps to reach each candidate from the automatic focus | data |

It reruns on any `ambient.*`, `cycle.*` or `select.*` change, so the owner sees at once what a value does.

**Drills** (layer 2, the owner's tools; agents build them but never run them as a verdict):
- `drill choose <scene>` marks one random candidate with a flashing arrow and calls `intercept_actions(1)`, so A does nothing in the game. It records, per method (automatic, stepping, RB, LB) and per value set: time from arrow to A, inputs, highlight changes, A on the wrong thing. Two value sets can be compared back to back. Scenes: Sparse, Row, Crowd, Stacked, Fight (UX §8.4); Sparse and Row also while walking.

**Status: `drill choose` implemented by R03** (`src/harness/drill.{h,cc}`, module `drill` before `overlay`; `drill.h` is the authority; owner guide `docs/plan/handover/drill-choose.md`). Script command `drill choose SCENE [trials=N] [values=SET,...] [block=K] [seed=N] [walking=on] [human=on] [bot=on] [report=NAME]`.
- **Intercept.** The drill calls `host->intercept_actions(1)` and sets `act::set_intercept`: `world_act` still finds A's target (`act::last_press`) but issues no INTERACT or LOOK, so `perform` never runs for them (the engine's own gate only covers the host side). Both are undone at the end, on abort and at shutdown.
- **Trial.** One random candidate (not the previous one) gets a flashing arrow (draw-list lines, on the thing; plus a header line; no stick-driven marker). Every trial starts from the automatic focus (`focus::resume_auto`, B's effect, during the 0.7 s gap). A on the arrow's thing ends it; method = the focus source then (`auto`, `step`, `browse`, `wheel`). A while LB browses is ignored. The clock stops while a screen is open.
- **Records** (dump dir, `drill-choose-<scene>.json` + `.md`): rows (ms, inputs, browses, highlight changes, wrong A, retargets), `summary` per value set and method, `compare` per method across sets, and the session overrides of each set. Added to the session report as `drill.choose_*`.
- **Value sets** are applied at block boundaries through the tunables registry (preset, `default`, `current`, `key=val;...`) and the values in force before the drill are restored at the end. `block=1` alternates sets trial by trial.
- **Real pad.** `human=on` lifts `FGP_IF_DISABLE_REAL_DEVICES` and steps the script device aside while the drill runs (the adapter sets the flag for every script run). `bot=on` lets the script device choose, for the smoke test.
- `drill verb` is dropped (owner, 2026-12-19); it would name a verb and times the action wheel: which stick, one motion or two steps, wrong wedges.

### 6.8 Fixture saves

- Saves live in `~/Games/fo-ce-dev/saves/<name>/` and are **never in git**.
- `harness-scripts/saves.md` in the repo documents how each save is produced (a script from a new game, or a manual note).
- `fo-dev-run -L` installs a save into a free slot.

### 6.9 Every acceptance test uses it

Every runtime task's acceptance check is "`fo-dev-run … -x <script>` exits 0", plus unit tests. Scripts are committed under `harness-scripts/<profile>/`. Feel-related tasks end with a **report handed to the owner**, never a verdict.

---

## 7. Phase overview (details in `docs/plan/tasks.md`)

| Phase | Content | Exit |
|---|---|---|
| **B1 Foundations** | Skeleton, C API, gestures, contexts and bindings, tunables registry, script device and harness, pointer driver, focus model, validator and runtime, overlay focus frame; adapter v0 with hooks, UI enumeration and screen tags; `fo-dev-run` harness flags; main-menu graph for both profiles; v4 tunables sync and hex-outline fix (off the critical path) | **The pad navigates the main menu in the real game through a focus graph, verified by `walk_graph` in both F2 and Fo1in2.** |
| B2 Stick-walk early | Walk spike (W01), world candidates, **world focus** (automatic focus, stepping, browsing), stick-walk, camera, interact/look commands, Tuning page MVP, session report, walk report, choosing audit | Mechanical walk report and choosing audit handed to the **owner** for the stick-walk decision |
| B3 Screens | Every screen graph from UX §4 (both profiles), badges/glyph atlas, fallback ladder, library screens | Validator plus live walks pass on all screens |
| B4 Combat and targeting | Destination hex, combat targeting, aimed shot, use-on, **wheels**, world-map steering (path line dropped) | Task scripts from UX §8.3 complete pad-only |
| B5 MVP gate | Dropped (owner, 2026-12-19): gauntlets, telemetry, Steam double-input handling. Now: per-screen smoke scripts plus a short owner playthrough | Mechanical gates (UX §8.6) pass; owner sign-off |
| Contingent | World-map square destination | Only if steering fails mechanically |
| T2/T3 | Remap screen, key palette, Approach, cruise, Nearby list, SDL3, fallout1-ce adapter | — |

**Conventions for every task:**
- When the acceptance check passes, **commit and push immediately**.
  - Library: `main` (or a short-lived branch if the change is risky). `git pull --rebase` first. Stage only the task's files.
  - Engine fork: `dev/<topic>` branches, pushed to `origin` only.
- Author is the repo's configured `0x537711` identity, with **no AI attribution or Co-Authored-By lines**.
- Never push a broken build.
- Never open gamepad-fork sources.
- Never judge feel.

---

## 8. Risks

1. **Stick-walk on a pathfinding engine.** Path re-issue may stutter, stop-at-next-hex may need an engine accessor, and walk clamping relies on map-edge data that not every map has.
   - Mitigation: spike W01 first, and the mechanical walk report. (Resolved: the owner accepted stick-walk on 2026-12-19.)
2. **World-map steering on click-to-travel.** The same risk as stick-walk, on `wmWorldMapFunc`: re-issued destinations may stutter, stopping may have no clean engine entry point, and encounters interrupt travel. Mitigation: the WM1 spike step first (accessor for set-destination and stop), the same mechanical checks (stuck, off-map, stops on release), and the map-square destination designed as the contingent replacement.
3. **Reach fence cost.** One `query_path` per destination step (≤ 12/s) runs the engine pathfinder each time. W01 measures its cost; if it causes frame hitches, the fallback is an appended optional `enum_reachable_tiles` callback (API version 2), computed once per turn and AP change.
4. **Engine hex cursor through pointer placement.** Placing the engine pointer in combat may trigger engine hover side effects (object hover info after the engine's 250 ms hover test). M02 checks this in captures; if it appears, the adapter suppresses the hover test while the pad owns the pointer, or the destination falls back to `FGP_DRAW_HEX_OUTLINE` plus an overlay AP label.
5. **Unfocused injection.** If some engine path reads SDL keyboard state directly (sfall `key_pressed`), logical-key injection will not reach it. Verified in E02, with workarounds listed there.
6. **Cursor-as-hover activation** on hover-sensitive screens. Mitigation: the one-poll hover wait, `key:` activations, and live walks.
7. **Event-code drift** (Fo1in2, mods). Mitigation: profiles, coverage against snapshots, the ladder, and signatures in telemetry.
8. **Overlay cadence and fades.** Mitigation: forced present on generation change, and `overlay_suppressed`.
9. **Camera follow without engine support.** Discrete tile scrolls may look steppy. Mitigated by the pixel path (`FGP_CMD_SCROLL_PX`, `smooth-camera.md`), which needs the engine hook; a host without it falls back to the tile-step camera. The smoothing, settle and ease times are tunables, and the owner judges the result. Remaining risk: the engine hook changes `mapScroll`'s refresh condition and the map origin for every caller; the guard is residual 0 at rest.
10. **Candidate coverage.** Stepping and browsing depend on accurate `ON_SCREEN` flags and hot points. The adapter's hot-point search is tested against scene dumps, and the audit gates reachability at 100%.
11. **Data written against UX v2.** L06 (bindings), L09 (graph model) and L12 (harness) are in flight. If L06 lands v2 vocabulary (`target.pick_dir`, `marker.move`, D-pad swap/mode, `radial.open` on hold West), task L06b corrects the data; the code paths are the same.
12. **Steam Input double input.** The heuristics need real-hardware verification.
13. **Scope.** About 25 screens × 2 profiles of graphs. They are mechanical once snapshots exist, which suits parallel Sonnet tasks.

## 9. Owner questions and what their answers change

UX v4 §9 is normative. Decided answers are in the default data; the rest stay in data where possible.

| # | Question (UX §9) | Status | Where the answer lives | Data only? |
|---|---|---|---|---|
| A | Choosing and the action wheel | **Decided**: browse on LB; wheel on hold A (LS) and hold RB (RS); tap RB nothing | `data/bindings/default.json` (`select.browse`, `radial.open:object` on `a`/`rb`), `select.radius_hexes`, `hold.action_wheel_ms`, `wheel.action_stay_open`, `hold.radial_mode` | Yes (landed `fede072`) |
| B | Where the global shortcuts live | **Decided**: shortcuts wheel on hold Menu; View = Inventory; D-pad ↑ swap, ↓ mode / hold Sneak | `default.json`, `data/wheels/shortcuts.json` | Yes |
| C | What still names a place | **Decide in batch 4** | Combat destination hex (stays). Cell grid: `fallback.cell_grid`. "Ground" target: `combat.ground_target`. | **Yes, except removing the combat destination hex.** Without it the only way to move in combat is the wheel's **Approach** (T2), which would move to MVP and need a way to move to cover without a target. That is code and a UX change. |
| D | World map without a marker | **Decide in batch 4** | Accept: as designed (§3.12). Cruise: T2 code, already planned. | **Accept: yes. Reject (marker back): no.** A world-map marker is a module and a UX change. |

**Defaults you can change after playing** (UX §9) are already data: purist Survey (`camera.look_survey` plus a line-of-sight filter flag), glyph set (`overlay.glyph_set`), the X-opens-wheel preset (`data/bindings/x-wheel.json`), convenience items (per-feature settings) and rumble (`rumble.strength`). **Yours after playing:** stick-walk (the path walk is the contingent build) and every tunable, from the session reports.

None blocks batch 1.
