# fallout-gamepad: implementation backlog

Source of truth for behaviour: [`../design/ux-spec.md`](../design/ux-spec.md) v4.3. For structure: [`../design/architecture.md`](../design/architecture.md) v5. For the API: `include/fallout_gamepad/fallout_gamepad.h`. Section references below (§) point at the architecture unless marked "UX".

**v4 update (2026-12-19).** UX v3 removed the right-stick picker, the continuous hex marker and the world-map marker. Task IDs are kept so dependencies stay valid; the content of P01, M02, U01, Q01 and WM1 changed, and L16, L17, R03 and the conditional L06b are new. Status is tracked in the table below.

**v5 update (2026-12-19).** Owner decisions A and B (UX v4 §9): one browse mode on hold LB (`select.browse`, `select.radius_hexes`) (superseded by v6); the action wheel on hold A (left stick, walking stops, LS gated until neutral after) and hold RB (right stick), release picks, a centred release cancels, tap RB nothing; shortcuts wheel on hold Menu. The data, the bindings module (wheel close and LS gate) and tests landed in `fede072`, so **L06b is not needed**. P01, X01, U01, Q01 and Z04 below are updated.

**v6 update (2026-12-21, refreshed 2026-12-24 by D1).**
- UX v4.3, `18c903e`: a bare right-stick push browses (`world/focus.cc` `stick_browse`), hold LT + **LS** pans, LB is free. The `select.browse` held mode and `world.select` stay for layers only. Since `ded5088` (T3.3) hold LB in exploration is loot-only D-pad stepping (`world.loot`; the default button is an owner question).
- The inventory item wheel on hold A, `716501f` (V02): this reverses V01's "no custom item wheel".
- The PR879 adoption batch (T1.x, T2.x, T3.x, B2–B5, 2026-12-22..24) is tracked in the local plan `docs/plans/TODO.md` (gitignored); the rows below summarise what landed.
- Commit hashes in this file older than `16b21c5` are pre-squash. They are in the local branch `archive/pre-squash`, not on origin.

**Scope cut (owner, 2026-12-19).** Dropped: PL1 (path line), WM2, Z03 (Steam double-input), Z04 (telemetry), Z01/Z02/Z05 (replaced by one smoke-script item in Z01), `drill verb`, further R03 work. Hints are **glyph badges only** (the hint bar is being removed by G02c). Kept: M02, X01, U01, WM1, the remaining screen tasks (called shot, death/movie/credits contexts), V01 inventory actions (the game's own hold-and-drag menu), the pointer click fix.

## Rules for every task

1. **Read first.** Read the referenced sections and `/home/user/workspace/FO-1-2-controller/AGENTS.md`.
2. **Clean room.** Never open gamepad-fork sources. Engine glue may read engine source.
3. **Tests first.** Library code is test-first (doctest). A task is done only when its **acceptance check** passes. Live checks run **only through `tools/fo-dev-run`** (muted, Xephyr, workspace 8).
4. **Commit and push as soon as the acceptance check passes.**
   - **Library** (`fallout-gamepad`): `main`. Run `git pull --rebase` before pushing. Stage only your task's files.
   - **Engine fork** (`engine/fallout2-ce`): branch `dev/gamepad-adapter`, based on `dev/run-in-background`. Push to `origin` only.
   - **Identity:** the repo's configured `0x537711` identity. **No Co-Authored-By or any AI attribution.**
   - **Never push a broken build.** WIP goes on a WIP branch.
5. **Feel is the owner's call.**
   - Every speed, threshold, curve and timing is a tunable in `data/tunables.json`. Never put one in code.
   - Report measurements. Never write "feels good/bad".
6. **Saves.** Test saves live in `~/Games/fo-ce-dev/saves/`, never in git.
7. **Licences.**
   - New files in the fork's `src/gamepad/` carry an MPL-2.0 header.
   - Edits inside existing engine files stay under the SUL.
   - Library files carry MPL-2.0 headers. Data and art are CC0.
8. **Executor model.**
   - **opus**: design-heavy core code.
   - **sonnet**: mechanical work.
   - The suggestion can be overridden by the coordinator.
9. **Hints are glyph badges only** (owner decision 2026-12-19, UX §6.2). There is no hint bar, hint line, coach or peek, and no hint text anywhere: do not add `hints` lists, hint strings or text lines (V01 inventory verbs and the S-* screen agents included). Show what a button does with a badge: `glyph.focus` on the focused node, `glyph.always` on every button a shortcut presses (the validator's `shortcut_badge`), and in the world "[A] <verb>" beside the name label (hud).
10. **Shared-file hotspots.** Rebase carefully on these. Keep your edits to each one a few lines (a module registration):
   - `src/core/ctx.cc`
   - `CMakeLists.txt`
   - `data/tunables.json`
   - `include/fallout_gamepad/fallout_gamepad.h`. Only L02 shapes it. Later tasks may **append** fields or functions, noting it in their commit message.


## Status

| Task | State | Commits |
|---|---|---|
| L01 | **done** | `0a3b0a3`, `09fd200` |
| H01 | **done** | `bbb5a0d` |
| L02 | **done** | `0f85910`, `f6b8c00` |
| L03 | **done** | `b12b445`, `b7f11e3`, `7eee478` |
| L07 | **done** | `0f84507` |
| L14 | **done** (hex outline shape fixed by L17) | `f020efe` |
| E01 | **done** | fork `5210bea9` |
| L04 | **done** | `2b5c4e8` |
| L05 | **done** | `81520ce`, `bd35cab` |
| L08 | **done** | `289222b`, `e0d92f2` |
| E03 | **done**: Fallout 2 main menu = six 39×39 buttons, `code_up` 105/110/108/111/99/101 (`i n l o c e`), `code_down` 1111 | fork `3b5a99d3`, `32960980`, `a9d7b179` |
| L15 | **done** (appended `fgp_sdl2_rumble`) | `8e364c1` |
| L09 | **done** | `1886c7a` |
| L12 | **done** | `b4ee452`, `00650d7` |
| L06 | **done** | `fc6ed7c`, `d0da2a6` |
| L17 | **done** | see git log |
| L16 | **done** | see git log |
| L11 | **done** (regions, adjusters, computed edges and the fallback ladder too; notes in architecture §3.5.1, §3.6) | `f1bf73b`, `e0899f7` |
| L13 | **done** (notes in architecture §6.5) | see git log |
| G02c | **done**: the hint bar is gone (owner decision 2026-12-19: "glyphs next to focused gui options", not a list of bindings). Removed in every context with the coach, View peek (`hints.peek`), verbosity, margin rail, `data/hints/`, `data/strings/`, the screen graphs' `hints` lists (key now ignored) and `hint_corner`. Badges: A beside the focused control, always-on badges on shortcut buttons (B Cancel/Done/Back, X/Y targets, `activate:` bindings) also on library pages; world "[A] <verb>" beside the focus' name label (browse and Survey too, focused thing only); the picking button's glyph on the highlighted wheel wedge; A on the fallback ladder's focused control. Toasts kept. `large_hints` → `large_badges`. Validator: `shortcut_badge`, `badge_overlap` added, `hint_*`/`action_unhinted` retired | see git log; fork `dev/gamepad-g02c` |
| L10 | **done** | `d4cdf4a` |
| E02 | **done** | fork `a138bab2`; library `6d6b631` |
| D01 | **done** | `99dd364` |
| UX-A/B data | **done**: bindings, contexts, tunables and the wheel close / LS gate in `bindings.cc` for owner decisions A and B | `fede072` |
| M01 | **done**: both games exit 0, three runs each; Options → B restores focus (fix `9d78f61`); record in [`milestones/B1.md`](milestones/B1.md) | `9d78f61`, `6364c92`; fork `1a3ff42c` |
| C01 | **done**: `harness-scripts/fo2/world-candidates.fgps` on fixture `fo2/arroyo-village` (saves.md): 19 candidates, pin goes stale after a reload, `tools/hex-align-check` edge deltas ≤ 1 px; engine cursor hidden in pad mode (hooks 18, 19) | see git log; fork see log |
| W01 | **done**: walk primitives in the fork (`gamepad_walk.cc`, accessors in `animation.cc`), harness `move_to`/`stop_move`/`query_path`/`query_tile` + walk trail, fixture saves; findings in [`spikes/W01.md`](spikes/W01.md) | `0a7b876`; fork `4b3c8c5c`, `73b8b64a` |
| T01 | **done**: Controller settings (minimal), Tuning page, session report; notes in architecture §3.14, §3.15; live walks in `harness-scripts/*/tuning.fgps`, the in-game way in (Options → Y → Tuning) in `fo2/tuning-ingame.fgps` (fixture `fo2/arroyo-temple`) | see git log |
| P01 | **done**: `world_focus` module (focus, ambient, cycle, select), `hold_with`, `tools/choose-audit` (ctest `choose-audit` over `scenes/` and `tests/fixtures/scenes/`), unit suite `tests/test_world_focus.cc`; live smoke `harness-scripts/{fo2,fo1in2}/world-focus.fgps` (both exit 0); fork: clearing an outline refreshes the outlined rect (no 1 px residue); notes in architecture §3.7, §6.7 | see git log; fork `dev/gamepad-p01` |
| R03 | **done** (code stays; no further work scheduled, owner 2026-12-19): `drill choose` (`src/harness/drill.{h,cc}`), A intercepted in `act.cc`, per-method and per-value-set records; owner guide in [`handover/drill-choose.md`](handover/drill-choose.md); live smoke on fo2 `scene-sparse` | see git log |
| H02 | **done**: owner playtest guide in [`handover/playtest-guide.md`](handover/playtest-guide.md) (launching, what works, Tuning, drill, reports, gaps); no verdicts; refreshed by D1 (2026-12-24) | see git log |
| F01 | **done**: fallback ladder per rung in FakeHost (`test_focus_runtime.cc`), areas (list stops driven by the game's keys), landing toast and hint line (the line was replaced by an A badge in G02c), `fallback.area_max_pct`; live on Preferences, Load Game (slot 2) and the quit confirm in both games: `harness-scripts/{fo2,fo1in2}/f01-fallback.fgps`; notes in architecture §3.6 | see git log |
| R01 | **done**: adjusters with `value_query` (limit = bump, per-row +/- pairs, held acceleration), per-region memory kept with the screen memory, tab regions, `computed` ring scope with the visit-every-member run, the text field → OSK seam (`focus::set_osk_provider`, var `osk`), list scroll edge cases; validator checks `adjuster_step`, `text_field_osk`, `computed_ring`, `list_true_end`; FakeHost suite `tests/test_focus_r01.cc`; authoring guide [`../design/screen-authoring.md`](../design/screen-authoring.md) | see git log |
| Q01 | **done** except `drill verb` (**dropped (owner, 2026-12-19)**; was to need R03's drill runner; the `wheel` event and state JSON `wheel.last` carry its measurements: stick, steps, wedges, ms): `wheel` module (`src/widgets/wheel.{h,cc}`), `data/wheels/{object,shortcuts}.json` + schema, `wheel.hysteresis_deg`, `wheel.radius_px`, `FGP_RADIAL_*` verbs; unit suite `tests/test_wheel.cc`; live `harness-scripts/fo2/q01-wheels-{door,talk}.fgps`, `harness-scripts/fo1in2/q01-wheels{,-talk}.fgps`. Use item on / Use skill on run the engine's own item picker and Skilldex on the wheel's target (no `targeting.use` needed). Quick load's confirm is the engine's Yes/No box; its default focus is the fallback's, not No yet | see git log; fork `dev/gamepad-q01` |
| G02 | **done** (hint bar removed again by G02c): module `hud` (`src/overlay/hud.{h,cc}`, glyphs/hintdata/png beside it): badges by anchor (always-on green, focus amber, X/Y beside A, hold arc, rim), hint bar (screen hints, `data/hints/hints.json` lists, live labels, verbosity, ≤ 6, placement rules 1-4 with collapse and View peek), first-run coach (persisted), toasts (all toast emitters, Q01's included; disconnect toast); Q01 wheel centre glyph and wheel hint line; Controller settings rows (glyph style, hint bar, badges, large hints); validator `glyph_unbound`, `glyph_art`, `hint_label`, `hint_overflow` + hints.json checks; pixel goldens `tests/golden/hud_*.png`. Open: library pages keep their own text hint line; F01's fallback line is still text. G02b fixes (coordinator review of the live captures): one bar (the coach line replaces the entries), bar on the game area at a screen-height scale (2× at 720) with row wrapping, margin rail opt-in; Q01 wheel wedges get uniform boxes with a fallback icon box and a radius that grows from `wheel.radius_px` until no two wedges touch (`wheel::layout`, tested for every set of 2-8 slots). Every drawn wedge now has art: slot `icon` in `data/wheels/*.json` (`game:<name>` via host query `icon.<name>` + `fetch_icon`; `lib:wheel_quicksave`/`wheel_quickload`, our CC0 atlas icons, for Quick save/load); live `harness-scripts/{fo2,fo1in2}/q01-wheel-icons.fgps` (state `wheel.slots[i].icon`) | see git log; fork `dev/gamepad-g02b` |
| S-dialog | **done**: `dialog` and `review` graphs for fo2 and fo1in2 (fo1in2 patches fo2: Tell Me About), snapshots `snapshots/*/{dialog-1,dialog-2,review-1}.json`, walk scripts `harness-scripts/*/{dialog,review}.fgps`, replay tests `tests/test_focus_s_dialog.cc`; engine branch `dev/gamepad-s-dialog` (window tags `dialog` and `script`, screen tag `review`). Y works from every node since PTR (X uses the `b` hotkey). **Gap fix (gd):** RS and LT/RT page the speaker's text from every node: screen field `text_scroll` (`key:arrow_up` / `key:arrow_down`, the engine pages per arrow key), new digital inputs `rs_up` / `rs_down` bound in the `dialog` context only, no RS badge (the arrows are the text). Party members: `combat_control` under Barter/Trade (region `require_element`, absent for other speakers; fo1in2 chains it as Tell Me About's fallback, same spot), and a `partycontrol` graph for the Combat Control panel (Use Best Weapon/Armor, five dispositions, Talk = entry and B, Trade; Trade ↓ Custom); the engine tags that window `partycontrol` / `partycustom` so the dialogue graph no longer matches it, and the Custom panel runs the fallback ladder (UX Tier 2). Validator and walker follow `fallback` chains; the walker counts an always-disabled node as absent. Snapshots `snapshots/*/{dialog-3,partycontrol-1}.json`, live `harness-scripts/fo2/{dialog-party,dialog-paging}.fgps`, `fo1in2/dialog-party.fgps` (fixtures `fo2/party-sulik`, `fo2/long-speech`, `fo1in2/party-ian`, saves.md), host JSON `dialog`. Open: edges into a disabled disposition (Sulik's and Ian's Coward) take the nearest node and are skipped by the walker; the Custom panel has no graph | see git log; fork `dev/gamepad-gd` |
| S-inventory | **done** for `inventory`, `itempicker` and `quantity` (the quantity prompt and the explosive timer share one window description, so one graph; screen id `quantity`, screen tag and context `counter`), fo2 and fo1in2 (fo1in2 patches fo2: a second item column, rows 1000-1011): snapshots `snapshots/*/{inventory-1,itempicker-1,quantity-1,quantity-2}.json` (`quantity-2` is the timer, which has no All), walk scripts `harness-scripts/*/{inventory,itempicker,quantity}.fgps`, replay tests `tests/test_focus_s_inventory.cc`; engine branch `dev/gamepad-s-inventory` (screen tags `inventory`, `itempicker`, `counter`; queries `counter.value`, `inv.pid`, `inv.in_bag`). The §4.13 layout fix: Value ↓ All (Done where there is no All), All ↓ Done, Done ↓ Cancel, Done ← is an edge. Open: (1) the **inventory verb menu has no graph**: the engine's menu is a press-and-drag cursor menu (no window, no buttons), so until V01 A and Y on an item examine it (right click, click, right click) and X is unbound; (2) **no pad route to the quantity prompt or the timer** exists in the engine UI (both open from that menu or a drag between panes), so `quantity.fgps` opens them with a local dev hook (keys q/t under `FGP_DEV_QTY=1`, not in any branch) and cannot run from the committed engine alone; (3) the quantity walk used preset `click-hover-2` because the engine dropped the first click after the pointer jumped between its +/- buttons; PTR's `pointer.click_leave_polls` covers it and the preset is gone from `quantity.fgps` (not re-run live: needs the dev hook); (4) walk_graph: adjust steps now wait for the pointer's clicks and accept the pointer on the +/- button; (5) the item list is the engine's row-major slot grid (two columns in fo1in2): ↑/↓ step in reading order, ←/→ leave the list; (6) an item row's A is examine only (activation checks `activate=none`: examine does not change the screen) | see git log; fork `dev/gamepad-s-inventory` |
| S-chareditor | **done**: `charselect`, `chareditor` (creation), `chareditorplay` (level-up and info variants of the skill rows), `perk` and the editor popups (`chareditorage`, `chareditorsex`, `chareditoropts`, `chareditorname`) for fo2 and fo1in2 (fo1in2 extends fo2), snapshots `snapshots/*/{charselect,chareditor,chareditorplay,perk,chareditor{age,sex,opts,name}}-1.json`, walk scripts `harness-scripts/*/{charselect,chareditor,chareditorplay,chareditorinfo}.fgps` (the perk picker is walked by `chareditorplay`), replay tests `tests/test_focus_chareditor.cc`; engine branch `dev/gamepad-s-chareditor` (screen tags `editor`, `editorplay`, `editorage`, `editorsex`, `editoropts`, `perk`; keys `editor_toggle`, `perk_select_only`, `editor_folder_prev/next`; queries `editor.*`, `perk.*`). Runtime: the cursor returns to the focus after an adjuster step through a +/- control, which rests on the control first; the walker waits for the adjuster's limit check. A on a perk row moves focus to Done (activation `focus:<node>`, validator: target a focus stop, not in `on_focus`), a second A takes the perk (`chareditorplay` checks host `perk_owed` 1 → 0). Open: LB/RB on charselect step the arrows and buttons (the screen `bindings` override is not applied); name entry keeps the default name unless typed on a physical keyboard (OSK dropped, owner 2026-12-19); the play-mode tab strip is one adjuster, so right from a tab cannot reach the derived stats; the creation `skills` left edge goes to `derived@nearest` | see git log |
| S-saveload | **done**: `saveload` (Save and Load share one graph), `saveload_desc` (the description popup), `options` (six entries with CE Help), `prefs` (knobs, switches, sliders and the player-speed box as adjusters) and `dbox` (confirm and message boxes, entry on the second button = No) for fo2 and fo1in2 (the fo1in2 files are empty patches: both games lay the windows out identically), snapshots `snapshots/*/{saveload-1,saveload_desc-1,options-1,prefs-1,dbox-1,dbox-2,dbox-3}.json`, walk scripts `harness-scripts/*/{saveload,options,prefs,dbox,dbox_message}.fgps`, replay tests `tests/test_screens_saveload.cc`; live `walk_graph` exits 0 in both games (saveload 16 nodes / 68 edges, saveload_desc 3 / 12, options 6 / 24 + 4 activations, prefs 23 / 116, dbox 2 / 8; message box 1 of 2 nodes). Engine branch `dev/gamepad-s-saveload`: keys `ls_slot_N`, `pref_inc_N` / `pref_dec_N` / `pref_cycle_N`, queries `saveload.row` and `prefs.value(N)` (`gamepad_screens.cc`), event codes in `loadsave.cc` and `preferences.cc`, screen tag `textinput` on the description popup (contexts.json routes it to `dbox`). Open: the engine pre-fills no save description (UX wants map and date); no "Discard changes?" box on Preferences and Default does not confirm (the engine has none); B clicks Cancel on Save/Load and Preferences and Done on Options since PTR (the popup and message boxes keep Esc); slot pages assume 10 full pages (the page row is four click regions); the one-button message box needs the hand-made `corrupt-slot` fixture (saves.md) | see git log |
| S-pipboy | **partly done**: `pipboy` (logo page, Status, Automaps and a place's levels, Archives, Alarm clock; fo1in2 is an empty patch) and `automap` (Scanner, Cancel, detail switch) for fo2 and fo1in2, snapshots `snapshots/*/{pipboy-1..5,automap-1}.json`, walk scripts `harness-scripts/*/pipboy.fgps` (fo2 on `arroyo-village`, fo1in2 on `junktown`: the Vault 13 cave forbids resting), replay tests `tests/test_screens_pipboy.cc`; live `walk_graph` exits 0 in both games (pipboy 12 nodes, 30-42 edges per state across 6 states; automap 3 / 12). Engine branch `dev/gamepad-s-pipboy`: queries `pipboy.{qloc_rows,disk_rows,rows0,rows2,rows5,nav_rows,sublevel}` (`pipboy.cc` `pipboyGamepadRows`, registered in `gamepad_screens.cc`). **Open:** (1) **no `townmap` graph**: it shares the world-map window (`wmBkWin`, entrances are buttons `code_up` 49+ with exit code 2069), has no engine condition yet, and no scripted route reached it (the Den and Arroyo exit grids were not reachable with `move_to`); needs a route to a town map plus a `townmap` condition or window tag; (2) the Pip-Boy's bottom Back/More is one button (code 528) whose click side decides, and it leaks one copy per tab switch (`_hot_back_line` is never set), so Back/More are two region lists and 528 is ignored; the status page shares each row button between a quest location (left) and a holodisk (right), so those are region lists too; (3) LT/RT move focus to Back/More, they do not click them; (4) off-focus clicks (Automaps after Status) were lost until PTR; the scripts' TEMP `preset click-hover-2` is gone since PTR; (5) the quest sub-list and holodisk text pages are unsnapshotted (the fixtures have no holodisk, one quest location); (6) automap order is by geometry (Scanner, Cancel, switch), the UX table puts the switch in the middle; (7) the Y badge is the alarm clock's `always` glyph; B on Close has no badge of its own | see git log; fork `dev/gamepad-s-pipboy` |
| S-barter| S-barter | **done** for `barter`, `loot` and `steal` (steal is the loot window without Take All: the one `loot` graph, `take_all` absent), fo2 and fo1in2 (fo1in2 barter extends fo2; fo1in2 loot patches fo2: two item columns per side, so lists `yours_b` and `theirs_b` hold the second columns), snapshots `snapshots/*/{barter-1,loot-1}.json` (+ `fo1in2/loot-2`, a populated one), walk scripts `harness-scripts/*/{barter,loot}.fgps`, replay tests `tests/test_focus_s_barter.cc`; live `walk_graph` exits 0 in both games (fo2 barter 6 nodes / 22 edges, loot 8 / 16; fo1in2 barter 6 / 22, loot 8 / 30 on a populated two-column list; no failed edges). Items move by **`drag:<node>`** (new activation form: press, drag onto a virtual drop zone, release; the engines' only move-item route): A on a row moves it to the other side (barter: onto the table or back), a looted stack's quantity prompt starts at all (engine, pad drag only; stealing starts at 1). Engine branch `dev/gamepad-s-barter`: `inventory.cc` row counters, queries `inv.rows.{yours,theirs,your_offer,their_offer}`, `inv.rows.{yours,theirs}.b`, `inv.subject`. Open: (1) the fo2 barter script needs S-dialog's `dialog` graph and window tag (Maida), the fo1in2 one too (Killian); (2) **steal not opened live**: no skilldex route to it in the adapter, covered by the loot graph; (3) loot `prev`/`next` (stacked corpses) unsnapshotted and not exercised; (4) the barter fixtures' player has no items, so `your_inv` and `your_offer` are absent in the walks (the walks cover a populated their-offer table); the quantity-prompt-at-all path was not run live (no stack in the fixtures' containers); (5) X (Take All) and Menu (Offer) are clicks from another node, so they need `pointer.click_hover_polls` above 1; (6) the Y/X item menu (examine) and the party arrows are not bound; (7) the `list_true_end` warnings stay (no per-row item key). **Fix (owner bug):** the quantity prompt opened over barter/loot was claimed by the barter/loot graph (their match was the game mode + any modal window; the prompt keeps that mode and is modal, and both sort before `quantity`), so the focus sat off the prompt; both matches now require `!counter`. Covered by `harness-scripts/fo2/barter-stack.fgps` (fixture `fo2/klamath-barter`: stacks both ways through the prompt, counts checked in the host JSON `barter` block) and the replay tests on `snapshots/fo2/quantity-3.json` (live, over barter) and `quantity-1` with loot set; a live loot stack is still not run (no reachable container in the fixture) | see git log; fork `dev/gamepad-s-barter` |
| V01 | **done** (owner scope 2026-12-19: the game's own UI, no custom item wheel; superseded 2026-12-21 by V02, `716501f`): in `inventory` (fo2, fo1in2) **hold A** right-clicks to the arrow cursor and holds the pointer down on the item or slot, so the engine opens its menu (Look / Use / Unload / Drop / Cancel); D-pad/LS up/down move the held pointer one icon (`pointer.menu_step_px`), releasing A picks, the hand cursor comes back; the highlighted icon wears the A badge (engine query `actmenu.*`). Tap A examines (since V02 it wears armour from the list). **X / Y** on a list item drag it onto Item 1 / Item 2 (equip, load the weapon held there, put into the bag held there); **X on a slot** drags its item to the last visible list row (unequip; the engine puts it into the item on that row instead when that is a container). Node field `hold_menu`, action `nav.hold_menu` (inventory context: A = tap `nav.activate`, wheel `nav.hold_menu`); since V02 A's wheel is `radial.open:item`, and `nav.hold_menu` is implemented but unbound (`data/bindings/default.json` `inventory`). Harness: `engine.<path>` predicates read the host JSON; `PATH=none` holds for an absent key. Live: `harness-scripts/{fo2,fo1in2}/v01-verbs.fgps` on fixtures `*/v01-items` (saves.md) assert equip left/right, unload, load, put in bag, use, drop, look, unequip, then reload without cycling, sneak, rest; FakeHost `tests/test_focus_v01.cc`. Engine host actions: `reload` (the pointer UI only reloads by cycling the item's modes) and `sneak` (the game's own hotkey 1); host JSON block `inv`. **V01b:** X on an **armour** item drags it onto the Armor slot (wear) instead of Item 1. This uses the conditional activation `{"if": "inv.is_armor", "then": "drag:armor", "else": "drag:item1"}`, and engine query `inv.is_armor(pid)` answers it. X on the Armor slot drags it back. The live scripts wear the leather armour, take it off, and check `engine.inv.armor` | fork `dev/gamepad-v01`, `dev/gamepad-v01b` |
| PTR | **done**: clicks on a node other than the focused one were lost. Root cause: the engine's window manager makes one hover transition per poll (leave the hovered button, then enter the new one on the next poll) and takes a press only on the button it already hovers, so a click whose move left a hovered button pressed one poll too early. Fix: the pointer driver waits `pointer.click_leave_polls` (default 1) more polls before the press when a click moves the pointer from the spot the engine last saw (`src/pointer/driver.cc`). FakeHost model of that engine behaviour `tests/fake_host/gnw_pointer.{h,cc}`, tests `tests/test_pointer_gnw.cc` (off-focus Review, back-to-back All/Done, +/- jumps, B on Save/Load and Options). Workarounds removed: dialogue Y from any node, B = Cancel/Done on `saveload`, `prefs`, `options`, no preset in `quantity.fgps`. Harness `graph off|on SCREEN` (screen-authoring.md §7) keeps the fallback ladder testable on known screens; `f01-fallback.fgps` turns off `prefs`, `saveload`, `options`, `dbox`. No engine change | see git log |
| M02 | **done** (owner scope 2026-12-19: `step` only, the `dest.motion = glide` comparison mode and its tunables are not built; PL1 dropped): `src/world/hexgrid.{h,cc}` (twelve directions, `screen`/`even` sectors with `dest.sector_hysteresis_deg`, alternation, neighbour via `screen_to_tile`), `src/world/dest.{h,cc}` (module `dest` before `world_focus`; step on engage, deflection-rate repeat capped by `path.query_hz`, fence = walkable + in scroll bounds + `query_path` reachable with `ap_cost <= ap`, `dest.skip_hexes` skip-over, bump event + tag nudge `dest.bump_nudge_px/_ms`, clears on B / tap LT / walk / player moving / turn end / map change / mouse mode / lapse; A claims `world.interact`, B claims `world.cancel`), hud tag "[A] Walk n AP", engine hex cursor through pointer placement; FakeHost tests `tests/test_dest.cc`; live `harness-scripts/{fo1in2,fo2}/m02-dest.fgps` exit 0 (fo1in2 `scene-fight`; fo2 `arroyo-temple` with hold-Y combat). Fence cost (reported, no verdict): at most 2 `query_path` per step (1 without a skip), per-turn cache; engine `path_us` mean 16-21 us, max 31 us. **Open:** question C is still formally open; a held stick against the fence repeats the refusal (and its bump event) at the step rate | see git log; fork `dev/gamepad-m02` |
| S-skilldex | **done**: `skilldex`, `elevator` and `worldmap` (the location list's D-pad chain only; steering and place stepping are WM1) graphs for fo2 and fo1in2 (the fo1in2 files patch fo2: `extends`; worldmap has 15 list rows there), snapshots `snapshots/*/{skilldex-1,elevator-1,worldmap-1}.json`, walk scripts `harness-scripts/*/{skilldex,elevator,worldmap,worldmap_scroll}.fgps`, replay tests `tests/test_screens_skilldex.cc`; engine branch `dev/gamepad-s-skilldex` (host actions `worldmap` and `worldmap_all`, queries `elevator.current` and `worldmap.row_area`, empty list rows reported disabled). Open: see the S-skilldex task report; the worldmap context's D-pad ←/→ and X entries were removed from `data/bindings/default.json` (they fall back to nav.left/right/secondary) so the graph's edges and the Town/World badge can be walked, WM1 binds them again; → on a list row goes to Town/World until then (the walker cannot reach it any other way) | see git log |
| S-final | **done**: `calledshot` graph (eight part buttons in two columns + Cancel; entry memory, else Torso; Cancel ↑ returns to the last part through the `parts` region; Cancel and B send Esc; fo1in2 extends fo2), snapshots `snapshots/*/calledshot-1.json`, walk scripts `harness-scripts/*/calledshot.fgps` (walk_graph 9 nodes / 40 edges, both games, exit 0), replay tests `tests/test_screens_s_final.cc`. **movie, credits, death need no graph** (UX §4.21): their existing bindings were exercised live by `harness-scripts/*/{movie,credits,death}.fgps`, all exit 0 in both games (A never skips and B arms `movie_skip_armed`, a second B skips each intro movie; credits: A nothing, B exits; death: A ignored inside `guard.death_ms`, then A returns to the main menu). Engine branch `dev/gamepad-s-final`: screen tags `calledshot` and `death`. Open: (1) ~~called shot not opened by a real aimed attack~~ done by X01 (`x01-combat.fgps`: hold RT on a live target in both games; the `scene-fight` rat beside the player is alive); the walk scripts still use the local dev hook; (2) the death script needs a local dev hook (`FGP_DEV_DIE=1` kills the player ~400 main-loop ticks after the load; not in any branch) and runs in a scratch copy; (3) the movie script needs `skip_opening_movies=0` in the game dir's `fallout2.cfg` (the dev dirs have 2); (4) the engine's death screen takes any key; the `death` bindings send Esc; (5) the called-shot buttons' mouse-enter codes equal their part index; the pad walk never selected a part by hover | see git log; fork `dev/gamepad-s-final` |
| U01 | **done**: module `world_use` (`src/world/use.{h,cc}`; legal sets per mode, Self first as "Self", first selection = legal focus, else Self, else nearest; browse excludes Self), `world_focus` use mode (stepping groups via `cycle.cc` overloads, no ambient focus), badge "[A] <label>", A = direct `FGP_CMD_USE_SKILL_ON`/`USE_ITEM_ON` with `arg -1` (the hot-point click missed targets in the clipped map edge; architecture §3.13), B = host action `cancel_use`; `FGP_Q_SCRIPTED`/`FGP_OF_SCRIPTED` for script-only scenery; FakeHost tests `tests/test_world_use.cc`; live `harness-scripts/{fo2,fo1in2}/u01-use-on.fgps` exit 0 on fixtures `fo2/u01-klamath`, `fo1in2/u01-casino` (saves.md): First Aid on self (game_time +18000, "You look healthy already."), Lockpick door unlocked (fo2 23290, fo1in2 21483), Stimpak on scenery (Bulletin Board / Slot Machine, last_act type 7, "That does nothing."), fo2 also B cancel. Engine branch `dev/gamepad-u01` (queries `use.mode`/`use.label`, actions `cancel_use`, `use_active_item`, keys `skilldex_*`, host JSON `game_time`, `messages`). Open: no live check of a use started from a library flow (wheel/Skilldex without an engine cursor) or in combat | see git log; fork `dev/gamepad-u01` |
| WM1 | **done** (and the `townmap` graph S-pipboy could not reach, its open item 1): module `worldmap` (`src/world/worldmap.{h,cc}`): LS steering (re-issue on angle, half look-ahead, host stop; `steer_min_issue_ms`), `STOP_MOVE` on release at the `WORLDMAP` safe point, settling (`FGP_MP_CURRENT`, else within `settle_px`), D-pad ←/→ `worldmap.place_prev/next` nearest first and frozen like §3.7 (`cycle.freeze_ms`), ring + name + A badge on the chosen place, A travel / enter / stop, B stop / clear, X key `t`; list sync both ways through the S-skilldex `worldmap` graph's `item_key` (`worldmap.row_area`): a row reached with ↑/↓ is the chosen place and A travels there, stepping moves the list focus to the place's row, scrolling it into view with the list's own scroll control first (`focus::request_scroll`, direction and steps from `worldmap.list_index`; gap fix gw); a move at the list's visible end follows the row it scrolls onto; A with nothing chosen acts on the focused row (was: entered the party's place; gap fix gw); in that graph ←/→ are now edges, ↓ past the last row reaches Town/World (badge `worldmap.town`) and A there presses it. Header comments of `FGP_CMD_STOP_MOVE` and `FGP_CMD_WORLDMAP_TRAVEL` (travel to the party's own position enters, as a click does). `townmap` graph fo2 + fo1in2 (computed ring of entrances + Town/World, X = `t`, B = Escape, memory per `townmap.area`), snapshots `snapshots/*/townmap-1.json`, replay test `tests/test_screens_townmap.cc`. Walker: computed list up/down are walked, unbound directions skipped, computed rings probed with same-direction runs, disabled rows do not count as rows, and `walk_graph lists=run` tests a list's up/down by pressing to its end (the S-skilldex `worldmap` scripts use it). Focus runtime: empty (disabled) rows past the focus mark a list's end, so ↓ takes the edge instead of scrolling the last place out of view. All known places reach the library: the adapter's `enum_map_points` returned at most 64 (fo1in2 has 65 areas, area 64 was dropped); it now returns the total as the `enum_*` convention says (gap fix gm; `worldmap_scroll.fgps` asserts host `known_places` = module `places`: 49 fo2, 65 fo1in2). FakeHost tests `tests/test_worldmap.cc`. Live (`harness-scripts/*/{wm1-worldmap,townmap}.fgps`, both exit 0 in both games; encounters off in the scratch dir, saves.md "WM1"): north 2 s moved the party 87 px (fo2) / 45 px (fo1in2) with 0 px sideways, stopped on release, still for ≥ 1 s; D-pad ×2 → Klamath / Vault 15, A travelled (4.6 s / 16.8 s), arrived chosen, A entered the map; route of 7 legs: stuck 0, off-map 0, movement after release 0; `townmap` walk_graph 2 nodes, 8/8 edges both games | fork `dev/gamepad-wm1` (hook 17 block in `worldmap.cc`, `gamepad_worldmap.cc`, `townmap` screen tag, harness host actions `worldmap` / `worldmap_all`, query `townmap.area`, `worldmap.list_index`) |
| X01 | **done**: module `combat` (`src/world/combat.{h,cc}`, after `world_act`): RT tap `attack.fire` / hold RT `attack.aimed` queue `FGP_CMD_ATTACK` (arg 1 aimed, arg2 1 = non-hostile: the host asks "Attack <name>?" with No focused; `combat.confirm_nonhostile`) on the focus; no target: the first press only selects; a target that died or left is never silently replaced (`combat.retarget_guard_ms`); hold Y `combat.end` asks `combat.can_end` and sends host `end_combat` or `end_turn`; panel "75%  4 AP  blocked / out of range" under the focus label (`combat.panel`, hidden while the right stick browses); "Ground" pseudo-candidate (`combat::kGroundHandle`, no outline, `FGP_CMD_ATTACK_TILE` at the destination hex) only while `combat.tile_attack_legal` is 1 and `combat.ground_target` is on (the adapter reports 0). `world_focus` in combat: the automatic focus is the turn's first selection (`combat.last_target`, else the nearest hostile in sight `FGP_OF_IN_LOS`, else the nearest hostile) at turn start and whenever there is none; a step from the last hostile into the others bumps and labels "Others". Tap A does nothing on a hostile in combat; the wheel opens on the focus (never the destination hex). Called-shot Cancel and B now click Cancel (no Esc; works live since PTR). FakeHost tests `tests/test_combat.cc`; live `harness-scripts/{fo2,fo1in2}/x01-combat.fgps` (fixtures `fo2/temple-fight`, new, and `fo1in2/scene-fight`) and `x01-end-combat.fgps` (`fo2/arroyo-temple`, `fo1in2/vault13`) exit 0: turn starts on the adjacent hostile, D-pad step and back, RT punch (AP -3), hold RT opens the body-part screen, B clicks Cancel (no AP), Head and back to Torso + A fires the aimed punch (`hit_location` 3), hold Y ends the turn (`rounds` +1) or combat (`in_combat` false), target HP drops (`target_hp_lost_total`). Engine branch `dev/gamepad-x01` (`combatGamepadAttack`, `combatGamepadCanEnd`, `combatGamepadEndCombatOrTurn`: a refused end combat ends the turn; hook `gamepadAdapterNoteAttack`; queries `combat.can_end`, `combat.tile_attack_legal`, handle `combat.last_target`; host JSON `combat{rounds, attacks, target_hp*, hit_location, cmd}`; `query_target` hit chance -1 when the shot is refused, "out of range" only for the engine's out-of-range refusal). Exploration RT (gap gx, done): with `player.attack_ready` 1 (the active hand is in an attack mode: weapon or unarmed, not reload) RT tap / hold on a focused living critter or door queues `FGP_CMD_ATTACK` in `FGP_PHASE_WORLD` = the engine's crosshair click (`combatAttackThis` → `_combat`), which starts combat with the attack; hold RT makes that opening attack aimed (engine `gGamepadOpeningAim`); same non-hostile confirm; otherwise tap RT is the item button and hold RT nothing. No separate `targeting.attack` context. Ground: **the engine never accepts a hex** (`_combat_attack`/`_combat_check_bad_shot` take a defender object; the crosshair click picks only a critter or a door; grenades are thrown at a critter, a miss scatters), so `combat.tile_attack_legal` stays 0 truthfully and Ground never shows in fallout2-ce. Live `harness-scripts/{fo2,fo1in2}/x01-explore-attack.fgps` (`fo2/arroyo-village`: confirm No, then beside the villager Yes, combat + punch; `fo1in2/junktown`: hold RT on Kalnor, Yes, the body-part screen, Torso aimed punch `hit_location` 3) exit 0; engine `dev/gamepad-gx`. Open: (2) `combat.can_end` checks only the active combatants (the engine's join check runs critter scripts), so end combat may be refused, and then the turn ends; (3) Fallout 2 refuses skills in combat, and after the refusal the engine keeps its use cursor, so `targeting.use` stays until B (U01; the fo2 script checks B leaves at no cost); in combat the use list starts on the combat target, not Self (U01's "current focus if legal"); (4) the harness's RNG seed is the ms since start, so rolls repeat run to run: the fo2 script needs four turns of punches before one hits | see git log; fork `dev/gamepad-x01` |
| X01-rt | **done** (owner feedback 2026-12-21: "having attack on RT sucks", RT kept attacking doors): out of combat RT never attacks: tap RT is host `use_active_item` (the item button; with a weapon or unarmed the engine enters combat without an attack, `interface.cc` `_intface_use_item`), hold RT bumps `nothing`; the exploration RT attack of gap gx is gone (`player.attack_ready` is no longer asked). In combat RT / hold RT send `FGP_CMD_ATTACK` only on a living critter; on a door, container, scenery, item or corpse they do nothing (bump `not_critter`, counter `combat.counts.not_critter`; not the item button, which with a weapon arms the engine's crosshair). The action wheel has no Attack slot (`data/wheels/object.json`). Live: `harness-scripts/fo2/rt-door.fgps` (`fo2/klamath-downtown`: RT on the Door in exploration = item button, no attack; in combat RT tap and hold on the Door = nothing, AP unchanged), `{fo2,fo1in2}/x01-explore-attack.fgps` rewritten (hold RT on a villager / Kalnor: nothing; tap: item button, combat without an attack), `{fo2,fo1in2}/x01-combat.fgps` unchanged (RT on the hostile ant attacks). FakeHost: `tests/test_combat.cc`. | see git log |
| W02 | **done** | pre-squash: stick-walk `src/world/walk.{h,cc}`, `tests/test_walk.cc`, live `harness-scripts/{fo2,fo1in2}/w02-walk.fgps` |
| K01 | **done** | pre-squash: camera `src/world/camera.{h,cc}`, `tests/test_camera.cc`, live `harness-scripts/{fo2,fo1in2}/k01-camera.fgps`; LT + LS pans since `18c903e` |
| A01 | **done** | pre-squash: `world.interact/look/cancel`, `src/world/act.{h,cc}`, `tests/test_world_act.cc`, live `harness-scripts/fo2/a01-interact.fgps` |
| R02 | **done** | pre-squash: `walk_route`, `choose_audit` (`src/harness/{route,audit}.{h,cc}`), `harness-scripts/routes/`, reports under `docs/plan/handover/reports/{walk,choose}/` |
| G01 | **done** | pre-squash: glyph set and atlas (`data/glyphs/`), `tools/build_glyphs.py`, ctest `glyph-atlas` |
| BRW | **done**: browse by true screen bearing from the player | `cbf7273`; fork `dev/browse-bearing` |
| WLK-exit | **done**: stick-walk reaches exit grids | `2743509`; fork `dev/exit-grid-walk` |
| WLK-block | **done**: stick-walk crosses scroll-blocker lines as a click does | `e37c3d8`; fork `dev/ncr-tandi-walk` |
| TALK | **done**: pad Talk walks like `actionTalk`; `harness-scripts/fo2/talk-walk.fgps` | `fe1ed3e`, `946eade`; fork `dev/talk-walk-pin` |
| OVL-reset | **done**: `fgp_sdl2_render_reset`; `harness-scripts/fo2/overlay-window-toggle.fgps` | `847b07e`; fork `dev/overlay-renderer-reset` |
| DESC | **done**: the item description box beside the inventory; `harness-scripts/fo2/describe.fgps` | `68a1fc8`, `ee10629`; fork `dev/item-describe`, `dev/desc-crisp` |
| V02 | **done**: item wheel on hold A in the inventory (`radial.item`, `data/wheels/item.json`), tap A wears armour; `harness-scripts/fo2/v01-wheel.fgps` | `716501f`; fork `dev/inventory-wheel` |
| BADGE-words | **done**: a word beside each badge of the focused element; the harness dump waits for its PNG frame | `9d5a808`, `0a574b8`; fork `dev/qty-done-badges` |
| UX-4.3 | **done**: bare RS browses, LT + LS pans, LB free | `18c903e`; fork `dev/rs-browse-ls-pan` |
| T1.1 | **done**: per-tick motion and camera trace with validators (`src/harness/trace.{h,cc}`, `trace start/stop`, report sections `motion`/`camera`); reports in `handover/reports/walk/` ("T1.1 trace") | `a59930b`, `1ff6621`; fork `dev/motion-trace` (merged) |
| T1.2 | **done**: a toast when Controller settings fail to save on Done; `harness-scripts/fo2/t12-save-{fail,ok}.fgps` | `16c796f`; fork `dev/gamepad-atomic-write` (merged) |
| T1.3 | **done**: `gamecontrollerdb.txt` from the game and user dirs; toast for unrecognised pads | `7621a3f` |
| T1.4 | **done**: the right stick waits for neutral after every release-all and after a wheel closes; `harness-scripts/fo2/t14-rs-neutral.fgps` | `aacb9e6`, `a198227` |
| T1.5 | **done**: enemy-turn soak `harness-scripts/{fo2,fo1in2}/soak-enemy-turns.fgps`, debug counters `modules.context.entered`, `report.release_all`. Finding: the library does not tick during enemy turns, so `combat.wait` is never entered | `7ba658d` |
| T1.6 | **done**: `frame_check` compares the composited output with the raw frame; `harness-scripts/fo2/frame-check.fgps` (run with `fo-dev-run -w`, B4) | `9131ff2` |
| T2.1 | **done**: stick response curve, default 1.0; F3: one shared `stick.curve` (old `stick.l.curve` / `stick.r.curve` read as aliases) | `4073967`, F3 |
| T2.2 | **done**: `walk.run_source` (`deflection` default, or `game_pref`); `harness-scripts/{fo2,fo1in2}/w03-run-pref.fgps`. F3: with the preference on a light push walks (`walk.pref_run_on/off`); `fo2/w04-run-pref-on.fgps` | `daa3357`; fork `dev/prefs-running-query` (merged) |
| T2.3 | **done**: `cycle.empty_loot` off / demote / skip (default off); choose-audit reach gate | `7cd44f3`, `fb843de`, `620450c` |
| T2.4 | **done**: host notices as toasts (`overlay.host_notices`); first producer the level-up editor's refusal reason; `harness-scripts/{fo2,fo1in2}/chareditor-refusal.fgps` | `0c19e2f`; fork `dev/editor-refusal-toast` (merged) |
| T2.5 | **done**: the adapter's player-visible text in the fork's `gamepad.msg` (architecture §4) | `aeb0825`; fork `dev/gamepad-msg` (merged) |
| T3.1 | **done**: `walk.seamless` (default on since F2), `FGP_MOVE_SEAMLESS`, API version 3, preset `walk-seamless`; inert until the host answers `move.seamless` | `4d92a49`; fork `dev/seamless-walk` (merged) |
| F2 | **library part on main**: `walk.seamless` default on, preset `walk-seamless-off`; real run requests while overloaded or crippled (`FGP_PF_CAN_RUN` only for sneaking), `FGP_MOVE_RUN_REPEAT` (API version 5) so the engine's "You are overloaded." comes once per push; `harness-scripts/{fo2,fo1in2}/f2-overloaded-run.fgps`, fo1in2 ports of the `t31-*` scripts | fork `dev/overloaded-run` (needs merge + pin bump) |
| T3.2 | **done**: melee approach: "Reach N + attack M = T AP" panel (`combat.approach_panel`), `combat.approach` (unbound), Approach wedge; `harness-scripts/{fo2,fo1in2}/t32-approach.fgps`. No attack chaining (owner question) | `bd74bc3`, `de22888`; fork `dev/gamepad-approach` (merged) |
| T3.3 | **done**: hold LB in exploration = loot-only D-pad stepping (`world.loot`, `target.{prev,next}_loot`), choose-audit `loot_stepping` gate; the default button is an owner question | `ded5088` (reaches the game with the pin bump after `434f378`) |
| T3.4 | **done**: Controls help page from the live bindings (`src/widgets/help.{h,cc}`, `data/help.json`), Controller settings → *Controls help...*; `harness-scripts/{fo2,fo1in2}/help.fgps`, `fo2/help-ingame.fgps` | `c3934a1` |
| B2 | **done**: stick glyphs name the physical stick under Southpaw | `33fb177` |
| B3 | **done**: turn-boundary notifications (`FGP_N_PLAYER_TURN_BEGIN/_END`, API version 2): recentre, focus re-pick and destination clear at every turn | `434f378`; fork `dev/turn-boundary-notify` (merged) |
| B4 | **done**: `fo-dev-run -w` runs openbox in the Xephyr so fullscreen is real | `e0c4daf` |
| B5 | **done** (engine part awaiting merge): the level-up editor's skill rows after every point is spent; `chareditor-refusal.fgps` checks focus and the refund | `03300c9`; fork `dev/chareditor-skill-rows` |
| F1 | **done** (engine part awaiting merge + pin bump): the library ticks during enemy turns (`FGP_PHASE_COMBAT_WAIT`, API version 4): `combat.wait` live, only map scrolls act, presses queued then are dropped ("Enemy turn"); `combat.release_on_turn_change` (default off); `harness-scripts/{fo2,fo1in2}/wait-live.fgps` | see git log; fork `dev/enemy-turn-tick` |
| D1 | **done**: README, playtest guide and this file refreshed; stale `pending` flags removed | this commit |
| F4 | **done** (owner answers 8 and 23): `cycle.empty_loot` never treats a locked container as empty; the shadowed `world.rt` binding and the `osk` context (bindings, rule, `osk.*` actions, help words) deleted | this commit |
| F8 | **done** (owner-delegated, the no-leak rule of answer 8): hold-LB loot stepping counts a locked container as lootable whatever it holds (`candidates::is_lootable`); corpses unchanged | this commit |

---

## Batch 1: foundations → "the pad navigates the main menu in the real game via a focus graph, verified by the harness"

**Batch exit:** these two commands exit 0:
- `tools/fo-dev-run -g fallout2 -x harness-scripts/fo2/mainmenu.fgps -o /tmp/fgp/mm-f2`
- `tools/fo-dev-run -g fallout1in2 -x harness-scripts/fo1in2/mainmenu.fgps -o /tmp/fgp/mm-f1`

Each run:
- drives the main menu with scripted pad input, unfocused
- passes `walk_graph` (every node visited, every declared edge behaves, live coverage clean)
- writes `result.json` plus PNGs showing the focus frame

### Parallelism (waves)

| Wave | Tasks (parallel within a wave) | Waits for |
|---|---|---|
| 1 | **L01**, **H01** | — |
| 2 | **L02** | L01 |
| 3 | **L03**, **L07**, **L14**, **E01** | L02 |
| 4 | **L04**, **L05**, **L09** (after L03); **L08** (after L07); **E03** (after E01) | as listed |
| 5 | **L06** (after L05); **L10** (after L07, L09); **L12** (after L04, L07); **L15** (after L04); **L16** (after L03); **L17** (after L14) | as listed |
| 6 | **L11** (after L06, L08, L09); **E02** (after E01, L12, L14) | as listed |
| 7 | **L13** (after L10, L11, L12); **D01** (after L10, L12, E02, E03) | as listed |
| 8 | **M01** | all of batch 1 |

Critical path: L01 → L02 → L03 → L05 → L06 → L11 → L13 → M01. L16 and L17 are off the critical path and not needed for the batch exit; they are in batch 1 because they correct landed work and are cheap. L16 edits the `data/tunables.json` hotspot, so it rebases onto L06 if both touch it.

### Tasks

#### L01: Repo skeleton, CMake, CI (done)

| | |
|---|---|
| Model | **sonnet** |
| Repo / branch | fallout-gamepad / main |
| Depends on | — |
| Goal | Build skeleton per §5: targets `fallout_gamepad::core`, `fallout_gamepad::sdl2` (empty), `fgp-validate` (stub); options `FGP_BUILD_SDL2`, `FGP_BUILD_TESTS`, `FGP_BUILD_TOOLS`, `FGP_EMBED_DATA`, `FGP_HARNESS`; `CMakePresets.json` (`dev`, `ci`, `asan`); vendored cJSON (MIT, pinned, with its LICENSE); doctest (tests only); `.clang-format`; `cmake/embed.cmake` (files → C arrays); CI jobs 1, 2, 4, 5 of §5 (job 3 lands in L10). |
| Files | `CMakeLists.txt`, `CMakePresets.json`, `cmake/embed.cmake`, `third_party/cjson/*`, `tests/CMakeLists.txt`, `tests/main.cc`, `.clang-format`, `.github/workflows/ci.yml`, `src/core/ctx.cc` (empty TU) |
| Acceptance | Locally, `cmake --preset ci && cmake --build --preset ci && ctest --preset ci` passes. A trivial doctest passes. The pushed commit is green in GitHub Actions. A core-only build with `-fno-exceptions -fno-rtti` succeeds. |

#### H01: `fo-dev-run` harness flags (done)

| | |
|---|---|
| Model | **sonnet** |
| Repo / branch | fallout-gamepad / main |
| Depends on | — |
| Goal | Extend `tools/fo-dev-run` per §6.1. Keep all existing behaviour and the Xephyr `-title` format, which the i3 rule matches. New flags: <ul><li>`-x SCRIPT` exports `FGP_SCRIPT` (absolute path)</li><li>`-o OUTDIR` exports `FGP_DUMP_DIR`, creates it, and copies the engine `debug.log` and a launcher log there at exit</li><li>`-L SAVE` copies `~/Games/fo-ce-dev/saves/SAVE/` into the game dir's `data/savegame/SLOT10` (configurable slot via `-l N`) before launch and removes it after</li><li>`-T PRESET` exports `FGP_PRESET`</li></ul> Pass through any `FGP_*` env already set. When `-x` is used without `-t`, apply a default outer timeout of 300 s. Exit with the game's exit code, or with 124 if the outer timeout fired. Update the usage text. |
| Files | `tools/fo-dev-run` |
| Acceptance | <ul><li>`shellcheck tools/fo-dev-run` is clean.</li><li>`fo-dev-run -g fallout2 -t 20 -o /tmp/fgp/h01 -S 15:/tmp/fgp/h01/m.png` still reaches the menu, and `/tmp/fgp/h01` contains `debug.log` and `m.png`.</li><li>`-x /nonexistent` fails fast with a clear message.</li><li>`-L` with a dummy save dir copies the save in, then cleans it up. Checked by `ls` before and after.</li><li>The timeout exit code is 124.</li></ul> |

#### L02: Public C API v1 and context skeleton (done)

| | |
|---|---|
| Model | **opus** |
| Repo / branch | fallout-gamepad / main |
| Depends on | L01 |
| Goal | Write `include/fallout_gamepad/fallout_gamepad.h` exactly as §2: every type, enum and function, with doc comments. Add `fallout_gamepad_sdl2.h` declarations. Implement `fgp_create`/`fgp_destroy`/`fgp_last_error`/`fgp_register_condition` and stubs returning defaults for the rest. Build an internal module-registration pattern in `ctx.cc`: each module provides `init`/`tick`/`reset`, so later tasks add one line. Add `fgp_free`. |
| Files | `include/fallout_gamepad/*.h`, `src/core/ctx.cc`, `src/core/ctx_internal.h`, `tests/c_api_smoke.c`, `tests/test_ctx.cc` |
| Acceptance | <ul><li>`c_api_smoke.c` compiles as C99 with `-pedantic -Werror` and creates and destroys a context with a minimal host.</li><li>Struct-size checks pass.</li><li>A NULL required callback makes `fgp_create` fail with an error message.</li><li>ctest passes.</li></ul> |

#### L03: Tunables registry, JSON config loader, schemas (done)

| | |
|---|---|
| Model | **opus** |
| Repo / branch | fallout-gamepad / main |
| Depends on | L02 |
| Goal | <ul><li>**cJSON wrapper** with JSON-path error reporting.</li><li>**Layered data model** (§3.17): embedded defaults → profile → `fgp_load_data` → user `fallout-gamepad.json` → user `fallout-gamepad-tuning.json`.</li><li>**Tunables registry** (§3.15): `data/tunables.json` with key, type, default, range, unit, group and UX ref. Values are clamped and logged. `fgp_tunable_get/set`, presets (`data/presets/*.json`, `fgp_preset_apply`, `FGP_PRESET` honoured via init), and hot reload by polling `file_mtime` once a second.</li><li>**Seed `tunables.json`** with every value from UX §2.2, §4.3 (walk, pick, ambient, camera, pathwalk), §4.4 and §7 (sticks, triggers, hold scale, repeat, guards).</li><li>**JSON Schemas** for tunables and presets.</li><li>**CI check script** `tools/check-feel-literals.sh`: greps `src/` for numeric literals in files of feel modules, allowing only an annotated allowlist. Wire it into ctest.</li></ul> |
| Files | `src/config/*`, `src/tuning/tunables.{h,cc}`, `data/tunables.json`, `data/presets/*.json`, `data/schema/{tunables,preset}.schema.json`, `tools/check-feel-literals.sh`, `tests/test_config.cc`, `tests/test_tunables.cc` |
| Acceptance | Unit tests cover: <ul><li>a bad file reports file plus JSON path</li><li>out-of-range values are clamped with a log line</li><li>a user diff overrides one key</li><li>a preset applies</li><li>hot reload picks up a changed file (fake `file_mtime`)</li><li>every UX-listed key exists (a test lists the keys)</li></ul> |

#### L07: FakeHost and snapshot format (done)

| | |
|---|---|
| Model | **sonnet** |
| Repo / branch | fallout-gamepad / main |
| Depends on | L02 |
| Goal | A C++ test double implementing every `fgp_host` callback from scriptable state (windows, elements, conditions, screen tag, cursor, objects, tiles). It records `inject_key`, `perform`, pointer states, `set_engine_cursor` and captures. Also write `data/schema/snapshot.schema.json` (the format `fgp_debug_dump_screen` emits: windows, elements with all codes, rects, flags, tag, screen tag, conditions, profile) and a loader that turns a snapshot into FakeHost state. Add a hand-written sample snapshot of a 6-button menu. |
| Files | `tests/fake_host/*`, `data/schema/snapshot.schema.json`, `tests/fixtures/snapshots/sample-menu.json`, `tests/test_fake_host.cc` |
| Acceptance | <ul><li>The sample snapshot loads.</li><li>FakeHost enumerates its windows and elements in z order.</li><li>A modal window hides lower ones from `enum_windows` scope helpers.</li><li>Recorded injections appear in the log.</li><li>The schema validates the sample, using a schema check in ctest. Write it in Python (`jsonschema`) if available, else a minimal C++ checker.</li></ul> |

#### L14: Overlay draw list and SDL2 renderer (focus frame) (done)

| | |
|---|---|
| Model | **sonnet** |
| Repo / branch | fallout-gamepad / main |
| Depends on | L02 |
| Goal | Implement §3.16, minimal: <ul><li>a draw-list builder with all ops, `space`, image registry and generation counter</li><li>a focus-frame widget: 2 px amber plus a 1 px dark rim, colour from tunables when L03 lands (stub constants marked TODO until then); the declared-edge **nudge** (2 px out and back over 120 ms)</li><li>`fgp_sdl2_render_overlay`: logical items via the renderer's logical size; output-space items with the logical size temporarily cleared</li><li>a built-in fallback bitmap font (our own 6×10 ASCII, CC0) for debug text</li></ul> Glyph atlas and hints come later (B3). |
| Files | `src/overlay/drawlist.{h,cc}`, `src/overlay/focusframe.cc`, `src/overlay/font.cc`, `src/device/sdl2/render.cc`, `tests/test_drawlist.cc`, `tests/test_sdl2_render.cc`, `tests/golden/*.png` |
| Acceptance | <ul><li>Draw-list golden JSON for frame and nudge at t = 0/60/120 ms.</li><li>A pixel golden via `SDL_CreateSoftwareRenderer` on an offscreen 640×480 surface, with logical size set, matches within tolerance.</li><li>An output-space rect lands in a letterbox margin of a 1280×800 output.</li></ul> |

#### E01: Fork vendoring and adapter skeleton (done)

| | |
|---|---|
| Model | **sonnet** |
| Repo / branch | engine/fallout2-ce / `dev/gamepad-adapter` (create from `dev/run-in-background`) |
| Depends on | L02 (pushed) |
| Goal | <ul><li>`third_party/fallout-gamepad/CMakeLists.txt` with FetchContent pinned to the library's current `main` SHA (same style as `third_party/sdl2`).</li><li>Root `CMakeLists.txt`: `option(FALLOUT_GAMEPAD "..." ON)`, `add_subdirectory`, adapter sources, link `fallout_gamepad::sdl2` (which links core). Pass the engine's `SDL2_INCLUDE_DIRS`/`SDL2_LIBRARIES` through.</li><li>`src/gamepad/gamepad_adapter.{h,cc}` (MPL-2.0 headers): every `gamepadAdapter*` entry point named in §4 as an empty inline/no-op, with an `#if FALLOUT_GAMEPAD` switch inside the header.</li><li>Document local development: `-DFETCHCONTENT_SOURCE_DIR_FALLOUT_GAMEPAD=$WS/fallout-gamepad` in `src/gamepad/README.md`.</li></ul> No hook call sites yet. |
| Files | fork: `third_party/fallout-gamepad/CMakeLists.txt`, `CMakeLists.txt`, `src/gamepad/*` |
| Acceptance | <ul><li>Release build with `FALLOUT_GAMEPAD=ON` (pointing at the local library checkout) succeeds.</li><li>Release build with `FALLOUT_GAMEPAD=OFF` succeeds.</li><li>`fo-dev-run -g fallout2 -t 25 -S 15:/tmp/fgp/e01.png` reaches the main menu with the ON build (screenshot shows the menu).</li></ul> |

#### L04: Device model and script device (done)

| | |
|---|---|
| Model | **sonnet** |
| Repo / branch | fallout-gamepad / main |
| Depends on | L03 |
| Goal | §3.1: <ul><li>slots merged into one input state</li><li>last-used family</li><li>radial inner/outer deadzones per stick, from tunables</li><li>analog-to-digital with hysteresis (triggers, menu stick directions) from tunables</li><li>disconnect → `release_all` event</li><li>the drift rule (sub-deadzone input never counts as pad activity)</li></ul> The **script device** (§6.2) is a backend that can be fed `press`/`hold`/`stick`/`trigger` timelines by the runner. While active it gates out real devices (`FGP_IF_DISABLE_REAL_DEVICES`). |
| Files | `src/device/device.{h,cc}`, `src/device/script.{h,cc}`, `tests/test_device.cc` |
| Acceptance | Unit tests cover: <ul><li>hysteresis engage/release at the tunable values</li><li>radial deadzone rescale</li><li>two pads merged</li><li>family follows the last input</li><li>disconnect emits release-all</li><li>script device timelines produce the expected per-poll states</li><li>real-device input is ignored while a script runs</li></ul> |

#### L05: Gesture engine (done)

| | |
|---|---|
| Model | **opus** |
| Repo / branch | fallout-gamepad / main |
| Depends on | L03 |
| Goal | §3.2 / UX §2.2 completely: <ul><li>press, tap, hold, trigger hold (separate thresholds)</li><li>hold-to-confirm with progress 0..1</li><li>hold-release</li><li>held mode (LT) with tap detection (no panning occurred)</li><li>navigation and adjuster repeat curves</li><li>press-time latch</li><li>suppress-until-release</li><li>left-stick-neutral requirement</li><li>release-all</li><li>the View+Menu recovery chord (neither button's own gesture fires while both are down)</li></ul> All thresholds come from tunables and scale with `hold.scale`. Toggle alternatives (radial, camera, end turn) are tunable enums. |
| Files | `src/input/gesture.{h,cc}`, `tests/test_gesture.cc` |
| Acceptance | Table-driven tests, one or more per UX §2.2 row: <ul><li>tap vs hold boundary</li><li>RT 450 ms</li><li>hold-confirm early release does nothing</li><li>progress values</li><li>hold-release latch 120 ms</li><li>repeat timestamps</li><li>suppression across a context change</li><li>latch keeps the original binding on release</li><li>recovery chord fires at 1 s and blocks both buttons' own gestures</li><li>`hold.scale` 2.0 doubles every threshold</li></ul> |

#### L09: Focus graph model and compiler

| | |
|---|---|
| Model | **opus** |
| Repo / branch | fallout-gamepad / main |
| Depends on | L03 |
| Goal | §3.5 data model: <ul><li>`data/schema/screen.schema.json`</li><li>loader and compiler for screens: match, entry rules (`fixed`, `memory\|node`, `rule` with then/else), fallback chain, regions, nodes (button, list, toggle, adjuster, info, text_field), every `bind` kind, activations, edges (all values incl. `adjust:±n`, `computed`, `@memory`, `@nearest`, `exit:`), glyph anchors, hints, `ignore` with reasons, `back`, `commit`, guards</li><li>profile `extends` per file</li></ul> Compiles into an immutable runtime graph with resolved name references. Includes `fgp_debug_dump_screen` producing the snapshot format (L07 schema). |
| Files | `src/focus/graph.{h,cc}`, `data/schema/screen.schema.json`, `tests/test_graph.cc`, `tests/fixtures/screens/*` |
| Acceptance | <ul><li>Fixtures for every node and edge kind compile.</li><li>`extends` override works.</li><li>Malformed inputs give errors with JSON paths.</li><li>Dump output validates against the snapshot schema.</li></ul> |

#### L08: Pointer driver and arbiter (MVP subset) (done)

| | |
|---|---|
| Model | **opus** |
| Repo / branch | fallout-gamepad / main |
| Depends on | L07 |
| Goal | §3.4: <ul><li>click sequencing over polls (move, wait 1, down, wait 1, up), plus `right_click` and `hold_click`</li><li>placement with the 1 px world inset</li><li>`fgp_get_pointer`</li><li>per-event input-mode switching: mouse motion > 3 px, click, key or touch → mouse mode; pad input above the deadzone → pad mode</li><li>resume-from-mouse hook for focus (an interface the runtime calls)</li><li>warp-echo filtering</li><li>engine-move adoption</li><li>"mouse motion during stick deflection does not switch modes"</li></ul> The flap detector is in B5. |
| Files | `src/pointer/{driver,arbiter}.{h,cc}`, `tests/test_pointer.cc` |
| Acceptance | FakeHost tests cover: <ul><li>the exact per-poll pointer sequence for a click</li><li>mouse takeover and pad return</li><li>warp echo ignored</li><li>engine-moved cursor adopted</li><li>motion during deflection does not switch modes</li><li>`owned = 0` in mouse mode</li></ul> |

#### E03: Window visitor, UI enumeration, screen tags (done)

| | |
|---|---|
| Model | **sonnet** |
| Repo / branch | engine/fallout2-ce / `dev/gamepad-adapter` |
| Depends on | E01 |
| Goal | <ul><li>**Hook 15:** `windowManagerVisit(visitor, user)` in `window_manager.cc/.h` (read-only, top-down).</li><li>**Adapter UI callbacks:** `enum_windows`/`enum_elements` in `src/gamepad/gamepad_ui.cc`. Translate flags and the six event codes, convert to absolute rects, set the `FGP_EL_HOVERED` flag from the window's hovered button, tag known windows (at least `ifacebar` and `mainmenu`).</li><li>**Hook 16:** `GamepadScreenScope` RAII and tags in `mainmenu.cc`, `character_selector.cc`, `elevator.cc`, `dbox.cc` (`showDialogBox`), `credits.cc`, `game_movie.cc`, `endgame.cc`.</li><li>**Debug env:** `FGP_DEBUG_DUMP_UI=path` writes one enumeration JSON when the screen tag changes. A temporary aid until L12's `snapshot ui` is wired.</li></ul> |
| Files | fork: `src/window_manager.{h,cc}`, the seven screen files (1 line each), `src/gamepad/gamepad_ui.cc`, `src/gamepad/gamepad_adapter.h` |
| Acceptance | <ul><li>A build with `FGP_DEBUG_DUMP_UI` set and `fo-dev-run -g fallout2 -t 25` writes a JSON with screen tag `mainmenu`.</li><li>That JSON shows ≥ 6 enabled buttons whose rects match the screenshot (checked by drawing the rects onto the PNG with a small script, the PNG kept in `-o`).</li><li>The same is true for `fallout1in2`.</li><li>The OFF build is unaffected.</li></ul> |

#### L06: Contexts, bindings, dispatch

| | |
|---|---|
| Model | **opus** |
| Repo / branch | fallout-gamepad / main |
| Depends on | L05 |
| Goal | §3.3: <ul><li>`data/contexts.json` with all UX §2.8 contexts, parents and resolution rules</li><li>`data/bindings/default.json` (UX §2.3, §2.6, §2.7). Batch 1 needs at least `global`, `ui`, `mainmenu`, `movie`, `fallback`; enter all of them now, with actions not yet implemented marked `"pending": true` (validator-tolerated)</li><li>the binding model (gesture → action), stick roles per context</li><li>the action dispatcher for `nav.*`, `nav.commit`, `hints.peek`, `key:`, `host:`, `cmd:`, `seq:`</li><li>the context stack, with context-change suppression via L05</li><li>the `movie` two-press skip</li></ul> |
| UX v3 note | Bindings follow **UX v3** §2.3/§2.7/§2.8: View = Inventory; D-pad ←/→ `target.prev/next`, ↑ swap hands, ↓ tap attack mode / hold Sneak; RB/LB held modes `select.near`/`select.screen` in the world and `nav.tab_*` on screens (v5: LB `select.browse`, RB hold `radial.open:object`); hold A `radial.open:object`; hold Menu `radial.open:shortcuts`; contexts `world.select`, `radial.object`, `radial.shortcuts`. No `target.pick_dir` or `marker.move`. Each context declares `sticks: {ls, rs}` roles (§3.3); L3/R3 unbound. If this task lands with v2 vocabulary, **L06b** (sonnet, data only) fixes it. *(Landed with v3 vocabulary; v5 data in `fede072`; L06b dropped.)* |
| Files | `src/context/context.{h,cc}`, `src/input/bindings.{h,cc}`, `data/contexts.json`, `data/bindings/default.json`, `data/schema/{contexts,bindings}.schema.json`, `tests/test_context.cc`, `tests/test_bindings.cc` |
| Acceptance | <ul><li>FakeHost: condition and screen-tag changes resolve to the right context chain for every UX §2.8 row (table test).</li><li>An inherited binding is found and `none` blocks inheritance.</li><li>A context change suppresses a held A.</li><li>`key:escape` reaches `inject_key` with the resolved code.</li><li>Movie two-press within 3 s injects Esc once; one press alone does nothing.</li></ul> |

#### L10: Validator and `fgp-validate`

| | |
|---|---|
| Model | **opus** |
| Repo / branch | fallout-gamepad / main |
| Depends on | L07, L09 |
| Goal | §3.5.2, every check in the table, with stable error codes. Includes: <ul><li>coverage against snapshots</li><li>D-pad-only and ↑/↓ + LB/RB reachability</li><li>the reach budget</li><li>glyph anchors</li><li>hint/binding consistency (with L06's bindings when present; skip with a warning before that)</li><li>interface-bar coverage</li><li>the **stick-click rule** (§3.3: no `l3` where `ls` steers, no `r3` where `rs` steers; needs L06's stick roles, skipped with a warning before that)</li><li>both-profile mode</li></ul> CLI: `fgp-validate [--profile P] [--snapshots DIR] [--all] [--json]`, exit 0/1. Enables CI job 3. |
| Files | `src/focus/validate.{h,cc}`, `tools/fgp-validate.cc`, `tests/test_validate.cc`, `tests/fixtures/invalid/*.json` (one per rule), `.github/workflows/ci.yml` (job 3) |
| Acceptance | <ul><li>Each invalid fixture yields exactly its expected error code.</li><li>A valid sample passes.</li><li>CLI exit codes are correct.</li><li>CI job 3 is green.</li></ul> |

#### L12: Harness core

| | |
|---|---|
| Model | **opus** |
| Repo / branch | fallout-gamepad / main |
| Depends on | L04, L07 |
| Goal | §6.3–6.4: <ul><li>the `.fgps` parser (v1 grammar; unknown commands are an error with a line number)</li><li>the runner driving the script device and synchronising on predicates and poll counts</li><li>commands: `profile`, `device`, `timeout`, `preset`, `wait_until`, `expect` (context, screen, focus, conditions, any state-JSON path), `press`, `hold`, `stick`, `trigger`, `key`, `host`, `dump`, `snapshot ui`, `snapshot scene` (stub until B2), `step`, `exit`</li><li>`fgp_debug_state_json`</li><li>output: `result.json` (pass/fail, failures with line numbers, timings), dumps, PNG requests via `capture_frame`</li><li>exit codes 0/1/2/3 via `request_exit`</li><li>a watchdog</li></ul> |
| Files | `src/harness/{script,runner}.{h,cc}`, `src/core/state_json.cc`, `data/schema/result.schema.json`, `tests/test_script.cc`, `tests/test_runner.cc`, `tests/fixtures/scripts/*.fgps` |
| Acceptance | <ul><li>Parser fixtures pass, including error cases.</li><li>FakeHost runs a script: `wait_until` succeeds on a condition flip, a failing `expect` gives exit 1, a syntax error gives exit 2, a timeout gives exit 3.</li><li>`result.json` validates against the schema.</li></ul> |

#### L15: SDL2 device backend (done)

| | |
|---|---|
| Model | **sonnet** |
| Repo / branch | fallout-gamepad / main |
| Depends on | L04 |
| Goal | §3.1 SDL2 backend: <ul><li>`fgp_sdl2_init/shutdown/handle_event/update`</li><li>hot-plug, family detection, positional buttons, the paddle table (unbound)</li><li>rumble passthrough</li><li>mouse, keyboard and touch activity → `fgp_notify`</li><li>never sets the background-events hint</li></ul> Not needed for the batch exit, but lets the owner try a real pad on the main menu. |
| Files | `src/device/sdl2/backend.cc`, `tests/test_sdl2_backend.cc` |
| Acceptance | Virtual-joystick tests (SDL dummy video driver): <ul><li>attach → connected</li><li>button and axis mapping</li><li>detach → release-all</li><li>Deck VID scores above a generic pad</li><li>the hint is never set (assert `SDL_GetHint` is NULL/0)</li></ul> |

#### L16: Tunables sync with UX v3

| | |
|---|---|
| Model | **sonnet** |
| Repo / branch | fallout-gamepad / main |
| Depends on | L03 |
| Goal | Bring `data/tunables.json` (and the L03 key-list test) in line with §3.15 "v4 key changes" and UX v3 §4.3/§4.4/§2.4: <ul><li>add `cycle.order` (enum distance/clockwise/left_to_right), `cycle.freeze_ms`, `cycle.freeze_hexes`, `cycle.count_label`</li><li>add `select.near_radius_hexes` (v5: replaced by `select.radius_hexes`), `select.max_angle_deg`, `select.min_sep_deg`, `select.max_slots`, `select.hysteresis_deg`, `select.smooth_ms` (`engage`, `release`, `latch_ms` exist; check their defaults against UX §4.3)</li><li>add `focus.release_hexes`</li><li>add `dest.motion` (step/glide), `dest.sectors` (screen/even), `dest.step_rate`, `dest.repeat_delay_ms`, `dest.skip_hexes`, `dest.glide_speed`; `pathwalk.step_rate`</li><li>add `worldmap.steer_lookahead_px`, `worldmap.steer_reissue_deg`, `worldmap.steer_min_issue_ms`</li><li>add `wheel.steer` (either/left/right), `wheel.stay_open`</li><li>remove `marker.speed`, `marker.curve`, `marker.dt_clamp_ms`, `pathwalk.marker_speed`</li></ul> Every key has its range, unit, group and UX reference. Also add the non-feel settings named in §9 (`fallback.cell_grid`, `combat.ground_target`, `overlay.glyph_set`, `rumble.strength`) wherever L03 keeps settings; if it has no settings file yet, list them in the task's commit message for T01. |
| Files | `data/tunables.json`, `tests/test_tunables.cc` (key list), `data/presets/*.json` only if they reference removed keys |
| Acceptance | <ul><li>ctest passes, including the schema check and the key-list test updated to the v3 list.</li><li>`grep -rn 'marker\.' src data` finds nothing.</li><li>`tools/check-feel-literals.sh` passes.</li></ul> |

#### L17: Hex outline is Fallout's hexagon

| | |
|---|---|
| Model | **sonnet** |
| Repo / branch | fallout-gamepad / main |
| Depends on | L14 |
| Goal | §3.16 "Hex outline": change `FGP_DRAW_HEX_OUTLINE` in `src/device/sdl2/render.cc` from L14's flat-top hexagon to Fallout's pointy-top tile hexagon, vertices `(x+w/2, y)`, `(x+w−1, y+h/4)`, `(x+w−1, y+3h/4)`, `(x+w/2, y+h−1)`, `(x, y+3h/4)`, `(x, y+h/4)` with `w = rect.w`, `h = rect.h`, integer division (for 32×16 this is exactly the engine's `_tile_grid` art: (16,0) (31,4) (31,12) (16,15) (0,12) (0,4)). Add a draw-list helper `hex_outline_at(tile_centre)` that emits a 32×16 box centred on the point. Update the pixel golden. Update the comment on `FGP_DRAW_HEX_OUTLINE` in the header to say "Fallout's pointy-top tile hexagon" (comment only; no ABI change). |
| Files | `src/device/sdl2/render.cc`, `src/overlay/drawlist.{h,cc}`, `tests/test_sdl2_render.cc`, `tests/golden/*.png`, `include/fallout_gamepad/fallout_gamepad.h` (comment line only) |
| Acceptance | <ul><li>A new test renders a 32×16 hex at (0,0) on the software renderer and checks that the six vertex pixels above are set and that (0,8) and (31,8) are set while (0,0), (31,0), (0,15) and (31,15) are not.</li><li>The updated golden matches.</li><li>ctest passes.</li></ul> |

#### L11: Focus runtime (MVP subset)

| | |
|---|---|
| Model | **opus** |
| Repo / branch | fallout-gamepad / main |
| Depends on | L06, L08, L09 |
| Goal | §3.5.1: <ul><li>per-tick window and element enumeration down to the first modal window</li><li>screen-stack matching (push/pop with focus restore and suppression)</li><li>node resolution with absent-node fallbacks</li><li>`nav.*` along edges: node, wrap, edge (bump + nudge + `nav.bump` event), `@memory`, `@nearest`, list prev/next with scroll control</li><li>entry rules, the fallback chain, focus memory (screen + subject query)</li><li>activations via the driver: click, `key:`, `host:`</li><li>`nav.commit`, `nav.back` (including `"back": "edge"`)</li><li>the reply-set guard</li><li>focus-frame emission (L14)</li><li>resume-from-mouse</li></ul> Adjusters, regions and computed neighbours may land in B3 (R01); keep the code paths stubbed with clear errors. |
| Files | `src/focus/runtime.{h,cc}`, `tests/test_focus_runtime.cc` |
| Acceptance | FakeHost scenarios: <ul><li>main-menu sample: the `rule` entry picks Load when `saves.exist`=1 and New otherwise; ↑ from Intro wraps to Exit; ←/→ bump and emit `nav.bump`; A clicks with the exact pointer sequence; B does nothing</li><li>modal push/pop restores focus, and the closing press does not reach the parent</li><li>list identity survives a refill</li><li>resume-from-mouse focuses the element under the cursor</li></ul> |

#### E02: Adapter core and harness glue

| | |
|---|---|
| Model | **opus** |
| Repo / branch | engine/fallout2-ce / `dev/gamepad-adapter` |
| Depends on | E01, L12, L14 |
| Goal | Hooks 3–7 and 9–14 at the call sites in §4. Adapter callbacks: <ul><li>`get_state`: GameMode → condition bits registered by name, screen tag, cursor, viewport/output rects, map generation, `overlay_suppressed`; player fields may stay -1 until B2</li><li>`resolve_key`/`inject_key` via `enqueueInputEvent`</li><li>`resolve_action`/`perform` for `FGP_CMD_HOST_ACTION` using the hotkey table in §4</li><li>`query_int("saves.exist")`</li><li>`log`, files, `file_mtime`</li><li>`capture_frame` (composited via `SDL_RenderReadPixels` in the overlay hook; raw via the screenshot buffer; lodepng)</li><li>`dump_host_json`, `request_exit` (normal quit, then `_exit` after 5 s)</li></ul> Env parsing: `FGP_SCRIPT`, `FGP_DUMP_DIR`, `FGP_PRESET`, `FGP_DEBUG_OVERLAY`. **Verify the unfocused path:** in Xephyr, injected logical keys and pointer placements take effect. If some path reads SDL keyboard state instead, document it and add the workaround. |
| Files | fork: `src/input.cc`, `src/mouse.cc`, `src/svga.cc`, `src/main.cc`, `src/combat.cc`, `src/worldmap.cc` (1–7 lines each), `src/dbox.cc` (2), `src/gamepad/{gamepad_adapter,gamepad_queries,gamepad_harness}.cc` |
| Acceptance | `harness-scripts/fo2/smoke.fgps` (written in this task, in the library repo) does: <ul><li>`wait_until screen=mainmenu`</li><li>`dump`</li><li>`key escape` (no effect expected on the menu)</li><li>`expect screen=mainmenu`</li><li>`exit`</li></ul> Running `fo-dev-run -g fallout2 -x … -o /tmp/fgp/e02` exits 0 and leaves state JSON, host JSON and a composited PNG. A second script injects `host:options`-equivalent keys and expects the screen tag to change, which proves unfocused injection works. OFF build still builds. |

#### L13: `walk_graph` live walker

| | |
|---|---|
| Model | **opus** |
| Repo / branch | fallout-gamepad / main |
| Depends on | L10, L11, L12 |
| Goal | §6.5: <ul><li>static validation of the live-resolved graph, including live coverage</li><li>a BFS walk using real synthesised nav presses through the pipeline</li><li>per step: the expected node is focused, the cursor is inside its rect, and the element reports hovered</li><li>edge and bump checks; wrap checks</li><li>optional `activate=safe` with back-out</li><li>JSON report plus optional per-node PNG</li></ul> |
| Files | `src/harness/walker.{h,cc}`, `data/schema/walk-report.schema.json`, `tests/test_walker.cc` |
| Acceptance | <ul><li>A FakeHost main-menu sample walks clean.</li><li>A fixture with a deliberately wrong edge, and one with an unreachable node, each fail with the right report entries.</li><li>A fixture where the hover flag never sets fails "not hovered".</li></ul> |

#### D01: Main-menu graphs for both profiles

| | |
|---|---|
| Model | **sonnet** |
| Repo / branch | fallout-gamepad / main |
| Depends on | L10, L12, E02, E03 |
| Goal | <ul><li>Take snapshots of the main menu in both games via `snapshot ui mainmenu`, using a script plus `fo-dev-run -o`. Commit them under `snapshots/{fo2,fo1in2}/mainmenu-1.json`.</li><li>Author `data/screens/fo2/mainmenu.json` from UX §4.1. The entry rule is `saves.exist` → Load, else New. E03's dump already gives the Fallout 2 bindings: Intro `code_up` 105 (`key:i`), New Game 110 (`n`), Load Game 108 (`l`), Options 111 (`o`), Credits 99 (`c`), Exit 101 (`e`); all six share `code_down` 1111, so bind by `code_up` only. The dev game dirs run at 1280×720 logical, so nothing in the graph or script may assume 640×480.</li><li>Author `fo1in2/mainmenu.json` via `extends`, overriding only what differs.</li><li>Write `harness-scripts/{fo2,fo1in2}/mainmenu.fgps`: wait for the menu; expect the entry node; press ↓ ×6 and check wrap; `walk_graph report=… frames=on activate=none`; exit.</li></ul> |
| Files | `snapshots/*/mainmenu-1.json`, `data/screens/*/mainmenu.json`, `harness-scripts/*/mainmenu.fgps` |
| Acceptance | `fgp-validate --all --snapshots snapshots/` exits 0, including coverage with no unbound elements and every `ignore` carrying a reason. Full live pass is M01's job. |

#### M01: Batch-1 integration milestone

| | |
|---|---|
| Model | **opus** |
| Repo / branch | both (library `main`, fork `dev/gamepad-adapter`) |
| Depends on | all batch-1 tasks |
| Goal | Bump the fork's FetchContent pin to the library SHA that has everything. Run the batch-exit commands for both games and fix integration defects in the owning modules, each fix its own commit. Record the run in `docs/plan/milestones/B1.md`: commands, SHAs, exit codes, PNG of the focus frame on Load Game, the walk report summary. |
| Files | fork `third_party/fallout-gamepad/CMakeLists.txt`; library `docs/plan/milestones/B1.md`; small fixes anywhere |
| Acceptance | <ul><li>Both batch-exit commands exit 0, three runs in a row each.</li><li>The walk reports show every main-menu node visited and every declared edge verified.</li><li>The fork builds ON and OFF.</li><li>Both repos are pushed.</li></ul> |

---

## Batch 2: stick-walk early → owner playtest

**Decision done (2026-12-19): the owner played the batch-2 build and accepted stick-walk; it ships as the default with its current values.** The contingent path walk is dropped (PW1 in batch 4), not kept as an option. Tuning the values stays the owner's call.

| ID | Model | Repo | Depends | Goal | Acceptance (mechanical) | ∥ |
|---|---|---|---|---|---|---|
| W01 | opus | fork | M01 | **Spike: walk primitives.** `MOVE_TO_TILE` via the native move-click path (walk/run, sneak rules), `STOP_MOVE` at the next hex, `query_tile.in_scroll_bounds`/`walkable`, `query_path` (pathfinder → tiles, length, AP), `screen_to_tile`. Write findings to `docs/plan/spikes/W01.md`. Add an engine accessor only if needed. | Harness script on a fixture save issues moves and stops; state JSON shows player tile changes and stop within ≤ 1 hex; path query matches the walked tiles | — |
| C01 | opus | lib + fork | M01 | World candidates: adapter `enum_objects` (hot-point search, on-screen, names, flags, handles), `query_object`, `query_target`, `set_object_highlight` (`FOCUS`, `FAINT`), `set_engine_cursor`, `query_tile.x/y` as the tile **centre** (`tileToScreenXY` + (16, 8)); library `candidates.cc`, `snapshot scene`; the hex lattice data file (§3.10) | Scene dump on Arroyo save lists the expected objects; stale handle after a map change → 0; a capture with the engine hex cursor placed at `query_tile(t).x/y` lines up with an `FGP_DRAW_HEX_OUTLINE` at the same tile (≤ 1 px) | with W01 |
| P01 | opus | lib | C01, L16 | **World focus (reworked for UX v3; the right-stick picker is gone):** `focus.cc` (one focus, source, chosen vs automatic, lapse, press guard, label), `ambient.cc`, `cycle.cc` (D-pad stepping, frozen order, combat groups, wrap, "3 / 7"), `select.cc` (**browse on hold LB** (since `18c903e` a bare RS push, `stick_browse`; LB unbound in browsing), UX v4 §4.3: one scope = on screen within `select.radius_hexes` (0 = all), directions with **nearest keeping the true angle** and farther ones spread beside it, pages on D-pad, hysteresis, smoothing, latch, cancel; RB ignored while held), wired to the `world.select` held mode (`select.browse`) from L05/L06; the `hold_with` script command; `tools/choose-audit` offline (§3.7, §6.7) | Unit suite over synthetic scenes, including both invariants and the stick-click runtime rule (R3 ignored while LB/LT hold the right stick (since v4.3 R3 cannot be bound in the world with the default roles, UX §2.2) or a wheel is open); a crowded-direction test where the nearest of a group wins the push straight at it; offline `choose-audit` gates (stepping 100%, pointing 100%, highlight = target, nothing drawn) pass on committed scene dumps | with W02 |
| W02 | opus | lib | W01, C01 | Stick-walk module (§3.8) + measurement hooks | FakeHost hex-grid tests (projection, clamp, detour, cadence, stop); live script walks a route with 0 bounds violations | with P01 |
| K01 | opus | lib | W01 | Camera (§3.9): follow dead box, LT look + Survey (LT + LS pans since `18c903e`; RS before) (`FGP_HL_FAINT` + labels), park/return ease, tap recentre, edge arrow | FakeHost tests; live: LT pan then a step returns the camera (state JSON `camera.state`) | with P01, W02 |
| A01 | sonnet | lib + fork | C01 | `world.interact`/`world.look`/`world.cancel` commands + `perform` for INTERACT/LOOK; hint bar minimal "A <verb>" (text via `rasterize_text`) | Live: walk to a door, A opens it (door state in host JSON) | after C01 |
| T01 | opus | lib | L03, L11 | Library screens infra + Controller settings (minimal) + **Tuning page** (§3.15); session report writer | Live `walk_graph` over the Tuning page passes; changing a value via the page shows in state JSON; report written at exit | ∥ |
| R02 | opus | lib | W02, P01, K01 | **Mechanical walk report** (`walk_route`, §6.6) + `choose_audit` live (including the 60 s no-unprompted-change gate) + route files for the 4 F2 + 2 Fo1in2 maps; scene dumps for the five drill scenes; fixture saves documented in `harness-scripts/saves.md` | Report produced for each map × 3 walk presets; crash/bounds/stuck = 0 (defects fixed); audit gates pass on every committed scene | — |
| R03 | sonnet | lib | P01, R02 | **Built; no further work (owner, 2026-12-19).** **Choose drill** (`drill choose <scene>`, §6.7): flashing-arrow target, `intercept_actions`, per-method and per-value-set records, back-to-back comparison. An owner tool | FakeHost: a scripted run of the drill records the expected per-method rows; A is intercepted (no `perform` in the log) | with H02 |
| H02 | sonnet | lib | R02, R03 | **Playtest guide** (`docs/plan/handover/playtest-guide.md`; was the stick-walk decision pack): <ul><li>how to launch the owner's play copies: `~/Games/fo-ce-play/play fallout2` or `play fallout1in2`, the play copies keep the owner's saves (refreshed by D1, 2026-12-24)</li><li>what works on the pad so far</li><li>how to open the Tuning page: Menu (Options), Y for Controller settings, then *Tuning...*</li><li>where the session report goes (`<user_dir>/reports/`)</li><li>how to run the choose drill (once R03 lands)</li><li>links to the walk and choose reports in `docs/plan/handover/reports/`</li></ul> | Doc exists with links to reports; **no verdicts** | — |

## Batch 3: screens (parallel authoring)

| ID | Model | Repo | Depends | Goal | Acceptance | ∥ |
|---|---|---|---|---|---|---|
| R01 | opus | lib | L11 | Runtime completion: adjusters (with value query), regions + per-region memory, computed neighbours + ring fallback, text_field (its OSK part was dropped with O01), list scroll edge cases | FakeHost scenarios per feature | — |
| G01 | sonnet | lib | L14 | Glyph SVG set (mono tintable + coloured, 5 families) + `build_glyphs.py` + atlas + embedding | Regeneration byte-identical in CI; every glyph referenced by bindings exists | ∥ |
| G02 | opus | lib | G01, L11 | Badges (anchors, always-on vs focus) + hint bar (placement rules, collapse/peek, verbosity, coach) + toasts. **The hint bar was removed by G02c (owner decision 2026-12-19)** | Pixel goldens; validator glyph/hint checks pass on all shipped graphs | — |
| O01 | — | — | — | **dropped (owner decision 2026-12-19)**: no on-screen keyboard (UX §4.23 dropped). Nothing was pushed | — | — |
| F01 | opus | lib | L11 | Fallback ladder (§3.6), all rungs + signature telemetry | FakeHost per rung; live on an ungraphed sfall dialog (if available) or test window | ∥ |
| S-xx | sonnet | lib | R01, D01 pattern | **One task per screen** (UX §4.2–4.22): charselect, editor (creation), editor (play) + perk, options, prefs, saveload + description, dbox, dialog, review, barter, loot/steal, inventory + verb menu, itempicker, skilldex, counter/timer, pipboy, automap, townmap, elevator, worldmap list, calledshot, death/movie/credits contexts; each: snapshot(s) both profiles, graph, script with `walk_graph` | `fgp-validate` coverage clean, both profiles; live `walk_graph` exits 0 in both games | **all parallel** |
| V01 | opus | lib + fork | per screen | Inventory verbs / host actions without hotkeys (UX A#13): equip to hand, load ammo, put in bag, unload, sneak toggle, rest list, reload-without-cycle | Live scripts per verb assert item location changes in host JSON | ∥ with S-xx |

## Batch 4: combat, targeting, world map, wheels

| ID | Model | Depends | Goal | Acceptance |
|---|---|---|---|---|
| M02 | opus | W01, K01, C01, L16, L17 | **Destination hex, stepping (reworked):** `hexgrid.cc` (lattice data, twelve directions, alternation, neighbour via `screen_to_tile`), `dest.cc` (step on engage, deflection-rate repeat, reach fence via `query_path` + AP, skip-over, bump, clear rules; ~~`dest.motion = glide` comparison mode~~ cut by the owner 2026-12-19), engine hex cursor via pointer placement (§3.10); measure the fence's per-step cost | FakeHost: direction mapping for both `dest.sectors` modes, alternation, fence refuses an unreachable hex and skips a 1-hex obstacle, B/LT/turn end clear; live combat script: three steps east, A walks, AP drop equals the native preview, the capture shows the engine's own hex cursor on the expected tile; fence query cost reported (no verdict) |
| X01 | opus | P01, M02 | Combat targeting: target groups (hostiles, others, objects) with last-target-first, stepping and browsing over them, hold A / hold RB action wheel on the focused target (never the destination hex), panel, RT attack, hold-RT aimed, hold-Y end turn/end combat, non-hostile confirm, Ground pseudo-candidate gated by `combat.tile_attack_legal` | Live combat script: step to a target, attack, aimed shot opens the body-part screen, end turn |
| U01 | opus | P01 | `targeting.use` (§3.13): legal sets, Self first, no marker, stepping and browsing only (RB `none`, A confirms), commands or one engine-mode click | Live: First Aid on self; lockpick a door; item on scenery |
| Q01 | opus | C01, G02 | **Wheels** (§3.14): one widget for the action wheel (hold A with LS, hold RB with RS; same slots) and the shortcuts wheel (hold Menu, either stick, stay-open); slot data `data/wheels/{object,shortcuts}.json`; icons via `fetch_icon`; latch, toggle mode, `wheel.action_stay_open`; `drill verb`. The overlay open/close and LS gate already exist in `bindings.cc` (`fede072`) | Unit: hold-A and hold-RB open the same slots; aimed release picks; centred release closes with nothing done; B close with no fall-through; dimmed slots; shortcuts wheel stays open when released unaimed and A then picks. Live: walking, then hold A → walking stops at the next hex, LS-steer to Talk, release → dialogue; after the wheel the character does not walk until LS returns to neutral; hold RB → RS → Look; hold Menu → Quick save toast |
| WM1 | opus | fork accessor, C01, L16 | **World-map steering (reworked, no marker):** hook 17 accessors (view, party, locations, set destination as a click does, stop travelling); `worldmap.cc` steering, stop on release, settle, D-pad place stepping with list sync, A travel/enter/stop, B; amend the `FGP_CMD_STOP_MOVE` header comment for the `WORLDMAP` phase | FakeHost tests; live: steer north 2 s then release → party stopped (position stable for 1 s); step to Klamath with D-pad → A → arrive → A enters; steering stuck states and off-map positions = 0 over a scripted route |
| PL1 | opus | M02 | **dropped (owner, 2026-12-19).** ~~Path line widget (T2 for combat), sharing the fence's path cache~~ | Pixel golden; live path tiles = walked tiles |
| PW1 | — | — | **Dropped (owner accepted stick-walk 2026-12-19).** The path walk, `world.pathwalk` and the `pathwalk.*` tunables are removed | — |
| WM2 | opus | WM1 | **dropped (owner, 2026-12-19).** ~~Contingent: map-square destination on the world map~~ | — |

## Batch 5: MVP gate

| ID | Model | Goal | Acceptance |
|---|---|---|---|
| Z01 | sonnet | **Replaces Z01, Z02, Z05 (dropped, owner 2026-12-19: MVP gate task scripts, gauntlet routes, gate runner).** Per-screen smoke scripts run in CI-like batch (the existing walk_graph scripts) + a short owner playthrough | Smoke batch passes; owner plays through |
| Z02 | — | **dropped (owner, 2026-12-19)** (folded into Z01) | — |
| Z03 | opus | **dropped (owner, 2026-12-19).** ~~Steam double-input: flap detector, notice, startup check (T2), duplicate-key drop (T2)~~ | FakeHost event-stream tests |
| Z04 | opus | **dropped (owner, 2026-12-19).** ~~Telemetry metrics (UX §8.1, including A#33: focus source (automatic, step, browse), steps per choice, browse use, wheel use (A/RB/Menu, picks vs cancels), re-choose rate) + session report integration~~ | Report contains every metric with active values |
| Z05 | — | **dropped (owner, 2026-12-19)** (folded into Z01) | — |

---

## Backlog (unscheduled)

| ID | Goal | Notes |
|---|---|---|
| BL-desc | Save description auto-fill (UX §4.19.3 convenience: "<map name>, <game date and time>", or the existing text when overwriting) | Not built. The way pad players get descriptions now that the OSK is dropped. Not an OSK task |

---

## Open questions needing the owner

None block batch 1. UX v4 §9: **A** (choosing and the action wheel) and **B** (shortcuts) are decided and in the data. **C** (what still names a place: now only the combat destination hex and the cell grid on unmapped mod screens) and **D** (world map without a marker) are **decided in batch 4**, before M02/WM1 start; architecture §9 says what each answer changes. Stick-walk is decided (accepted 2026-12-19, ships with current values); tuning the feel values is the owner's call, with the playtest guide (H02).
