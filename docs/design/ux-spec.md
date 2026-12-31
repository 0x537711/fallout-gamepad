# fallout-gamepad — UX specification

Status: design draft v4.3 (2026-12-21; changes are listed in the [revision history](#revision-history)). Owner: the architect (the UX role was folded into it). Companion to [`architecture.md`](architecture.md) (checked against its v5). A visual summary for review, written as a player manual, is in [`controls-manual.html`](controls-manual.html). Where the two differ, or this document needs something the architecture does not yet have, it is listed in [Appendix A](#appendix-a-alignment-with-architecture).

Scope: Fallout 2 and Fallout 1 (through Fallout 1in2 / Et Tu) on the fallout2-ce engine. Primary targets are a Linux desktop with an Xbox-style pad, and the Steam Deck.

Clean-room note: this spec was written from the behavioural research notes in `research/`, public descriptions of Baldur's Gate 3's controller scheme, and knowledge of how the original games play. No engine or fork source was read. Element inventories in §4 describe the 640×480 reference layout from play; the snapshot dumps described in `architecture.md` §3.5.6 are the ground truth, and the coverage validator catches anything this document missed.

---

## 0. Decisions at a glance

| Topic | Decision |
|---|---|
| Reference model | **Baldur's Gate 3's controller scheme**, adapted. §1.2 says where we follow it and where we deviate. |
| No cursor | **Nothing in this design is a pointer, and nothing may grow into one.** No virtual mouse, no free marker that selects things. Things are selected by stepping through them or by pointing the right stick at them, and the selection shows only as the normal highlight in the world (§4.3). §5.4 audits what is left that names a place rather than a thing. |
| Exploration | **Direct control.** The left stick walks the character. The best interactable ahead is focused automatically; tap A does its default action; hold A (or hold RB) opens the action wheel. |
| Choosing a thing | **D-pad ←/→** step to the previous / next thing. **Push the right stick** (browse, no button): the thing lying that way on screen from the character lights up (the nearest when several lie the same way), and letting the stick centre keeps it. Nothing else is drawn. |
| Right stick | **Browses things in the world** by a bare push (owner, 2026-12-21); while RB is held it steers the action wheel instead. In menus it scrolls. |
| Who judges feel | **The owner, by playing.** Agents verify only mechanical properties and hand over measurements and tunable settings (§8.2). |
| Combat | D-pad ←/→ and browsing (the right stick) choose the target; hold A or RB opens the action wheel on it, as in exploration. RT attacks it when it is a living critter (on anything else RT does nothing); hold RT is an aimed shot. The left stick chooses a destination hex among the hexes the character can reach, and A walks there. Hold Y ends the turn. |
| Menus | **Declared focus graphs on every screen.** Every element has four defined neighbours. Geometric nearest-button navigation exists only for unmapped and mod screens. LB/RB switch tabs and regions there. |
| Camera | Follows the character by itself. **Hold LT** turns the **left** stick into the camera (the character stands still meanwhile); tap LT recentres. |
| Wheels | Two real wheel menus: the **action wheel** (the original action menu's verbs for the focused thing; **hold A** and steer with the left stick, or **hold RB** and steer with the right stick; release picks) and the **shortcuts wheel** (hold Menu: screens, rest, quick save/load). |
| Back | **B backs out exactly one level**, everywhere. It never closes two things and never discards work without asking. |
| Glyphs | Glyph badges **next to the focused control** and on every button with its own shortcut; in the world, "[A] <verb>" beside the focused thing's name. No list of bindings anywhere (owner decision 2026-12-19, §6.2). |
| Chords and stick clicks | **No chords** in normal play; held modes change one stick's job and no button's; one recovery chord exists (§2.2). **L3 and R3 are unbound**, and a stick's click is never used while that stick is steering something (§2.2). |
| Deck extras | Back buttons and trackpads are optional. Nothing requires them. |

---

## 1. Interaction model

### 1.1 The model in one page

The left stick always moves the player's **subject**, and the subject is always visible. Things are never chosen by moving a marker onto them.

| Situation | Left stick | How a thing is chosen | Confirm |
|---|---|---|---|
| Exploration (stick-walk, the default) | Walks the character (steers the action wheel while A is held; pans the camera while LT is held) | Automatic focus on the thing ahead; D-pad ←/→; push the right stick | A |
| Combat, player's turn | Moves the destination hex (reachable hexes only) | D-pad ←/→; push the right stick | A = walk, RT = attack |
| "Use item/skill on…" and attack targeting | Nothing | D-pad ←/→ among the legal targets, "Self" first; push the right stick | A (RT also attacks) |
| World map | Steers the party directly | D-pad ←/→ and the location list choose a known place | A = travel / enter |
| Any menu or screen | Moves the focus frame | Focus graph | A |

**The right stick chooses things in the world** (owner, 2026-12-21; it was idle unless LB was held before). A bare push highlights the thing lying that way and letting it centre keeps it (§4.3). While RB is held it steers the action wheel instead, and while the shortcuts wheel is open it can steer that. In menus it scrolls the focused list or text.

The camera needs no stick of its own, because it follows the subject. To look around, **hold LT**: the left stick pans instead of walking.

Five rules hold everywhere:

1. **The A badge names what A will do** before the player presses it: "[A] Open" beside the focused door's name, "[A] Walk 3 AP" at the destination, A on the focused button.
2. **Selection never spends anything.** Moving focus, stepping through targets and choosing a destination cost no AP, no ammo and no skill use.
3. **Nothing fires on proximity or on release alone.** An action needs a press, or a deliberate release on a highlighted wheel wedge. Releasing LB only changes which thing is focused; releasing A or RB with the stick centred closes the wheel and does nothing.
4. **Harmful or irreversible actions need a second step**: attacking a non-hostile, using a drug, dropping an item, quick-loading, ending the turn (a hold), skipping a movie (two presses).
5. **No cursor.** Nothing glides freely over the screen to choose things. Where a place rather than a thing must be named (a hex to walk to), the choice snaps to hexes, is limited to where the character can go, and never selects objects (§5.4).

### 1.2 Baldur's Gate 3 as the reference

What BG3 does on a controller (default Xbox layout, from published control tables):

| BG3 input | BG3 function |
|---|---|
| Left stick / click | Move character / toggle selection cursor |
| Right stick / hold click | Move camera / show world information (highlight) |
| A / hold A | Interact / active search (lists everything nearby in a navigable menu) |
| X | Context menu for the highlighted object or item |
| B | Cancel, exit |
| Y | End turn |
| LB, RB | Character action radials (previous / next) |
| RT | Shortcut menu radial (map, journal, character sheet, rest…) |
| LT | Manage party |
| D-pad left / right | Previous / next target |
| D-pad up, down | Jump; examine (hold: hide) |
| View, Menu | Map; game menu |

Sources: the Shacknews and Prima Games control tables and Larian's PlayStation Blog article on the DualSense scheme. Bindings changed between patches and other published tables differ in places, so the ideas matter more than the exact buttons.

Two things are not in those tables and are stated here from play experience, so treat them as unverified: in combat BG3 still moves the character directly with the stick, spending movement as it goes; and its inventory is a focus grid where the tooltip follows focus and X opens a per-item context menu.

**Where we follow BG3**

| BG3 idea | Here |
|---|---|
| Direct character control in exploration | Left stick walks (§1.3). |
| "Interact with the highlighted thing" on A | Same. One focused object, always outlined and labelled. |
| Holding a button shows world information | **Hold LT** is look-around: every interactable on screen is outlined and named (Survey) while the left stick pans. |
| Target stepping on D-pad left / right | **Same buttons.** D-pad ←/→ step to the previous / next thing in exploration and the previous / next hostile in combat. Free aim is never required. |
| A shortcut wheel for screens and resting | Hold Menu (§2.5). |
| Context menu on X in inventory screens | X opens the item's verb menu in inventory, loot and barter. |
| Y ends the turn | Y, as a hold. |
| Menu = game menu | Menu = Options. (View is Inventory here; the map is on the shortcuts wheel.) |
| Out-of-combat turn-based toggle | Hold Y in exploration enters Fallout's combat mode. This is also the way to move hex by hex with AP outside a fight. |
| UI drawn for the pad: glyphs where they matter | A badge on the focused control, always-on badges on buttons with their own shortcut, "[A] <verb>" in the world (§6). |
| Full focus navigation in every menu | Declared focus graphs (§3, §4). |

**Where we deviate, and why**

| BG3 | Here | Why |
|---|---|---|
| Direct stick movement in combat | Destination hex, then A | Fallout charges AP per hex and there is no undo. Walking by stick would spend AP by accident. The destination is limited to hexes the character can reach and shows the cost first. |
| Context menu on X in the world; hold A is active search | **Hold A (or hold RB) is the action wheel**; X is Reload | Hold-click is the original game's own gesture for the action menu, so veterans already know it; RB is the same wheel for a free right thumb. Fallout's verb set is small and fixed (at most seven), which suits a wheel better than BG3's long context lists. X follows the 3D Fallouts. |
| Active search list on hold A | D-pad stepping, browsing with the right stick, and Survey (hold LT); a Nearby list only as a tier 3 extra | Fallout screens hold far fewer interactables than a BG3 scene. Stepping or pointing at the thing is faster than reading a list, and it keeps the eyes on the world. |
| Many customisable action radials on LB/RB | No customisable wheels. RT uses the active hand; D-pad ↑/↓ swap hands and fire modes; Skilldex is its own screen. **LB browses things; RB opens the action wheel** | Fallout has two hand slots and eight skills, not dozens of spells. Fixed buttons are faster and need no setup. The bumpers sit under the index fingers, so they can be held while the right thumb points. |
| Shortcut radial on RT, party on LT | Shortcuts wheel on **hold Menu**; RT is attack / use active item; LT is the camera hold | There is no party-management layer to bind. The right trigger as the weapon trigger matches every later Fallout. LT is the owner's choice for the camera switch. |
| Left-stick click toggles a free selection cursor that also works on UI | No cursor and no toggle | Owner decisions: no virtual cursor or anything that behaves like one, and no stick clicks. Stepping and the held selections do the cursor's job. |
| End turn on a Y press | **Hold** Y (400 ms) | An accidental end turn in Fallout can kill the character. The hold shows a progress ring. |
| Right stick is a free camera (rotate, zoom) | Right stick is idle unless a button is held; the camera follows by itself and is panned with hold LT | The engine's camera is fixed and can only pan, and panning is occasional. |

### 1.3 Movement in exploration: decision

**Decision (owner, 2026-12-19): stick-walk is accepted and ships as the default with its current values.** The owner played the batch-2 build; the verdict on stick-walk is done. There is no second movement mode beside it, and no fallback is specified or kept. The values stay tunable (§8.2) and tuning them remains the owner's call.

Why walk is the default:

- **Traversal is most of exploration.** With a destination to place, crossing a map is a loop of aim, confirm and wait, repeated every few seconds. With walk it is one held direction, and the camera follows.
- **Automatic focus needs a heading.** Walking up to a door should focus that door. The walk direction tells us what the player is heading for; a placed destination gives no such hint. (Picking by nearness alone is what made Disco Elysium's pad controls unreliable; §4.3 has the full defence.)
- **It is the reference model.** BG3, and the other well-received CRPG pad schemes, use direct control in exploration and a cursor in combat. Players accept the stick changing role when a fight starts.

Why it carries risk: Fallout moves by pathfinding to a destination hex. Walk has to be built on top of that, and one fork that tried found it could walk off the visible map. The harness's mechanical walk report (§8.2) checks that ours stays on the map.

The one thing walk cannot do is stop on one exact hex; it stops within a hex of where the player wanted. For that, hold Y enters combat mode, where a destination hex is chosen and walked to exactly.

**How stick-walk must behave** (behaviour contract; implementation is the architecture's): Every number in it (look-ahead, angle change, cadence, run threshold, dead box) is a `walk.*` or `camera.*` tunable and a starting value; the owner sets the final ones by playing.

| Aspect | Rule |
|---|---|
| Direction | The stick angle is used as is, in screen space. Each update projects a destination about **4 hexes** ahead along that angle and asks the engine to path there. The pathfinder turns the angle into hex steps, so there is no six-direction feel at the stick. |
| Never off the map | The projected destination must be **walkable and inside the area the camera can scroll to**, the same set a mouse could ever click. If it is not, shorten the projection hex by hex; if nothing is valid, stop. This is the fix for "walks off the visible map": the character can always be brought into view. |
| No detours | Reject a path longer than 1.5× the straight-line distance plus 2 hexes. Pushing into a wall must not send the character round the building. Try the two neighbouring hex directions within 60° of the stick for a wall-slide; otherwise stop. |
| Re-issue cadence | Do not re-issue every frame. Issue a new destination when no move is running, when the stick angle has changed by more than 20°, when two or fewer hexes of the current path remain, or when walk/run changes. Minimum 120 ms between issues. |
| Release | Letting go stops the character at the **next hex**. Overshoot is measured in hexes and reported (step 1 below). |
| Walk and run | Deflection below 0.75 walks; at or above 0.75 runs (release at 0.65). Sneaking never runs unless the game allows it. Overloaded, the game walks you and says "You are overloaded." once per push, as once per mouse run click (F2). Option: *Always run*, or the game's Running preference (`walk.run_source` = `game_pref`: with Preferences → Running on, the run band moves down to `walk.pref_run_on`/`walk.pref_run_off` (0.35 / 0.25), so a light push still walks and a fuller push runs, the mouse's Shift-click-walks inverted onto deflection; with it off, as `deflection`; default `deflection`). |
| Camera | The camera follows the player inside a central dead box (about 100×75 px at 640×480). Native scroll limits are respected. Hold LT suspends following (§4.3, camera rules). |
| Exit grids | Walking onto an exit grid leaves the map, as a click would. Exit grids are also focusable ("A Leave to Wasteland"). No exit-grid guard (owner decision, 2026-12-19): walking into an exit leaves, as with the mouse. The session report counts map changes during stick-walk, so it can be revisited if accidental exits happen in play. |
| Interrupts | Any screen, dialogue or combat start stops walking. The sticks must return to neutral before they count in the new context (both sticks: a right stick held through a screen never starts a browse). Held triggers count again only once released. |
| Combat | Never. The stick chooses a destination hex. |

**Who decided whether stick-walk ships (done: accepted 2026-12-19).** The owner, after playing it on a real pad. Agents do not judge how it feels and do not issue a verdict; they build it, check the mechanical properties below through the harness, and hand the numbers over.

*Step 1: mechanical report (agents, through the harness).* Scripted stick input on four maps (Arroyo village, Klamath, Den east side, Vault City courtyard) plus two Fallout 1in2 maps. Every item is objective and is reported as data.

| Property | How it is measured | Reported as |
|---|---|---|
| No crash | Scripted routes run to completion | Pass / fail per route; any crash blocks the hand-over |
| Never leaves the map | Character position against the area the camera can scroll to, every frame | Count of violations (must be 0 to hand over) |
| Path requests succeed | Share of issued destinations the engine accepted; reasons for the rest | Percentage per route, with a breakdown |
| No stuck states | Stick deflected for more than 1 s with a walkable hex ahead and no movement; walk state not cleared after release | Count and locations |
| Release overshoot | Hexes travelled after the stick returns to neutral, 20 trials per map | Distribution (min, median, max) |
| Input-to-movement latency | Time from a heading change to the first frame of the new direction | Median and worst, in ms |
| Animation restarts | Walk-animation restarts per 20 hexes on a steady heading | Count |
| Frame-time hitches | Frames longer than twice the median while walking | Count, worst frame, where |
| Unintended exits | Scripted routes that pass within 2 hexes of an exit grid | Count of map changes |

A crash, a map-bounds violation or a stuck state is a defect to fix before the owner's session. Everything else is context for the owner, with no pass mark attached.

*Step 2: owner playtest (the decision).*

| | |
|---|---|
| Build | The engine fork with the library, stick-walk enabled, run normally on the owner's machine with a real pad; Fallout 2 and Fallout 1in2 |
| Settings | The tunables file with every `walk.*`, `camera.*`, `select.*`, `cycle.*`, `focus.*` and `ambient.*` value, reloaded when the file changes, and the same values on a *Tuning* page in Controller settings so they can be changed mid-game. Two or three named presets for the walk values (for example short, medium and long look-ahead) to compare |
| Data in hand | The mechanical report above, and the overshoot and latency numbers for each preset |
| Things to try | 1. Straight lines in all eight screen directions, walking and running. 2. Through a doorway and round a corner without stopping. 3. Stop next to a chosen object. 4. A circle round an NPC. 5. Along a wall and into a wall. 6. A crowded interior. 7. Up to a map edge and an exit grid. 8. Choosing things while walking: the automatic focus; D-pad ←/→ for the previous / next thing; push the right stick, with only the in-world highlight showing; then hold A (left stick) or hold RB (right stick) for the action wheel. 9. Quick reversals. 10. The same in Fallout 1in2 (Shady Sands) |
| Outcome | **Done (2026-12-19): accepted, ship as default with current values.** Later tuning of the values is still the owner's |

**Hex steps.** Wherever a hex is chosen (the combat destination), the choice moves from hex to hex in the direction pushed; nothing glides between hexes and nothing warps on release (§4.4). v2 used a gliding marker here; v3 steps, as part of keeping every remaining marker from behaving like a pointer.

### 1.4 What we explicitly reject

| Rejected | Reason |
|---|---|
| Mouse-cursor emulation as a control mode (stick moves a pointer, a button clicks) | Owner decision. It makes every screen a pixel hunt and hides missing focus work. Most existing ports rely on it, and the research notes show the result: no menu navigation and no hints. |
| Anything that drifts back towards a cursor: a free marker that selects whatever it is put on; a right stick that picks things in the world on a bare push (v2's picker); two pointing modes with different scopes (v3's near/screen selections); a free destination marker on the world map | Owner decision (v3): "this scheme is creeping back into a cursor design". Things are stepped through or pointed at while a button is held; places snap to hexes. |
| D-pad "jump to nearest button" as the main menu model | It leaves dead corners and unpredictable jumps. Kept only for unmapped screens (§3.9). |
| Stick movement in combat | AP cost with no undo. |
| Hex-centre warp on release; a marker toggle on a stick click; any use of a stick's click while that stick steers | The first felt glued; stick clicks are clumsy, and clicking a stick that is being pushed moves it. |
| Shift layers and chords that give buttons a second meaning (LT as shift, LT+RT+A aimed shots, LT+LB loot assist, chords on B) | ATOM RPG's console port was disliked for exactly this. Every action here is a press, a tap/hold pair or a wheel slot. The LT camera hold changes one stick's role and no button's. |
| Rear paddles for required actions | Plain pads would lose them. |
| "A is Enter in menus but a click in the world, and RT is the real click" | Splits the meaning of confirm. A is confirm everywhere. |
| Combat start on a trigger; quick save/load on one unguarded press | Accidents that cost a fight or an hour. |
| Proximity-only selection; proximity auto-interaction; release-fires-default on a wheel | Disco Elysium's nearest-object selection was unreliable; here every thing can be reached by an explicit step or direction (§4.3). BG:EE shipped "releasing a highlight fires a move"; a wheel released at centre cancels. |
| B closing several levels ("close all") | BG:EE's "B exits the whole store". |
| Drag-and-drop emulation in inventory screens | Verbs replace it completely (§4.10). |
| A third wheel (weapon modes, Skilldex); a drawn wheel or ring for choosing things in the world | Two wheels is the budget (the action wheel on A and on RB is one wheel). Choosing a thing shows only the world highlight (owner decision). |
| Rewriting native screens in a new style; bundled third-party art; inventory filter tabs | We keep things where they were. Glyph art is our own. |
| Any button skips movies | A stray press skips the ending. |
| Auto-repeating skill use | One attempt per press. |

---

## 2. Default bindings

### 2.1 Naming

Xbox names are used throughout. Bindings are **positional**: "A" means the bottom face button on every pad.

| Xbox | PlayStation | Steam Deck | Nintendo layout |
|---|---|---|---|
| A (bottom) | Cross | A | B |
| B (right) | Circle | B | A |
| X (left) | Square | X | Y |
| Y (top) | Triangle | Y | X |
| LB / RB | L1 / R1 | L1 / R1 | L / R |
| LT / RT | L2 / R2 | L2 / R2 | ZL / ZR |
| L3 / R3 (stick clicks) | L3 / R3 | L3 / R3 | stick clicks |
| View | Create (touchpad click also works) | View | − |
| Menu | Options | Menu | + |
| LS / RS | left / right stick | left / right stick | left / right stick |
| — | — | L4 L5 R4 R5, trackpads: unbound by default (§6.6) | — |

On Nintendo-layout pads confirm stays on the bottom button and glyphs show that button's printed letter. A setting swaps confirm and cancel for players who want label-based behaviour.

### 2.2 Gestures and timings

| Gesture | Rule | Default |
|---|---|---|
| Press | Fires on button down. Used wherever the button has no hold meaning. | — |
| Tap | Fires on release if held less than the hold threshold. | < 300 ms |
| Hold | Fires once when the threshold is reached, while still held. | 300 ms |
| Hold-to-confirm | A progress ring fills beside the glyph; the action fires when it completes. Releasing early cancels and does nothing. | End turn 400 ms; end combat 400 ms; enter combat 600 ms |
| Action wheel (hold A, hold RB) | Opens at the hold threshold (A: `hold.action_wheel_ms`; a shorter press is tap A, the default action. RB: tap RB does nothing). Hold A: the **left** stick steers and the character stops walking. Hold RB: the **right** stick steers. Releasing the button over a highlighted wedge picks it; releasing with the stick centred closes the wheel and does nothing (§2.4) | Hold 300 ms; wedge deadzone 0.5; highlight latches 120 ms after the stick drops below it, so letting go of stick and button together still picks |
| Shortcuts wheel (hold Menu) | Opens at the hold threshold. Steered with either stick. Releasing Menu over a highlighted wedge picks it. Released with nothing highlighted, it stays open so the right thumb can move from Menu to the right stick; then A picks and B closes (§2.5) | As above |
| Browse (right stick) | A push past `select.engage` starts it; the right stick chooses a thing by direction; letting the stick centre keeps the highlighted thing (or the one within `select.latch_ms`); B while pointing changes nothing (§4.3). One browse per push. Held LB (exploration) only filters the D-pad steps to lootables (§4.3); browsing ignores it. | §4.3 config |
| RT hold | Longer than face buttons, because triggers are naturally pulled and held. | 450 ms |
| LT hold / tap | Held: camera mode, from the moment the trigger engages; the left stick pans, and after the release it walks again only once it has been centred. Released within the tap time without panning: recentre. | Tap < 300 ms |

| Navigation repeat | Focus moves repeat while held. Activations never repeat. | 350 ms delay, then 120 ms, then 60 ms after 1 s |
| Adjuster repeat | Value changes repeat faster. | 350 ms delay, then 80 ms |
| Trigger thresholds | Engage and release differ, so a resting finger does not flicker. | On at 0.35, off at 0.20 |
| Entry suppression | A button already held when a context, screen or dialog opens or closes does nothing until released. | Always |
| Dialogue guard | After a new set of replies appears, A is ignored briefly so a double tap cannot answer the next node. | 350 ms |
| Movie skip | First B or Menu press shows "press again to skip"; the second press within the window skips. | 3 s window |

Every number in this table is a starting value. The owner sets the final ones by playing (§8.2). All thresholds scale with one *Hold time* setting (0.5× to 2×). §7 lists the toggle alternatives.

**Held modes.** One by default: **LT**, which changes only what the left stick does (it pans the camera instead of walking). It gives no button a second meaning. Browsing needs no held mode since v4.3: the bare right stick browses. Hold RB is not a held mode but the action wheel; while RB (or Menu's shortcuts wheel) is held, a push of the right stick steers the wheel and does not browse, and a browse already under way is dropped with nothing chosen. (A layer may still bind `select.browse` as a held mode on a button; the code for it is kept.)

**Stick clicks.** L3 and R3 are unbound. The rule behind it, which also binds remapping and every screen: **a stick's click is never used while that same stick is steering something**, because pressing a stick that is being pushed moves it. The left stick always steers something (the character, a destination, the focus), so L3 can never be bound. While hold A has the action wheel open the left stick steers the wheel, so L3 stays unbound there too. Since the right stick browses in the world (v4.3), R3 cannot be bound there either with the default stick roles; a layer that sets the world's right stick to `off` may bind it, and it is then ignored while a held mode, RB or a wheel has the stick. Audit: §5.4.

**Chords.** None in play. One recovery chord: **hold View + Menu for 1 s** releases every synthetic input, resets focus to the current screen's entry node and shows the active context in a toast. While both are down, neither button's own tap or hold fires. It exists so a bug can never trap a player; it is listed in the help screen and never needed otherwise.

### 2.3 World bindings (exploration and combat)

Exploration and combat share one table on purpose: combat can start at any moment, so no button may change to something costly when it does.

| Input | Gesture | Action id | Exploration | Combat, player's turn |
|---|---|---|---|---|
| LS | analog | `world.move` / `dest.move` | Walk/run. While hold A has the action wheel open: steers the wheel; while LT is held: pans the camera. The character does not walk in either case | Move the destination hex among the hexes the character can reach (§4.4); steers the wheel while hold A has it open; pans while LT is held |
| RS | analog | stick role `select` | **Browse:** choose a thing by direction from the character, over everything on screen (the reach is a tunable). The thing lying that way on screen lights up (the nearest when several lie the same way); let the stick centre to keep it; B while pointing changes nothing (§4.3) | Same, over every target |
| LB + D-pad ← / → | held mode | `target.loot` → `target.prev_loot` / `target.next_loot` | **Loot only** (T3.3, owner question): while LB is held the D-pad steps only through the lootables (containers and corpses with loot, locked containers whatever they hold, ground items) in their own stable order; the "n / m" label counts lootables only; with none, a bump and "Nothing to loot" (§4.3). The sticks keep their jobs | Nothing (LB is bound in `world.walk` only) |
| RB + RS | hold, wheel | `radial.open:object` | **Action wheel** for the focused thing, steered with the right stick; releasing RB picks the highlighted verb, releasing with the stick centred does nothing (§2.4). With no focus: the wheel for yourself | Same |
| RB | tap | — | Nothing (see the note below) | Nothing |
| LT + LS | held mode | `camera.look` | Look around: LS pans the camera, every interactable is outlined and named. The character does not walk while LT is held; RS still browses | Same (the destination hex does not move while LT is held) |
| LT | tap | `camera.center` | Centre the camera on the player now | Centre the camera on the player and clear the destination |
| D-pad ← / → | press, repeats | `target.prev` / `target.next` | Previous / next thing, in a stable order starting from the current focus (§4.3). While the right stick points: previous / next group of things (only with `select.max_slots` set) | Previous / next hostile, nearest first; after the last hostile, everything else that can be targeted |
| A | tap | `world.interact` | Default action on the focus: talk, use, open, pick up, search, leave | With a destination shown: walk there (AP cost on the destination tag). Otherwise the default action on the focused thing; nothing on a hostile |
| A | hold | `radial.open:object` | Action wheel for the focus, steered with the **left** stick; walking stops; releasing A picks, releasing with the stick centred does nothing (§2.4). With no focus: the wheel for **yourself** | Same, on the focused target (never on the destination hex) |
| B | press | `world.cancel` | Stop walking; drop a chosen focus (automatic focus resumes) | Clear the destination; if none, clear the target; stop a move in progress |
| X | press | `host:reload` | Reload the active weapon | Same (native AP cost) |
| Y | tap | `world.look` | Examine the focus (text goes to the message window) | Examine the target |
| Y | hold-to-confirm | `host:combat_button` | Enter combat mode (600 ms) | End turn (400 ms). When the engine reports no hostiles remain, the label reads **End combat** and the hold does that |
| RT | tap | `attack.fire` | Never an attack (owner, 2026-12-21). The native item button: a tool or drug is used as the button does (any "use on" that follows is targeted with §4.5); a weapon or unarmed enters combat without attacking, as the button does | Attack the focused target with the current mode when it is a living critter; on a door, container, scenery, item or corpse: nothing. With no target, the first press only selects the nearest hostile |
| RT | hold | `attack.aimed` | Nothing | Aimed shot at the target (a living critter only): opens the body-part screen (§4.6) |
| D-pad ↑ | press | `host:swap_hands` | Swap active hand; a toast names the new item | Same |
| D-pad ↓ | tap | `host:attack_mode` | Next attack mode; a toast names it ("BURST") | Same |
| D-pad ↓ | hold | `host:sneak` | Toggle Sneak | Toggle Sneak |
| L3, R3 | — | unbound | Nothing (§2.2) | Nothing |
| View | tap | `host:inventory` | Inventory | Inventory (native AP cost) |
| View | hold | `log.focus` (tier 2) | Message-log mode: D-pad/RS scroll the message window; B leaves | Same |
| Menu | tap | `host:options` | Options menu | Options menu |
| Menu | hold | `radial.open:shortcuts` | Shortcuts wheel (§2.5) | Same; entries that are illegal in combat are dimmed |

Notes:

- **What changed for the D-pad and View in v3.** D-pad ←/→ now step through things, so swap hands and attack mode moved to D-pad ↑/↓. Inventory, the most used screen, moved to View; Skilldex and the Automap are on the shortcuts wheel (Skilldex is also the action wheel's "Use skill on…"). These homes were decided by the owner (§9, B).
- **Bumpers in the world and in menus.** In the world hold LB is loot-only stepping in exploration (T3.3; nothing in combat) and RB holds the action wheel; neither has a tap meaning. On screens they keep the universal menu meaning, previous / next tab or region (§2.6). The two never meet, because a screen always replaces the world context while it is open.
- **Tap RB does nothing.** It could have repeated tap A's default action, but then every hold of RB let go a little too early would act on the focus, which is exactly the accident the wheel exists to avoid. Tap A already does the default action.
- **Not the player's turn** (`combat.wait`): only the camera (hold LT, tap LT), choosing a thing (D-pad ←/→, the right stick), Y tap (look) and Menu respond. The action wheel does not open (nothing could be done with it). A toast says "Enemy turn".
  - *As built (F1):* the library ticks during enemy turns, but the game reads no input then except the mouse's edge scroll, so only the LT look pans the view. Tap LT, Y and Menu do nothing: their command is dropped and the toast "Enemy turn" shows. Hold Menu still opens the shortcuts wheel, and a pick from it is dropped. The focus is hidden off the world chain, so D-pad and right-stick choosing show nothing. Whether to unbind these or build choosing for enemy turns is an owner question (F1 ticket §7).
- **Attack mode toast.** A mode change is silent in the original. Here it always shows a toast beside the item button, because firing a burst by mistake is costly.
- **Sneak on hold D-pad ↓** mirrors BG3's hold-to-hide and keeps it off the stick click.
- **Attacking a non-hostile** always asks "Attack <name>? They are not hostile." with focus on No. A setting turns the prompt off.
- **Out of reach with a melee weapon.** RT gives the native refusal message ("Target out of range."). Built (T3.2): the target panel reads "Reach 3 + attack 3 = 6 AP" (reach from the engine's own path, after free move), with "1 AP short" when the attack would not fit; the action wheel's Approach wedge walks up to the target. Nothing attacks automatically: the earlier tier-2 idea "RT does both, or says how much AP is missing" is an **owner question** (T3.2 §7 Q2, Q3), not built.

### 2.4 Action wheel (hold A or hold RB)

This is a real wheel menu, drawn on screen: the original game's action menu (the column of icons that appears on a held click) laid out as a ring. Slots are fixed so each verb is always in the same direction. Verbs the object does not offer are dimmed, not removed.

| Direction | Verb | Original icon |
|---|---|---|
| Up | Default action (Use / Talk / Pick up / Open) | hand, head |
| Right | Use item on… (opens the item picker, §4.11) | bag |
| Down | Use skill on… (opens Skilldex, §4.12) | Skilldex |
| Left | Look | binoculars |
| Up-right | Push (Fallout 2 critters) | push |
| Up-left | Rotate | rotate |
| Down-right | Approach: walk next to it, or as far towards it as AP allows (combat, living critters not adjacent; built in T3.2; §4.4) | — |
| Down-left | Free, for engine or mod verbs supplied by the adapter | — |

- The wheel is drawn on the focused object, with its name in the centre and the engine's own action icons in the wedges (fetched from the player's game data at run time; no art is shipped).
- With no focus, the wheel targets the player: Rotate, Look, Use item on self, Use skill on self.

**Two ways to open the same wheel** (owner decision). The wheel, its slots and its labels are identical either way, so both build the same muscle memory.

| Way | Gesture | Why it exists |
|---|---|---|
| **Hold A** | Hold A past `hold.action_wheel_ms` (300 ms; a shorter press is tap A, the default action). The **left stick** steers, because A is under the right thumb. Let go of A over a wedge to pick it | The original game's own gesture (hold-click for the action menu), on the button that already does the default action |
| **Hold RB** | Hold RB; the **right stick** steers. Let go of RB over a wedge to pick it. Tap RB does nothing (§2.3 note) | A finger button leaves the right thumb free, so the natural stick steers it and there is no thumb conflict |

| Rule | Behaviour |
|---|---|
| Pick | Releasing the button that opened the wheel picks the highlighted wedge. The highlight latches for 120 ms after the stick drops, so letting go of stick and button together still picks |
| Cancel | Releasing with the stick centred closes the wheel and does nothing. B also closes it at any time. A closed wheel never falls through to a world action |
| Walking (hold A) | While hold A has the wheel, the left stick steers the wheel and **does not walk**. If the character was walking when the hold threshold is reached, it stops at the next hex, as when the stick is let go. After the wheel closes, the left stick counts again only once it has returned to neutral, so a stick still pushed towards a wedge never starts a walk |
| Walking (hold RB) | The left stick does not walk while the wheel is open either; the same neutral rule applies after it closes, to both sticks: a right stick still pointing at the picked wedge starts no browse until it has centred |
| Combat | The same on the player's turn: hold A or RB opens the wheel on the focused target (never on the destination hex; tap A with a destination shown still walks there). Not during someone else's turn |
| Targeting (`targeting.*`) | No wheel: A confirms the target there |
| Toggle option | *Wheel: hold \| toggle*. In toggle mode a hold only opens the wheel; it stays open, and A picks and B closes |

The alternatives were weighed like this:

| Trigger | Verdict |
|---|---|
| **Hold A (left stick) and hold RB (right stick)**, one wheel | **Chosen** (owner). Veterans get the original gesture; the bumper route has no thumb conflict |
| Hold A only, either stick, stay open on release (v3) | Replaced: the two-step "let go, move the thumb, press A" was the price of the thumb conflict |
| Hold A, right stick only | Not possible: one thumb cannot hold A and push the right stick |
| X or Y | Same thumb conflict as A, and it would move Reload or Look |
| A fixed button per verb | Seven verbs do not fit, and Look (Y) is already the one verb with its own button |

### 2.5 Shortcuts wheel (hold Menu)

**Status: decided** (owner, 2026-12-19): the shortcuts wheel on hold Menu with all eight entries, View = Inventory, D-pad ↑ swap hands, D-pad ↓ attack mode (hold: Sneak). The options weighed are kept below for the record.

| Direction | Entry | Notes |
|---|---|---|
| Up | Inventory | Same as View |
| Up-right | Skilldex | |
| Right | Pip-Boy | Opens on the last section |
| Down-right | Automap | |
| Down | Rest | Opens the Pip-Boy alarm clock list directly |
| Down-left | Quick load | Always asks "Load quick save? Unsaved progress is lost." with focus on No |
| Left | Quick save | Immediate; toast "Quick saved". The first use opens the native slot picker |
| Up-left | Character | Shows a "LEVEL UP" badge when points are waiting |

It is the same wheel widget as the action wheel, drawn around the player. Menu sits under the right thumb, so it is steered like the old hold-A wheel: keep Menu held and steer with the **left** stick, then let go over a wedge; or let go with nothing highlighted, and the wheel **stays open** for either stick, then A picks and B closes. Tap Menu stays Options. Walking stops while it is open.

**The options for the shortcuts' home**

| Option | For | Against |
|---|---|---|
| **Hold Menu = wheel with all eight; View = Inventory** (**chosen**) | One idea on one button: tap for the game menu, hold for the quick menu. Uses no button that has another job in the world. A slip either way is harmless. The most used screen still has its own button | Automap and Skilldex are two motions away (hold, flick) |
| D-pad ↑ / ↓ as direct buttons (Inventory, Skilldex), the rest on a wheel or through the Pip-Boy | Fastest for two screens | Swap hands and attack mode then have no home; both are needed mid-fight and must be one press |
| View as the wheel (tap or hold), Menu only Options | Left thumb holds View, so the right stick can steer in one motion | The left thumb leaves the stick; no direct Inventory button unless View's tap is spent on it, which makes tap/hold on View carry both |
| No wheel: a Pip-Boy-style list screen on one button | No wheel to learn | Slower for quick save and rest; one more screen |

### 2.6 Menu bindings (every focus screen)

These hold on every screen unless its section in §4 says otherwise.

| Input | Action id | Meaning |
|---|---|---|
| D-pad, LS | `nav.up/down/left/right` | Move focus along the graph. On an adjuster, ←/→ change the value |
| A | `nav.activate` | Activate the focused element |
| B | `nav.back` | Back one level: close the top popup, else the screen's Cancel/Back/Done as §4 states |
| X | `nav.secondary` | Context menu or secondary action for the focused element |
| Y | `nav.tertiary` | Examine / information for the focused element |
| LB / RB | `nav.tab_prev` / `nav.tab_next` | Previous / next **region or tab** of the screen. (In the world LB browses and RB holds the action wheel, §2.3; on a screen they are always this) |
| LT / RT | `nav.page_up` / `nav.page_down` | Page the focused list or text; larger steps on adjusters |
| RS | `nav.scroll_*` | Scroll the focused list or text smoothly |
| Menu | `nav.commit` | The screen's Done / Offer / Accept button, where one exists |
| View | — | Unbound in menus. (It was the hint-bar peek, retired with the bar 2026-12-19, §6.2.) |

### 2.7 Bindings that differ per screen

§2.6 applies everywhere. This table lists what each screen adds or changes; §4 has the detail. "—" means the input is a declared edge there.

| Context | A | X | Y | LB / RB | LT / RT | Menu | B |
|---|---|---|---|---|---|---|---|
| `mainmenu` | Select | — | — | — | — | — | — (never quits) |
| `charselect` | Select | — | — | Previous / next premade | — | — | Back |
| `editor` (creation) | Toggle trait or tag; open Name, Age, Sex | — | — | Region | — | Done | Cancel (asks if edited) |
| `editor` (in play) | — on info rows | — | — | Region | — | Done | Cancel (asks if points were spent) |
| `perk` | Select, then confirm on Done | — | — | — | Page | Done | Cancel |
| `options` | Select | — | Controller settings | — | — | Done | Done |
| `prefs` | Toggle | — | — | Column | — | Done | Cancel (asks if changed) |
| `saveload` | Save to / load the slot | Edit description (in the popup) | — | — | — | Done | Cancel |
| `dialog` | Pick reply | Barter | Review | — | Page the speaker's text | — | Focus the last reply |
| `review` | Done | — | — | — | Page | — | Done |
| `barter` | Move item to or from the table | Item menu | Examine | Region | Page list | **Offer** | Talk |
| `inventory` | Primary verb (labelled) | Verb menu | Examine | Region | Page list | — | Done (or leave bag / close menu) |
| `loot` | Move item across | **Take All** | Examine | Region | Previous / next container, else page | — | Done |
| `counter` | Accept | Minimum | All | — | −10 / +10 | Accept | Cancel |
| `itempicker` | Use this item | — | Examine | — | Page | — | Cancel |
| `skilldex` | Pick skill | — | — | — | — | — | Cancel |
| `calledshot` | Fire at the part | — | — | — | — | — | Cancel |
| `pipboy` | Select | — | Rest list | Region | Back / More | — | Up one level, then Close |
| `automap` | Select | — | — | — | — | — | Close |
| `worldmap` | Travel to the chosen place / enter / stop | Town/World | — | — (declared edges) | LT: scroll the map (hold, with RS), centre (tap). RT: — | — | Stop travelling; clear the chosen place |
| `townmap` | Enter | World map | — | — | — | — | World map |
| `elevator` | Go | — | — | — | — | — | Leave, if allowed |
| `dbox` | Press focused button | — | — | — | — | — | The negative button |
| `targeting.attack` | Attack the target | Reload | Look | LB: browse; RB: — ; D-pad ←/→ step | RT: attack; hold RT: aimed | Options | Leave targeting |
| `targeting.use` | Apply to the target | — | Look | LB: browse; RB: — ; D-pad ←/→ step | — | Options | Cancel |
| `movie`, `slides` | — | — | — | — | — | Skip (two presses) | Skip (two presses) |
| `credits` | — | — | — | — | — | Exit | Exit |
| `death` | Continue | — | — | — | — | Continue | Continue |
| `fallback` (unmapped screens, §3.9) | Activate / Enter / click cell | Digits 1–9 | Right-click cell | Cycle all buttons | Page Up / Page Down | Enter | Escape (hold 1 s: always) |

### 2.8 Context list

| Context | Parent | Active when |
|---|---|---|
| `global` | — | Always: recovery chord, device handling |
| `world` | `global` | Map view, no screen open. Holds the shared table in §2.3 |
| `world.walk` | `world` | Exploration |
| `combat.turn` | `world` | Player's turn |
| `combat.wait` | `global` | Someone else's turn |
| `targeting.attack` | `world` | Exploration after RT with a weapon (§4.4). The left stick does nothing |
| `targeting.use` | `world` | The game is waiting for a target for an item or skill (§4.5). The left stick does nothing |
| `world.look` | the active world context | LT is held: the left stick pans (v4.3); everything else is inherited |
| `world.loot` | the active world context | The loot modifier is held (`target.loot`, default LB, bound in `world.walk` only): D-pad ←/→ step only through lootables (§4.3); everything else is inherited |
| `world.select` | the active world context | A layer-bound held `select.browse` is held (not bound by default since v4.3: the bare right stick browses in the world contexts): the right stick chooses a thing; face buttons and RB are ignored except B |
| `radial.object`, `radial.shortcuts` | `global` | A wheel is open (the action wheel from hold A or hold RB; the shortcuts wheel from hold Menu) |
| `radial.item` | `ui` | The inventory's item wheel is open (hold A, §4.10); everything but the left stick, A and B is blocked, and the focus screen stays live underneath |
| `ui` | `global` | Base of every focus screen (§2.6) |
| One per screen in §4 (`mainmenu`, `charselect`, `editor`, `perk`, `options`, `prefs`, `saveload`, `dialog`, `review`, `barter`, `inventory`, `loot`, `counter`, `itempicker`, `skilldex`, `calledshot`, `pipboy`, `automap`, `worldmap`, `townmap`, `elevator`, `dbox`) | `ui` | That screen is on top |
| `movie`, `slides`, `death`, `credits` | `global` | Non-interactive sequences (§4.21) |
| `fallback` | `ui` | Unmapped screens (§3.9) |

---

## 3. Focus navigation conventions

Every menu and screen is driven by a declared focus graph (`architecture.md` §3.5). This section is the rulebook graph authors follow. §4 gives each screen's actual layout.

### 3.1 The promise

1. Every button and every other actionable element on every screen is a node, or is declared as the scroll control of a list (§3.4).
2. Every node defines all four directions. A direction leads to another node, changes a value, scrolls, or is a **declared edge**.
3. A declared edge is never silent: the focus frame nudges 2 px in that direction and returns, with a soft tick. The player learns "nothing there" instead of wondering whether the press registered.
4. No node is unreachable from the entry node using only the D-pad and LB/RB.
5. B always has a defined result (§3.7).

### 3.2 Node types

| Type | Behaviour | Examples |
|---|---|---|
| Button | A activates it. | Done, Cancel, Barter, a main-menu entry |
| List item | One of a dynamic, ordered set. Focus is tracked by identity, so it survives scrolling and refills. | Inventory rows, dialogue replies, save slots, Pip-Boy lines |
| Toggle | A flips it. | Trait, tag skill, sex |
| **Adjuster** | ←/→ change the value with adjuster repeat; LT/RT take larger steps where defined. ↑/↓ leave. | SPECIAL rows, skill rows with points to spend, sliders, knobs, quantity |
| Info | Not activatable, but focusable so its description can be read. A does nothing and it wears no A badge. | Derived stats, conditions |
| Text field | A focuses or clicks the field; custom text is typed on a physical keyboard (no on-screen keyboard, owner 2026-12-19). | Name, save description |

Adjusters consume ←/→. This follows the convention of console settings menus and of the later Fallout games' SPECIAL screens. Because of it, any screen with adjusters must also be fully traversable with ↑/↓ and LB/RB; the validator checks this (§3.8).

### 3.3 Entering a screen

- Each screen names an **entry rule**, evaluated when the screen opens:
  - `fixed`: always the named node. Used where a stale position would mislead (main menu, dialogue, confirm boxes).
  - `memory, else <node>`: the node focused when this screen was last left, if it still exists and is enabled. Used on screens the player returns to (inventory, Skilldex, Pip-Boy, save/load).
  - `rule`: computed from game state (first non-current floor in an elevator; most recent save; the safe choice in a destructive confirm).
- Buttons held when the screen opens are ignored until released (§2.2).
- If the entry node is absent or disabled, focus goes to the next node in the screen's declared `fallback` chain. Every screen's chain ends in a node that always exists (its Cancel or Done).
- **Focus memory** is kept per screen for the session. Screens whose content depends on a subject key it further: loot by container, dialogue never, barter by trader, town map by town. Memory is not written to save files.

### 3.4 Lists and scroll regions

- ↑/↓ move through the items. At the first or last **visible** item the list scrolls and focus stays on the boundary row. At the true end it is a declared edge, or it continues to the node below the list if the screen says so.
- **Scroll arrows are never focus stops.** They belong to their list as its scroll controls and are covered by ↑/↓, RS and LT/RT. They still get a small RS badge (§6.1).
- Short fixed menus (main menu, Options, Skilldex, replies) **wrap**. Scrolling lists never wrap: holding ↓ must stop at the end.
- RS scrolls without moving focus further than needed to keep it visible. LT/RT page.
- An empty list is skipped by navigation and sends focus to its declared `empty_fallback`.
- Moving sideways into a list lands on its remembered row (`@memory`), or the row nearest in height (`@nearest`) where two lists sit side by side.

### 3.5 Regions, tabs and bumpers

- A **region** is a named group of nodes: a column, a panel, a button row. **LB/RB step to the previous / next region**, landing on that region's remembered node. Region order is declared and cyclic.
- **Tabs** (Pip-Boy sections, the character screen's Perks/Karma/Kills) are regions whose content swaps. They are also ordinary nodes, so the D-pad reaches them too.
- On screens with a single region, LB/RB are declared edges.

### 3.6 Modal sub-dialogs

- A popup (quantity, confirm box, name entry, verb menu, perk choice) pushes its own graph. The parent keeps its focus and gets it back when the popup closes.
- Nothing in the parent is reachable while a popup is open.
- The press that closed a popup cannot act on the parent (§2.2).
- Confirm boxes for destructive actions enter on the **safe** button. Others enter on the native default.

### 3.7 What B does

| Situation | B |
|---|---|
| A popup or verb menu is open | Closes that popup only (its Cancel / No) |
| A screen with a Cancel that discards edits (character editor, preferences) and edits exist | Asks "Discard changes?" with focus on No |
| A screen with Cancel, no edits | Cancel |
| A screen with only Done / Close / Back | That button |
| Dialogue | Moves focus to the last reply (usually the goodbye line). It never selects |
| Main menu | Declared edge. B never quits the game |

### 3.8 Validation: how dead corners are caught

`architecture.md` §3.5.4 defines the validator. The UX requirements on it are:

| Check | Catches | Severity |
|---|---|---|
| Every node declares all four directions | Forgotten directions | Error |
| Reachability from the entry node over D-pad edges and LB/RB | Orphaned nodes | Error |
| **D-pad-only reachability** on screens without adjusters | Screens that secretly depend on bumpers | Error |
| ↑/↓ plus LB/RB reachability on screens with adjusters | Adjusters trapping focus | Error |
| **Coverage** against the live snapshot: every enabled element is a node, a list's scroll control, or explicitly ignored with a reason | Buttons nobody mapped, including ones added by mods | Error |
| B path exists on every non-root screen | Traps | Error |
| Symmetry: if A→right is B, then B→left is A, unless marked deliberate | Confusing one-way moves | Warning |
| Geometry: an edge marked "right" leads to something left of the source | Mis-typed neighbours | Warning |
| **Reach budget**: every node is within 8 presses of the entry node, or within 3 after one LB/RB | Layouts that are legal but tedious | Warning |
| Every node has a glyph anchor or an explicit "none" | Unglyphed elements | Error |
| Every badge maps to a binding that exists in the context (`glyph_unbound`) | Lying badges | Error |
| Every button a shortcut presses (B's back node, X/Y click targets, `activate:` bindings) wears that shortcut as an always-on badge (`shortcut_badge`) | Hidden shortcuts | Error |
| An always-on badge, placed by its anchor, overlaps no other control in a snapshot (`badge_overlap`) | Badges covering buttons | Error |
| Both profiles (`fo2`, `fo1in2`) pass | Profile drift | Error |

At run time, telemetry counts `nav.bump` (presses that hit a declared edge) per node and direction. In playtests, an edge that is bumped more than a handful of times is a place where players expect a neighbour; it is reviewed and usually linked.

### 3.9 Unmapped screens (mods, sfall dialogs)

With no pointer, the fallback ladder in `architecture.md` §3.6 is the only net. From the player's side it behaves like this:

| Rung | When | What the player gets |
|---|---|---|
| 1. Geometric focus | The screen has buttons but no graph | The D-pad moves to the nearest enabled button in that direction. If none lies that way, the nearest in that half of the screen is taken, and LB/RB cycle **every** button in reading order, so nothing can be stranded. A activates. B sends Escape. A large button that reads the mouse position (a list such as the save slots) is an *area*: it gets focus first, and there the D-pad sends arrow keys and A sends Enter, so the list's own keys move its selection; LB/RB leave it. A confirm box (two buttons, or one carrying Escape) always starts on the safe button: the Escape one, else the rightmost (No/Cancel) |
| 2. Key equivalents | A direction has no button, or the screen has no buttons but reads keys | The D-pad sends arrow keys, A sends Enter, B sends Escape, LT/RT send Page Up / Page Down, X steps through the digits 1–9 for lists that take number keys |
| 3. Cell grid | The screen has **no buttons at all** and does not answer to keys, for example a mod HUD that reads raw mouse positions | The window is divided into coarse cells of about 48 px. The D-pad steps between cells, A clicks the centre of the highlighted cell, Y right-clicks it. It is a discrete grid, not a free cursor, and it is slow on purpose: it exists so that no screen is ever a dead end |
| Escape guarantee | Any fallback state | Holding B for 1 s sends Escape regardless of what the screen does with a short press |

UX requirements on top of the architecture's definition:

- The first time a screen signature lands on any rung, a toast says "This screen is not mapped for gamepad yet". The focused control or cell then wears the A badge at its top-left corner; there is no line of key bindings (owner decision 2026-12-19).
- Rung 3 starts on the cell at the window's centre and remembers the last cell per screen signature.
- Every use is reported with the screen signature (§8.1), so the most-used unmapped screens get real graphs first.
- Tier 2: a **key palette** (a small grid of letters, digits, Tab and F1–F12 that sends one key; not a text keyboard) for mod screens that want one specific hotkey.
- None of the original games' own screens may ever reach this ladder. That is a release gate (§8.6).

---

## 4. Per-screen specification

Each screen lists its **model**, **tier**, **entry**, **neighbour layout**, **bindings beyond §2.6**, **glyph placement** and **edge cases**.

Tiers: **MVP** means the game cannot be completed comfortably on a pad without it. **T2** improves a path that already works. **T3** is optional polish. **Contingent** means specified but not built unless a named condition occurs. Because there is no pointer, almost every screen is MVP; tiers mostly apply to features inside a screen.

Neighbour tables read: *from this node, pressing this direction goes to…*. "edge" is a declared edge. "prev/next" are list neighbours. `@memory` and `@nearest` are defined in §3.4.

### 4.1 Main menu

- **Model:** focus list. **Tier:** MVP. **Entry:** rule: Load Game if any save exists, else New Game.

| Node (top to bottom) | ↑ | ↓ | ← / → |
|---|---|---|---|
| Intro | Exit (wrap) | New Game | edge |
| New Game | Intro | Load Game | edge |
| Load Game | New Game | Options | edge |
| Options | Load Game | Credits | edge |
| Credits | Options | Exit | edge |
| Exit | Credits | Intro (wrap) | edge |

- B is a declared edge. LB/RB are edges.
- **Glyphs:** the focused entry's round button shows A. Nothing else.
- **Edge cases:** Options from here opens Preferences as in the original. The intro movies before the menu follow §4.21.

### 4.2 Character selection and creation

**4.2.1 Premade selection.** **Model:** focus graph. **Tier:** MVP. **Entry:** fixed, Take.

| Node | ↑ | ↓ | ← | → |
|---|---|---|---|---|
| Previous (arrow) | edge | bottom row `@memory` | edge | Next |
| Next (arrow) | edge | bottom row `@memory` | Previous | edge |
| Take | Previous | edge | edge | Modify |
| Modify | Previous | edge | Take | Create Character |
| Create Character | Next | edge | Modify | Back |
| Back | Next | edge | Create Character | edge |

- LB/RB activate Previous / Next without moving focus. B activates Back.
- **Glyphs:** LB and RB badges on the two arrows; A on the focused button; B on Back.

**4.2.2 Character editor, creation mode.** **Model:** focus graph with regions. **Tier:** MVP. **Entry:** fixed, Strength.

Regions in LB/RB order: Identity → SPECIAL → Traits → Status → Skills → Footer.

| Node | Type | ↑ | ↓ | ← | → |
|---|---|---|---|---|---|
| Name | button (opens 4.2.4) | edge | Strength | edge | Age |
| Age | button (opens 4.2.5) | edge | Strength | Name | Sex |
| Sex | button (opens 4.2.5) | edge | Strength | Age | Hit Points |
| SPECIAL rows 1–7 (ST, PE, EN, CH, IN, AG, LK) | adjuster | prev; from ST: Identity `@memory` | next; from LK: Traits left [1] | −1 | +1 |
| Traits, left column [1–8] | toggle | prev; from [1]: LK | next; from [8]: edge | edge | right column, same row |
| Traits, right column [1–8] | toggle | prev; from [1]: last derived stat | next; from [8]: edge | left column, same row | Options |
| Hit Points | info | Sex | first condition | SPECIAL `@nearest` | Skills `@nearest` |
| Conditions [1–7] (Poisoned … crippled limbs) | info | prev; from [1]: Hit Points | next; from [7]: first derived stat | SPECIAL `@nearest` | Skills `@nearest` |
| Derived stats [1–10] (Armor Class … Critical Chance) | info | prev; from [1]: last condition | next; from [10]: Traits right [1] | SPECIAL `@nearest` | Skills `@nearest` |
| Skills [1–18] | toggle (tag) | prev; from [1]: edge | next; from [18]: Footer `@memory` | Status `@nearest` | edge |
| Options | button | Skills [18] | edge | Traits right `@memory` | Done |
| Done | button | Skills [18] | edge | Options | Cancel |
| Cancel | button | Skills [18] | edge | Done | edge |

- **Information on focus.** Moving focus onto any row selects it the way a click on its label does, so the info card (picture and description, bottom right) always describes the focused row. This replaces hover and click-to-read.
- **Bindings:** ←/→ adjust SPECIAL. A toggles a trait or a tag. Menu is Done, with the original's validation messages (unspent points, too few tags). B is Cancel and, if anything was changed, asks "Discard this character?" with focus on No.
- **Glyphs:** ←/→ arrows flank the value on the focused SPECIAL row, on top of the original +/− buttons. A sits on the focused trait or tag button. Menu and B badges sit on Done and Cancel permanently. LB/RB badges sit at the ends of the section row.
- **Edge cases:** a refused change (no points left, stat at its limit) plays the original's error and bumps the frame. The Options sub-menu (save, load, print, erase) is a wrapping focus list; its file pickers use §4.22.

**4.2.3 Character screen in play, level-up and perks.** **Tier:** MVP (skill points must be spendable and perks choosable). **Entry:** rule: first skill if points are unspent, else memory, else Strength.

Name, Age and Sex are display only in play and are not nodes. Skill rows are **adjusters while unspent points or provisional changes exist**; otherwise they are info nodes.

| Node | Type | ↑ | ↓ | ← | → |
|---|---|---|---|---|---|
| SPECIAL rows 1–7 | info | prev; from ST: edge | next; from LK: Level | edge | Status `@nearest` |
| Level, Experience, Next level | info | prev; from Level: LK | next; from Next level: folder tabs `@memory` | edge | Status `@nearest` |
| Folder tabs: Perks, Karma, Kills | button row; focusing a tab shows its folder | Next level | first folder row; if the folder is empty: edge | previous tab; from Perks: edge | next tab; from Kills: last derived stat |
| Folder rows (scrolling list) | info | prev; from the first: the active tab | next; scroll; edge at the true end | edge | Print |
| Hit Points, Conditions [1–7], Derived stats [1–10] | info | as in creation mode; from Hit Points: edge | as in creation mode; from the last derived stat: folder tabs `@memory` | SPECIAL or Level `@nearest` | Skills `@nearest` |
| Skills [1–18], points to spend | adjuster | prev; from [1]: edge | next; from [18]: Footer `@memory` | −1 | +1 |
| Skills [1–18], no points | info | same | same | Status `@nearest` | edge |
| Print | button | Skills [18] | edge | folder rows `@memory`, else the active tab | Done |
| Done | button | Skills [18] | edge | Print | Cancel |
| Cancel | button | Skills [18] | edge | Done | edge |

Regions in LB/RB order: SPECIAL → Level → Folder → Status → Skills → Footer.

- **Perk choice (popup).** Scrolling list of perks on the left, description on the right, Done and Cancel below.

| Node | ↑ / ↓ | ← | → |
|---|---|---|---|
| Perk rows | prev / next, scroll, edge at the ends | edge | Done |
| Done | edge | perk rows `@memory` | Cancel |
| Cancel | edge | Done | edge |

  The description follows focus. A on a row selects it and moves focus to Done, where A sits on Done; a perk is never taken with one press. B is Cancel (choose later).
- **Edge cases:** B with spent-but-uncommitted points asks "Discard changes?". A skill step the engine refuses (at the maximum, at the visit's minimum, no unspent points) plays the engine's error sound, bumps, and toasts the engine's own reason ("Small Guns: At minimum level. Unable to decrement it.", "Not enough skill points available.") instead of opening its refusal box; the mouse still gets the box. The "LEVEL UP" state is shown on the interface bar's CHA button with the hold-Menu badge and in the shortcuts wheel.

**4.2.4 Name entry (popup).** **Tier:** MVP with the default name; there is no on-screen keyboard (§4.23, dropped).

- Nodes: the text field and Done (↑/↓ between them; ←/→ edges).
- A on the text field focuses it; a player who wants a custom name types it on a physical keyboard. Menu accepts. B closes the popup and restores the old name.
- The premade or default name stays unless typed. A keyboard is never required.

**4.2.5 Age and Sex (popups).**

| Popup | Nodes | Layout |
|---|---|---|
| Age | Age value (adjuster), Done | ←/→ change the age; ↓ goes to Done; A on either accepts |
| Sex | Male, Female (toggles), Done | ←/→ between the two; ↓ to Done; entry on the current sex; A selects, Menu or Done accepts |

### 4.3 Exploration

- **Model:** stick-walk (§1.3) and one world focus, set automatically, by stepping or by browsing (the right stick). No focus graph; the interface bar is driven by direct bindings. **Tier:** MVP.

**One focus, three ways to set it.** There is exactly one focused thing at a time. It always has the native outline and a name label, and "[A] <verb>" beside the label says what A will do to it.

| Way | Input | Role |
|---|---|---|
| Automatic | None; it follows walking | The starting point: the thing the character is heading for is focused without any input |
| Step | D-pad ← / → | Previous / next thing. Needs no aim and reaches **every** thing on screen |
| Loot only | Hold LB, D-pad ← / → (exploration) | Previous / next lootable: containers and corpses with loot, locked containers, ground items |
| Browse | Push the right stick | Everything on screen, by direction from the character |

Acting on the focus is separate: tap A for the default action, hold A or hold RB for the action wheel (§2.4).

A thing chosen by stepping or by browsing is the **chosen focus**: the automatic focus leaves it alone until it lapses (below). Nothing here moves a marker onto a thing, and nothing is drawn except the normal highlight.

**Candidates.** Everything with a default action other than Look: critters, doors, containers, corpses with loot, ground items, usable scenery (ladders, stairs, levers, computers, the car and its trunk) and exit grids. On screen only. They come from the object list, not from pixels, so an item under a critter, a shelf behind a wall and a wall-mounted switch are candidates like any other.

**Stepping (D-pad ←/→).**

| Aspect | Rule |
|---|---|
| Order | By hex distance from the character, nearest first; equal distances go clockwise from screen-up. (`cycle.order` also offers *clockwise* and *left to right*, for the owner to compare by playing) |
| Where it starts | From the current focus: → goes to the next one farther out, ← to the next nearer. With no focus, → takes the nearest and ← the farthest |
| Stable order | The order is fixed at the first press and kept while stepping continues: until 2 s after the last press, or until the character has walked 2 hexes. Things that appear meanwhile join at the end; things that vanish drop out. The list never reshuffles under the thumb |
| Wrap | After the last thing comes the first, with a bump tick so the player knows the round is complete |
| Repeat | Holding the direction repeats (§2.2, navigation repeat) |
| Feedback | The normal highlight moves. While stepping, the name label also shows the place in the list ("3 / 7") |
| What it never does | Act. Stepping only moves the focus (§1.1, rules 2 and 3) |
| Loot only (hold LB) | Exploration only (T3.3). While LB is held (`world.loot`), D-pad ←/→ (`target.prev_loot` / `target.next_loot`) step through the lootables only: containers and corpses with loot (`FGP_OF_HAS_LOOT`), locked containers (`FGP_OF_LOCKED`) whatever they hold, and ground items. A locked container counts even when empty (owner, F8): the engine refuses to open it ("It is locked.", `objectUseContainer`), so a mouse player cannot learn what it holds, and loot stepping must not tell the pad player either (the same rule as `cycle.empty_loot`, F4). Corpses still need loot. Same rules as plain stepping (start, stable order, wrap, repeat, "n / m" over the lootables). Switching between plain and loot stepping starts a fresh order, so releasing LB and pressing the D-pad is a fresh full round from the current focus. With no lootable: a bump and "Nothing to loot". While the right stick points they page, like plain steps. The right stick still browses everything. The chosen thing is an ordinary chosen focus: A, the wheels and B work as usual, and A on it is the same interact as a mouse click. Bound in `world.walk` only, so combat and targeting keep LB free; a user binding that reaches them steps nothing (bump `no_loot_here`) |
| Empty containers | `cycle.empty_loot`: *off* (default) steps them as any other thing; *demote* puts empty unlocked containers (and corpses with nothing on them, should one ever be a candidate) last, in combat after the other objects and before Ground; *skip* leaves them out, except one the right stick cannot reach (straight behind a nearer thing, or beyond the browse radius), which stays last so nothing becomes unreachable. Pointing with the right stick still reaches the others in every mode, and the use-on set (§4.5) is never filtered. A locked container never counts as empty, whatever it holds (owner, 2026-12-24): the engine refuses to open it ("It is locked."), so a mouse player cannot learn its contents, and the pad does not tell either. For an unlocked one the setting still tells the pad player whether it is empty before opening it, which is the owner's accepted trade-off |

**Browse (the right stick).** Since v4.3 (owner, 2026-12-21) a bare push of the right stick browses; no button is held. **No wheel, ring, markers or panel are drawn.** The thing that corresponds to the stick's direction is highlighted in the world with the normal focus highlight, and moving the stick moves the highlight from thing to thing. There is one browse mode (owner decision): v3's separate "near" (RB) and "screen" (LB) selections are merged into it.

| Aspect | Rule |
|---|---|
| Which things | Every candidate on screen, within `select.radius_hexes` of the character (0, the default, means no limit: the whole screen). The set is fixed when the push starts the browse; a thing that disappears drops out |
| Origin | The character as seen on screen: the same kind of point as the candidates' hot points (the middle of its sprite, 3/5 of the way down), **also when the camera has been panned and the character is off screen** (directions are always "from the character"). Without the character's sprite, its hex centre; only with no player position at all the centre of the view |
| The rule the player can predict | **Push the stick the way the thing lies from the character, as seen on screen.** Every candidate has a bearing: the screen angle (pixels, so stick-up is screen-up whatever the hex grid's skew) from the origin to the candidate's hot point (a visible pixel of its sprite around its middle; exit grids: their hex centre). The highlighted thing is the candidate whose bearing is closest to the stick's. Directions are never moved, spread or reassigned. Sprite size plays no part |
| Ties | Candidates whose bearings are within `select.tie_deg` (3°) of the closest one count as tied, and the **nearest** of them (screen distance, then hex distance) wins. So a near thing off to the side never beats a far thing straight down the stick unless the two lie within the tie band; a thing exactly behind a nearer one (an item under a critter) is reached with the D-pad steps |
| How far off the stick may be | If no candidate lies within 45° of the stick's direction, nothing is highlighted ("Nothing that way" is in the state dump only; nothing is drawn). The stick never selects something behind it |
| Too many things | All candidates at once by default (`select.max_slots` = 0), so the far thing in the stick's direction is always in play. With `select.max_slots` set, at most that many, the nearest first, and **D-pad → / ← while the stick points** changes to the next / previous group ("1–12 of 31" in the state dump only) |
| Stability | The stick must pass the engage threshold to highlight anything and fall below the lower release threshold to let go (no flicker at the edge). Moving from thing A to thing B needs the stick to be closer to B's direction by a margin (6°, capped at half the angle between A and B so a stick held on B's bearing always reaches it), so the highlight does not chatter at a boundary. The stick's angle is smoothed over 40 ms, so a flick is judged where it ends. Things or the character moving never change the highlight: directions are re-read only when the stick itself moves |
| Release | Letting the stick centre (below the release threshold) makes the highlighted thing the chosen focus; the thing highlighted within 120 ms (`select.latch_ms`) before still counts, so the spring-back does not lose it. Pointing where nothing lies (no highlight) and letting go **changes nothing**. Each push is one browse: a stick held pushed after it ended (by B, or a wheel taking the stick) starts nothing until it has centred |
| Cancel | B while the stick points: the focus returns to what it was |
| While pointing | The left stick still walks. A and RT do nothing, so nothing can act on a highlight that is still moving. Holding RB (or Menu) gives the right stick to the wheel: a browse under way is dropped with nothing chosen |
| Feedback | Only the world highlight: outline, name label and "[A] <verb>" beside it. No hint line |
| Nothing to choose | The push gives a bump and a toast: "Nothing here" (once per push) |
| One or two things | The same rule: push towards the thing. There is no shortcut for a single candidate, so the gesture always means the same |

**How this differs from v2's right-stick picker, which is removed.** In v2 a bare push of the right stick picked something at any time, with a scoring cone, same-direction stepping and pins. The stick behaved like a pointing device that was always on, and the owner judged that the scheme was "creeping back into a cursor design". From v3 to v4.2 the stick did nothing until LB was held. In v4.3 the owner asked for the bare stick to browse again (2026-12-21), keeping v3's rule: one rule (closest direction, nearer first, no cone, no pins), a live highlight so the player sees the result before the stick centres, and D-pad stepping as a complete path that needs no direction at all.

**Chosen focus.** A focus set by stepping or by browsing stays until another choice, until B, until the thing is gone or off screen, or until the character has walked 5 hexes since choosing **and** the thing is beyond the automatic focus radius. Then the automatic focus resumes.

**Automatic focus.**

| Aspect | Rule |
|---|---|
| Range and score | Within the ambient radius of the player. Hex distance plus an angle penalty of up to 4 hexes at 90° off the heading; beyond 110° only things within 2 hexes count. The heading is the walk direction, or the last one when standing still |
| Stability | A new candidate must beat the current one by the switch margin for the switch time. Standing still never changes the automatic focus. It never replaces a chosen focus |
| Press guard | If the automatic focus changed just before an A press (within the guard time), the press goes to the object that **was** focused, if it is still valid. The player pressed for what they saw |
| Off switch | *Automatic focus: on / off*. Off means focus changes only by stepping or browsing |

**Designing against unreliable proximity selection.** Disco Elysium's pad controls were criticised because the game guessed the target from nearness. The automatic focus here is also a guess, so each failure that game had is answered:

| Failure | Prevention |
|---|---|
| The game picks the nearest thing, not the one meant | The automatic focus is only a starting point. One D-pad press moves on from it, and a chosen focus is never overridden |
| The highlight flickers between neighbours | Switch margin and switch time on the automatic focus; a fixed order while stepping; a boundary margin while browsing |
| The highlight changes at the moment of the press | Press guard |
| It is unclear what will be activated | Outline, name label and verb are always shown. With no focus there is no A badge and A does nothing |
| Some objects can never be selected | Candidates come from the object list, and stepping visits every one. An automatic audit checks every dumped scene (§8.4) |
| Things behind the character get picked | The automatic focus weighs the heading; browsing never takes something more than 45° off the stick |
| Big sprites win over small ones | Hot-point directions and hex distances, not sprite area |
| Tuning by feel, once, by one person | Every number is configuration (below), with drills and telemetry for the owner to tune against (§8.4) |

**Focus configuration.** All of it is data, read from the tunables file and changeable without a rebuild. The defaults are starting values only: **the owner sets the final values by playing** (§8.4), and agents do not judge them.

| Key | Default | Range | Meaning |
|---|---|---|---|
| `ambient.enabled` | on | on / off | Automatic focus |
| `ambient.radius_hexes` | 8 | 2–20 | Its range |
| `ambient.angle_penalty_hexes` | 4 | 0–10 | Its penalty at 90° off the heading |
| `ambient.switch_margin_hexes` | 1.5 | 0–5 | How much better a new candidate must be |
| `ambient.switch_ms` | 150 | 0–500 | For how long |
| `ambient.press_guard_ms` | 150 | 0–400 | Press guard |
| `cycle.order` | distance | distance / clockwise / left_to_right | Stepping order |
| `cycle.freeze_ms` | 2000 | 500–5000 | How long the order stays fixed after the last press |
| `cycle.freeze_hexes` | 2 | 0–10 | Walking distance that releases the fixed order |
| `cycle.count_label` | on | on / off | The "3 / 7" label while stepping |
| `cycle.empty_loot` | off | off / demote / skip | Empty unlocked containers (and empty corpses) when stepping: as any other thing, last, or left out (pointing still reaches them). Locked containers never count as empty |
| `select.radius_hexes` | 0 | 0–40 | Reach of browsing from the character; 0 = everything on screen |
| `select.engage` | 0.50 | 0.3–0.9 | Stick deflection that highlights |
| `select.release` | 0.35 | 0.1–`engage` | Deflection below which the stick counts as centred |
| `select.max_angle_deg` | 45 | 15–180 | How far a thing's direction may be from the stick's (180: any push highlights the closest) |
| `select.tie_deg` | 3 | 0–15 | Bearings closer than this count as tied: the nearest thing wins (replaces `select.min_sep_deg` and its spreading) |
| `select.max_slots` | 0 | 0–24 | Things offered at a time before paging; 0 = all at once |
| `select.hysteresis_deg` | 6 | 0–20 | Margin to move the highlight to a neighbour |
| `select.smooth_ms` | 40 | 0–150 | Smoothing of the stick's angle |
| `select.latch_ms` | 120 | 0–300 | How long a just-released stick still counts as pointing |
| `focus.release_hexes` | 5 | 1–20 | Walking distance after which a chosen focus may lapse |

Removed in v3 with the picker: every `pick.*` key (`engage`, `rearm`, `settle_ms`, `cone_deg`, `cone_wide_deg`, `angle_weight`, `tie_margin`, `resteer_deg`, `resteer_ms`, `step_same_deg`, `step_window_ms`, `max_hexes`, `pin_release_hexes`, `beam_ms`).

The same rules serve combat (candidates: targets, §4.4) and use-on targeting (legal targets, §4.5); each context may override any key.

**Path line (combat): dropped (owner, 2026-12-19).** Formerly: The combat destination (§4.4) draws the engine's own planned path from the character to the destination hex as a line, redrawn each time the destination moves. It is fed by the adapter's path query (Appendix A item 25), at most `path.query_hz` (15) times a second, and shares the reach fence's path cache, so the line costs no extra query.

**Camera rules.**

| Situation | Behaviour |
|---|---|
| Normal | The camera follows the subject: the character in exploration, inside a central dead box; the destination hex in combat, scrolling only as far as needed to keep it in view. With pixel scrolling (engine support) it moves in pixels every frame, from a lightly smoothed subject point, with no tile-sized jumps; without it, in whole tile steps |
| LT held | Following stops. The left stick pans (v4.3), speed following deflection, within the map's scroll limits. The character does not walk (nor the destination move) meanwhile; after LT is released the left stick walks again once it has centred. The camera stays exactly where the player put it. Every candidate is outlined and named (Survey) |
| LT released | The camera **stays put** (with pixel scrolling it eases at rest by at most half a tile step onto the nearest grid position, see *At rest*). It returns only when the subject next moves: with the character's next step it eases back to follow over about 400 ms (at once, if the character is already walking; with pixel scrolling the ease tracks the character while it walks); in combat, the next destination step scrolls just enough to show it |
| LT tapped | Recentre on the player now (in combat this also clears the destination). With pixel scrolling and `camera.recenter_ms` > 0 the view eases there over that time (in combat, onto the player, not the destination); 0 cuts. An ease that cannot reach the player (a map limit, or the player still off screen when it times out) ends with the cut, so the player is always brought on screen |
| At rest | With pixel scrolling the view eases onto a tile-grid position after the player has stood still (same tile, not walking; in combat the same destination) and the view has been still for `camera.settle_delay_ms` (once per rest; moving, or scrolling with the mouse, cancels it). While following, it keeps the subject inside the dead box (with a box smaller than a tile step, where no grid position can, it takes the nearest and stays there); when parked, it takes the nearest grid position only (at most half a step), so the camera stays put after LT. A settle the game refuses in an enemy turn is tried again at the next turn change. Then the view stays put until the player moves: the idle animation never moves it, even when it takes the player past the dead box. Without pixel scrolling there is no settle (the view is always on the grid) |
| Subject off screen | An arrow at the screen edge points to the character (or the destination), so the player is never lost after panning away |
| Combat start, start of the player's turn | Recentre on the player (a setting) |

Configuration: `camera.pan_speed` (1.0 screen heights/s), `camera.recenter_ms` (400), `camera.dead_box` (100×75 px), `camera.look_survey` (on), `camera.tap_ms` (300). Pixel scrolling adds `camera.smooth_ms` (120: time constant of the subject smoothing; 0 = raw), `camera.settle_delay_ms` (250) and `camera.settle_ms` (300: ease time of the settle; 0 = never settle). These values are starting points for the owner to tune by playing; the docs make no claim about how they feel.

**Survey.** Holding LT outlines and names every candidate on screen: the answer to "is there anything here?" and to tiny items. It needs no button of its own, because looking around and looking for things are the same act. Tier 3: a **Nearby list** panel (every candidate, nearest first, with type filters) as an optional binding for very crowded maps.

**Interface bar.** Every button has a binding and a badge (§6.1): INV (View), Options (Menu), swap hands (D-pad ↑), active item (RT; mode on D-pad ↓), Skilldex, MAP, CHA and PIP (hold Menu, with the wedge's direction on the badge), end turn and end combat (hold Y).

**Edge cases.**

| Case | Behaviour |
|---|---|
| Closed door ahead | Walking stops at it; it takes focus; A opens. Locked: the native message; hold A ↓ gives Skilldex for Lockpick; hold A → gives the item picker for a key or crowbar. |
| Party member blocking a doorway | Focus them; hold A, up-right is Push (Fallout 2 engine, so also in Fallout 1in2). |
| Tiny ground item | Stepping reaches it; so does pointing with RB held; hold LT shows where it is. No pixel hunting. |
| Two things in the same direction (an item under a critter, lockers in a row) | D-pad stepping separates them. While browsing the nearest owns the direction and the others neighbouring slices, and a small roll of the stick moves between them. |
| Nothing on screen to choose | A does nothing and no A badge is drawn. Stepping or a bumper gives a bump and says "Nothing nearby". |
| Hostile visible before combat | Outlined red, listed first when cycling. A does nothing to it; RT is the item button (with a weapon: combat starts, then RT attacks it). |
| Combat starts while walking | Walking stops. No destination is shown until the left stick is pushed again. Held inputs are ignored until released. Light rumble. |
| A script opens dialogue mid-walk | Same suppression. The dialogue guard (§2.2) applies. |
| Walking while the camera is panned away | Allowed; the edge arrow shows where the character is. The first step after LT is released brings the camera back. |
| Timed sequences (countdowns) | Exploration is real time, as in the original. Nothing here pauses the game except opening Options. |
| Rotate self | Hold A with no focus; up-left. |

### 4.4 Combat and attack targeting

- **Model:** a target, chosen by stepping or by browsing; and a destination hex for walking. The two are separate: the destination never selects anything. **Tier:** MVP.

| Element | Rule |
|---|---|
| Target list | Everything on screen that can be targeted, in three groups: living, conscious hostiles, nearest first; then other critters; then attackable or usable objects (doors, containers, corpses). The first selection each turn is the last target attacked if still valid, else the nearest hostile in line of sight |
| Choosing a target | **D-pad ←/→** step through the list; a tick and a short "Others" label mark the step from the last hostile into the other groups. **Push the right stick** to choose by direction (§4.3). Hold A or RB opens the action wheel on the chosen target. All of these only select; nothing fires |
| Target panel | Beside the target: name, hit chance, AP cost of the current mode, and "blocked" or "out of range" when the engine says so. A living critter out of range of a melee or unarmed mode reads "Reach N + attack M = T AP" instead (N: the AP after free move of the engine's path to the hex before it), plus "K AP short" when the attack would not fit in the AP left (`combat.approach_panel`, on). Outline colour and bracket shape differ for hostile, neutral and party (§7) |
| Attack | RT tap. The engine's own attack runs, so AP, ammo, range and refusals are unchanged. A target that died or moved out of sight is never silently replaced: the press is dropped and the panel shows the new selection |
| Aimed shot | Hold RT. If the weapon or mode cannot aim, the engine's refusal message is shown. Otherwise §4.6 |
| Fire mode | D-pad ↓ cycles the native modes with a toast |
| Reload | X. Native AP cost; refused quietly when full |
| Destination hex | Appears on the character's hex when the left stick is pushed. It moves **hex by hex**: the stick's direction is matched to one of twelve directions (the six neighbouring hexes and the six lines between them, which alternate between two neighbours), and holding the stick repeats at a rate that follows deflection, up to about 12 hexes a second. It is **limited to the hexes the character can reach with the AP left**; at the edge of that area it stops with a bump. The native hex cursor shows the AP cost. It never selects, highlights or acts on a thing. It is cleared by B, by a tap of LT, by the walk itself and at the end of the turn |
| Why hex steps | In v2 the destination glided with the stick. v3 snaps it and fences it in, so it cannot be used or felt as a pointer. The *glide* comparison mode (`dest.motion`) was cut by the owner (2026-12-19): steps only |
| Path line | Dropped (owner, 2026-12-19); was tier 2: the planned path from the character to the destination hex, drawn as a line |
| Walk | A, with a destination shown. Its tag reads "[A] Walk 3 AP" |
| Approach | Built (T3.2). With a living critter focused that is not adjacent, the action wheel's down-right wedge walks next to it, or as far towards it as the AP allows. It is exactly a mouse move-click on the critter's hex: the same AP + free-move budget, walk/run choice (the Running preference, Shift inverts) and stopping hex. It never attacks afterwards. Dimmed with no AP or free move left, outside combat, or next to the target. A direct button (`combat.approach`) exists but is unbound by default (owner question). It is the stepping alternative to placing a destination by hand, for the commonest move in a fight |
| Doors, containers, corpses mid-fight | Step to them (they follow the hostiles in the list) or browse to them with LB. With no destination shown, A is the default action, and hold A or RB the wheel. Native AP costs apply |
| Throwing and area weapons | Grenades, spears and rocks are thrown at the focused target like any attack. Fallout 2 CE never accepts an empty hex as a target (verified in the engine source, X01); a missed grenade scatters on its own. If an adapter reports that it does, "Ground" joins the target list and means the destination hex, without the reach limit; tier 3, and listed in §5.4 |
| Items and skills on self or others | RT with a usable item in hand, or a skill chosen from Skilldex, enters §4.5, where "Self" is the first target |
| End turn / end combat | Hold Y. The label and the ring say which. If the engine refuses to end combat, its message shows and nothing is spent |
| Out-of-combat attack | Changed 2026-12-21 (owner feedback: RT kept attacking doors): RT in exploration never attacks. Tap RT is the native item button (with a weapon or unarmed it enters combat without an attack), hold RT does nothing. To attack, start combat (hold Y, or tap RT with a weapon ready), then RT on the critter. The action wheel has no Attack slot. (X01 had RT attack the focused critter or door here.) No separate attack-targeting mode |

**Edge cases.**

| Case | Behaviour |
|---|---|
| Not the player's turn | Inputs are ignored except the camera (LT), choosing a target, look and Menu. Buttons held when the turn returns are ignored until released. |
| Target behind cover | Stays in the list, marked "blocked"; RT still asks the engine, which refuses with its own message. |
| Knocked down or unconscious player | No input; a toast says so. |
| Inventory in combat | View opens it at the native AP cost; if AP is short the native message shows. |
| Unspent AP at end of turn | No warning. Keeping AP for armour class is a legitimate tactic. |
| Burst with friends in the line of fire | Tier 3: a warning tag on the target panel if the adapter can compute it. |
| Melee target out of reach | §2.3 note. |

### 4.5 Use item on, use skill on (`targeting.use`)

- **Model:** a target chosen by stepping or by browsing. There is no marker. **Tier:** MVP.
- **Entered from:** the action wheel's "Use item on…" (after the item picker, §4.11), the wheel's "Use skill on…" (after Skilldex), Skilldex opened directly (shortcuts wheel), or RT with a usable item in hand when the engine then waits for a target.
- When entered from the wheel the target is already known, so this context is skipped: the item or skill is applied to the object the wheel was opened on.

| Element | Rule |
|---|---|
| Candidate list | Legal targets for this item or skill, nearest first, on screen. **Self is always first** for First Aid, Doctor and usable items. Lockpick: doors and containers. Steal: critters, then containers. Repair and Science: usable scenery and critters. Traps: doors, containers, scenery, ground items. Any other item: all exploration candidates, plus scenery the adapter reports as scripted. |
| First selection | The current exploration focus if it is a legal target; else Self where Self is listed; else the nearest. |
| Choosing | D-pad ←/→ in order, or push the right stick (§4.3). Only things in the list can be targeted. If play finds a legal target that the list misses, the list rule is corrected; no free marker is added (§5.4) |
| Confirm | A. One attempt per press. The context then ends, as in the original. |
| Cancel | B, at no cost. |
| Repeat | Tier 2: after a skill use, Skilldex remembers the skill, and the action wheel's ↓ wedge on the same object reads "Lockpick again"; picking it skips Skilldex. Still one attempt per pick. |

### 4.6 Aimed shot (body-part screen)

- **Model:** focus grid. **Tier:** MVP. **Entry:** memory (the part last chosen this session), else Torso.
- Layout: two columns of four parts in the original order, and Cancel below.

| Node | ↑ | ↓ | ← | → |
|---|---|---|---|---|
| Left column [1–4] | prev; from [1]: edge | next; from [4]: Cancel | edge | right column, same row |
| Right column [1–4] | prev; from [1]: edge | next; from [4]: Cancel | left column, same row | edge |
| Cancel | column `@memory` | edge | edge | edge |

- The hit chance beside each part is the original's. A fires. B cancels at no AP cost.
- **Glyphs:** A on the focused part's label; B on Cancel.

### 4.7 Dialogue

- **Model:** focus list of replies plus side buttons. **Tier:** MVP. **Entry:** fixed, first reply, after the dialogue guard. No memory.

| Node | ↑ | ↓ | ← | → |
|---|---|---|---|---|
| Replies [1–n] | prev; from first: last (wrap) | next; from last: first (wrap) | Review | Barter |
| Review | edge | edge | edge | Replies `@memory` |
| Barter | edge | edge | Replies `@memory` | edge |
| Combat Control (party members; Barter is relabelled Trade) and Fallout 1's Tell Me About, when present (both sit under Barter, never together) | Barter | edge | Replies `@memory` | edge |

- **Bindings:** A picks the focused reply. X is Barter and Y is Review, from anywhere. RS and LT/RT scroll or page the speaker's text when it overflows. B moves focus to the last reply without picking it.
- **Glyphs:** A at the left of the focused reply; X on the Barter button; Y on the Review button. The native hover highlight on the focused reply is kept as well. No RS badge on the speech: its scroll arrows are the speech text itself (a badge between them would cover it) and it is never the focused control.
- **Edge cases:**

| Case | Behaviour |
|---|---|
| The press that started the conversation | Ignored: entry suppression plus the 350 ms guard. |
| Double tap on a reply | The guard restarts for every new set of replies. |
| More replies than fit | The list scrolls natively as focus moves. |
| Conversation ended by a script | The screen closes; held inputs are suppressed in the world. |
| Review screen | Its own small graph: one Done node; ↑/↓, RS and LT/RT scroll; A or B closes. MVP. |
| Combat Control panel (party members) | Its own graph: Use Best Weapon / Armor left, the five dispositions in the middle (Custom opens the Custom panel), Talk / Trade right; Trade ↓ is Custom. Entry and B are Talk. Disabled dispositions are skipped. |
| Custom panel (from the Custom disposition) | Tier 2; until then §3.9 (the fallback ladder: ordinary buttons). |
| Tell Me About (Fallout 1 feature, if the Fallout 1in2 build exposes it) | Tier 3. Needs the keyboard; never required to finish the game. |

### 4.8 Barter

- **Model:** four lists and a button row. **Tier:** MVP. **Entry:** memory, else the trader's first item.

Regions in LB/RB order: Your inventory → Your offer → Their offer → Their inventory → Buttons.

| Node | ↑ / ↓ | ← | → |
|---|---|---|---|
| Your inventory (scrolling list) | prev / next; scroll; from the true end ↓: Offer | edge | Your offer `@nearest` |
| Your offer (list) | prev / next; from last ↓: Offer | Your inventory `@memory` | Their offer `@nearest` |
| Their offer (list) | prev / next; from last ↓: Talk | Your offer `@nearest` | Their inventory `@memory` |
| Their inventory (scrolling list) | prev / next; scroll; from the true end ↓: Talk | Their offer `@nearest` | edge |
| Offer | ↑ Your offer `@memory`; ↓ edge | Your inventory `@memory` | Talk |
| Talk | ↑ Their offer `@memory`; ↓ edge | Offer | Their inventory `@memory` |

An empty offer table is replaced in the ←/→ chain by the button under it. With nothing on the table the row reads: Your inventory ↔ Offer ↔ Talk ↔ Their inventory, so both buttons are one press away. Offer's or Talk's ↑ is then the inventory on that side. An empty inventory is skipped the same way.

- **Bindings:** A on an inventory item moves it to that side's offer; a stack opens the quantity prompt starting at 1. A on an offered item returns it. X is the item menu (Move all, Move some…, Examine). Y examines. **Menu is Offer.** **B is Talk**, back to the conversation; the original returns the tabled items.
- **Glyphs:** Menu on Offer, B on Talk, A beside the focused item, RS on each scroll arrow pair. With words (2026-12-21, as the inventory): the focused item shows "A Offer" in your inventory, "A Take back" on your table, "A Ask for" in theirs, "A Put back" on their table; focused Offer shows "A Offer, Menu Offer", Talk "A Talk, B Talk".
- **Edge cases:** the trader's answer appears in the reply area as in the original. A refused offer leaves everything in place and focus where it was. Party-member trading uses the same graph.

### 4.9 Loot and steal

- **Model:** two lists and a button row. **Tier:** MVP. **Entry:** the container's first item; if it is empty, Done.

Regions in LB/RB order: Your items → Their items → Buttons.

| Node | ↑ / ↓ | ← | → |
|---|---|---|---|
| Your items (scrolling list) | prev / next; scroll; from the true end ↓: Take All | edge | Their items `@nearest` |
| Their items (scrolling list) | prev / next; scroll; from the true end ↓: Take All | Your items `@nearest` | edge |
| Previous container | ↑ Their items `@memory`; ↓ edge | edge | Next container |
| Next container | same | Previous container | Take All |
| Take All | same | Next container | Done |
| Done | same | Take All | edge |

- **Bindings:** A moves the focused item to the other side; a stack opens the quantity prompt **starting at the full amount**, so A, A takes it all. **X is Take All.** Y examines. LT/RT are Previous / Next container when the original shows those arrows; otherwise they page the list. B is Done.
- **Glyphs:** X on Take All, B on Done, LT/RT on the container arrows, A beside the focused item. With words (2026-12-21, as the inventory): "A Take" on their items, "A Put" on yours; focused Take All shows "A Take All, X Take All", Done "A Done, B Done", the arrows "A Previous" / "A Next" with their trigger.
- **Steal:** the same graph without Take All. The quantity prompt starts at 1, since each item is a separate risk. If the player is caught the screen closes itself; held and repeated presses are suppressed so a mashed A does nothing in the world.
- **Edge cases:** over the weight limit gives the original message and focus stays put. After the last item is taken, focus moves to Done.

### 4.10 Inventory

- **Model:** list, three equipment slots, verbs. **Tier:** MVP. **Entry:** memory, else the first item, else Done.

Regions in LB/RB order: Items → Slots → Done.

| Node | ↑ / ↓ | ← | → |
|---|---|---|---|
| Items (scrolling list) | prev / next; scroll; edges at the ends | edge | Slots `@memory`, else Armor |
| Armor slot | edge | Items `@memory` | Item 1 |
| Item 1 slot | edge | Armor | Item 2 |
| Item 2 slot | edge | Item 1 | Done |
| Done | edge | Item 2 | edge |

**Verbs replace drag and drop.** Every verb is done through the engine's own UI, exactly as the mouse does it: its click menu (press and hold on the item with the arrow cursor) or a drag onto its slots.

| Focus | Tap A | Hold A: item wheel | X | Y |
|---|---|---|---|---|
| Armour in the list | Wear (the drag onto the Armor slot) | Look, Drop; Wear; Item 1, Item 2 | Wear | Item 2 |
| Anything else in the list | Examine (the description appears in the original info panel) | Look, Use, Unload, Drop as the engine's menu offers them for the item; Item 1, Item 2 | Item 1 (equip, load the weapon held there, put into the bag held there) | Item 2 |
| An equipment slot with an item | Examine | Look, Use, Unload, Drop as the engine's menu offers them; Take off | Take off (onto the list) | Examine |

- **Item wheel** (hold A past `hold.action_wheel_ms`; `data/wheels/item.json`): up Use, right Unload, down Drop, left Look, up-left Wear, down-left Item 1, down-right Item 2, up-right Take off. The left stick steers; letting go of A over a wedge picks, a centred release closes with nothing done (`wheel.action_stay_open`), B closes. Verbs the item does not have are dimmed, not removed. Look / Use / Unload / Drop are exactly the engine's click menu for that item (`inventoryWindowOpenContextMenu`: query `inv.menu.<verb>`) and are picked in that menu with the held pointer, so Drop on a stack gets the engine's quantity prompt. Wear / Item 1 / Item 2 / Take off are the drags X and Y make.
- **Bindings:** RS scrolls; LT/RT page. B closes the wheel if open, leaves a bag if inside one, otherwise is Done.
- **Glyphs:** the focused item or slot shows its buttons with a word each, as a small legend to its right (owner request 2026-12-21): armour "A Wear, X Wear, Y Item 2, hold A Actions"; other items "A Look, X Item 1, Y Item 2, hold A Actions"; a slot "A Look, X Take off, Y Look, hold A Actions". B on Done; RS on the scroll arrows. The wheel draws its own glyphs. `overlay.badge_labels` turns the words off (glyphs only, as before).
- **Edge cases:** opening the inventory in combat costs AP by the original rules; the screen title area shows the cost paid. Tier 2: the description follows focus after a 500 ms dwell, as BG3's tooltip does (a setting).

### 4.11 Item picker ("Use item on…")

- **Model:** scrolling focus list plus Cancel. **Tier:** MVP. **Entry:** memory (the item last used this way, if still carried), else the first item.

| Node | ↑ / ↓ | ← / → |
|---|---|---|
| Items | prev / next; scroll; from the true end ↓: Cancel | edge |
| Cancel | ↑ Items `@memory`; ↓ edge | edge |

- A uses the item on the object the wheel was opened on. B cancels. Y examines.

### 4.12 Skilldex

- **Model:** wrapping focus list. **Tier:** MVP. **Entry:** memory (last skill used), else Sneak.
- Nodes top to bottom: Sneak, Lockpick, Steal, Traps, First Aid, Doctor, Science, Repair, Cancel. ↑/↓ wrap; ←/→ are edges.
- A picks the skill. Sneak toggles at once. The others apply to the wheel's object, or enter §4.5.
- B is Cancel. **Glyphs:** A on the focused skill button; B on Cancel.

### 4.13 Quantity prompt and explosive timer

- **Model:** one adjuster and a button row. **Tier:** MVP. **Entry:** fixed, the value.

| Node | ↑ | ↓ | ← | → |
|---|---|---|---|---|
| Value (adjuster) | edge | Done | −1 | +1 |
| All (where the original has it) | Value | edge | edge | Done |
| Done | Value | edge | All | Cancel |
| Cancel | Value | edge | Done | edge |

- **Bindings:** ←/→ change by 1 with adjuster repeat, accelerating to ×5 steps after 1.5 s. LT/RT change by 10; holding accelerates to 100. **Y is All**, X is the minimum. A accepts from anywhere except Cancel. B cancels.
- **Starting value** is set by the caller: full stack for loot, inventory drop and "Move all"; 1 for barter and steal.
- **Timer variant** (explosives): the same graph; the value is the time and the steps are the original's.
- **Glyphs:** ←/→ arrows on the +/− buttons, Y on All, A on Done, B on Cancel.

### 4.14 Pip-Boy

- **Model:** a button column and a content list. **Tier:** MVP for Status, Automaps and Rest (resting and reading quest state matter); Archives is MVP by the same graph.
- **Entry:** memory, else Status. Opened through "Rest" in the shortcuts wheel, it enters on the rest list.

Regions in LB/RB order: Buttons → Content.

| Node | ↑ | ↓ | ← | → |
|---|---|---|---|---|
| Alarm clock (rest) | edge | Status | edge | Content `@memory` |
| Status | Alarm clock | Automaps | edge | Content `@memory` |
| Automaps | Status | Archives | edge | Content `@memory` |
| Archives | Automaps | Close | edge | Content `@memory` |
| Close | Archives | edge | edge | Content `@memory` |
| Content lines [1–n] (quests, places, holodisks, maps, rest durations, Back / More / Done lines) | prev; from first: edge | next; from last: edge | Buttons `@memory` | edge |

When the content area has no selectable line, → from the buttons is an edge.

- **Bindings:** A activates the focused button or line. **Y opens the rest list** from anywhere in the Pip-Boy. LT/RT are the original's Back / More on multi-page text. B goes up one level inside a section (the page's Back line when there is one), and closes the Pip-Boy from a section's top level.
- **Automap viewing:** choosing a place and then a level shows its map. The map view has nothing to select; B returns to the list.
- **Rest:** the list remembers the last choice (usually "until healed"). While resting, B interrupts, as a click does in the original.
- **Glyphs:** Y on the alarm clock, B on Close, A beside the focused line.

### 4.15 Automap (shortcuts wheel)

- **Model:** button row. **Tier:** MVP. **Entry:** memory, else Cancel.
- Nodes left to right: Scanner, the detail switch, Cancel. ←/→ move; ↑/↓ are edges. A activates. B closes.
- The screen opens from the shortcuts wheel (hold Menu, Automap wedge), not from View. B closes it.

### 4.16 World map

- **Model:** the party is steered directly; known places are chosen by stepping or from the location list. **There is no marker.** **Tier:** MVP. **Entry:** fixed: no place chosen, map centred on the party.

| Input | Action |
|---|---|
| LS | **Steer the party.** Hold a direction to travel that way; let go to stop. It works over unexplored squares too. It is built like stick-walk: a destination is re-issued a short way ahead in the stick's direction |
| D-pad ← / → | Previous / next **known place**, nearest to the party first. The chosen place's circle is highlighted and named, and its list button is highlighted too |
| D-pad ↑ / ↓ | Step through the **location list** in list order; the list scrolls. After the last location comes the Town/World button, which A then activates |
| A | With a place chosen: travel there; the game walks the route. With no place chosen and the party on a location: enter it ("A Enter <place>"). While travelling to a chosen place: stop |
| X | Town/World |
| LT + RS | Scroll the map |
| LT tap | Centre the map on the party |
| B | Stop travelling. Otherwise clear the chosen place |
| RS alone, LB, RB | Nothing. Browsing and the action wheel are not offered here: stepping and the list already reach every place |

| Node (D-pad chain) | ↑ | ↓ | ← / → |
|---|---|---|---|
| Location buttons [1–n] (scrolling list) | prev; from the first: edge | next; from the last: Town/World | previous / next known place |
| Town/World | Locations `@memory` | edge | edge |

- **Free travel to any point** is steering. It replaces clicking on an empty or unexplored square.
- **Settling.** When the party stops within a known place's circle it settles onto it, so entering never needs exact steering.
- **Cruise** (tier 2): pressing A while steering keeps the heading without holding the stick; any stick movement, A or B ends it. For long trips into the unknown.
- **Glyphs:** X on the Town/World button, D-pad ↑/↓ at the list's scroll arrows, the A badge and name on the chosen place.
- **Mechanical risk.** Steering sits on the game's click-to-travel, as stick-walk sits on click-to-move. Agents check the same mechanical properties (no stuck state, never off the map, stops on release). If it cannot be made to work, the contingent replacement is a destination chosen by map square with the left stick, snapped to the squares the map already shows; it is on the list in §5.4.
- **Edge cases:**

| Case | Behaviour |
|---|---|
| Encounter prompt | A confirm box (§4.20). |
| Car | Unchanged: the original decides whether the car is used; the fuel gauge is display only. |
| Arriving at a chosen place | The place stays chosen, so the next A enters it. |
| Steering while a place is chosen | Clears the choice; the party goes where the stick says. |

### 4.17 Town map

- **Model:** focus ring over the entrances, plus the map button. **Tier:** MVP. **Entry:** memory for this town, else the first entrance.
- Entrances are placed by the game, so their neighbours are computed: each direction goes to the nearest entrance in that direction; if there is none, to the next entrance in the original's numbering. Repeated presses in any one direction therefore visit every entrance.
- The Town/World button is the ↓ neighbour of the lowest entrance and the → neighbour of the rightmost; its ↑ returns to the remembered entrance.
- A enters. B, or X, returns to the world map.
- **Glyphs:** A on the focused entrance's label; X on the Town/World button.

### 4.18 Elevator

- **Model:** wrapping focus list of floor buttons. **Tier:** MVP. **Entry:** rule: the first floor that is not the current one.
- ↑/↓ move between floors and wrap; ←/→ are edges. A goes. B leaves the panel without travelling if the original allows it; if it does not, B is a declared edge and nothing wears a B badge.

### 4.19 Options, preferences, save and load

**4.19.1 Options menu.** **Model:** wrapping focus list. **Tier:** MVP. **Entry:** fixed, Save Game.

- Nodes top to bottom: Save Game, Load Game, Preferences, Exit Game, Done. ↑/↓ wrap; ←/→ are edges.
- **Y opens Controller settings** (§7), drawn by the library. A "Controller" tag with the Y badge is drawn directly under the panel so it reads as one more entry.
- B or Menu is Done. Exit Game asks its confirm box with focus on No.

**4.19.2 Preferences.** **Model:** three columns of adjusters and a button row. **Tier:** MVP graph (changing combat speed or difficulty must not need a mouse).

Regions in LB/RB order: Left column (five knobs: game difficulty, combat difficulty, violence, target highlight, combat looks) → Middle column (six switches: combat messages, taunts, language filter, running, subtitles, item highlight) → Right column (combat speed, the "affect player speed" box, text delay, four volumes, brightness, mouse sensitivity) → Buttons.

| Node | ↑ | ↓ | ← | → |
|---|---|---|---|---|
| Any control in a column | prev; from the top: edge | next; from the bottom: Buttons `@memory` | previous position / lower | next position / higher |
| "Affect player speed" box | Combat speed | Text delay | off | on (A toggles too) |
| Default | column `@memory` | edge | edge | Done |
| Done | column `@memory` | edge | Default | Cancel |
| Cancel | column `@memory` | edge | Done | edge |

- Sliders move a tenth of their range per step. Menu is Done. B is Cancel, with "Discard changes?" if anything changed. Default asks for confirmation.

**4.19.3 Save and load.** **Model:** slot list and two buttons. **Tier:** MVP.
- **Entry:** Save: memory (the slot last saved to), else the first empty slot. Load: the most recent save.

| Node | ↑ / ↓ | ← | → |
|---|---|---|---|
| Slots [1–10] | prev / next; edges at the ends | edge | Done |
| Done | edge | Slots `@memory` | Cancel |
| Cancel | edge | Done | edge |

- Focus selects the slot, so the preview follows focus. A on a slot is Done for that slot. B is Cancel.
- **Save description (popup):** a text field and Done / Cancel. The field is pre-filled: the existing description when overwriting, otherwise "<map name>, <game date and time>". **A accepts at once.** X focuses the field for a physical keyboard. Pad players get the pre-filled description as is; the automatic description is a backlog convenience, not built yet (tasks.md backlog).
- The original's up/down arrow buttons are the list's scroll controls.

### 4.20 Message and confirm boxes

- **Model:** button row. **Tier:** MVP. **Entry:** rule: the safe button for destructive questions, else the original default.
- One button: A or B presses it. Two buttons: ←/→ between them; ↑/↓ are edges; B is the negative one.
- File pickers (character files) are a scrolling list above Done / Cancel, laid out as §4.19.3. Tier 2.

### 4.21 Movies, slides, credits and the death screen

| Sequence | A | B or Menu | Notes |
|---|---|---|---|
| Movies (intro, cutscenes, Pip-Boy archive playback) | Nothing | Two-press skip (§2.2) | A never skips, so mashing through dialogue cannot eat a cutscene |
| Ending slides | Nothing | Two-press skip | Not replayable, so the guard matters most here |
| Credits | Nothing | One press exits | Replayable from the main menu |
| Death screen | Continue, after a 1 s guard | Continue, after a 1 s guard | Returns to the main menu as in the original |

Tier: MVP. No focus graph; the overlay shows only the skip prompt.

### 4.22 Screens added by this library

| Screen | Model | Tier |
|---|---|---|
| Action wheel, shortcuts wheel | §2.4, §2.5 | MVP |
| Controller settings (from Options, Y) | Wrapping focus list of adjusters and toggles; sub-pages for bindings, sticks, comfort, badges | MVP: a minimal page (glyph family, swap confirm/cancel, hold time, exploration control, rumble). T2: full remapping |
| Controls help | One section per context (contexts with identical tables share one, e.g. "Menus and screens"), generated from the live binding data, so it cannot go stale; glyphs and names are the physical inputs, so remaps and Southpaw show up. Ways in: Controller settings → "Controls help..." (Menu → Options → Y); any binding to `libscreen.open:help` (none by default); harness `open_screen help`. It lands on the section of the context it was opened from (through Options: the last play context) | MVP, built (T3.4) |
| Nearby list | §4.3 | T3 |
| Key palette | §3.9 | T2 |

### 4.23 On-screen keyboard: dropped (owner, 2026-12-19)

There is no on-screen keyboard. Text entry is A on a text field, which focuses or clicks it; the player types custom text on a physical keyboard. Every prompt has an acceptable default (§5.3), so a pad-only player is never blocked.

---

## 5. Every-interaction coverage

Every way the original games use the mouse, and its gamepad path. No row relies on a pointer. "T2" marks paths that arrive after MVP; until then the row's MVP path is stated.

### 5.1 World

| Original mouse interaction | Gamepad path |
|---|---|
| Click a hex to walk there | Walk with LS |
| Shift-click to run | Push the stick past 0.75; *Always run* option, or the game's Running preference (`walk.run_source`: with it on, a push past 0.35 runs and a light push walks, as Shift-click walks) |
| Walk to one exact hex | Hold Y to enter combat mode, choose the destination hex, A; hold Y to leave |
| Click an object for its default action | Walk up to it (automatic focus), or step to it with D-pad ←/→, or point the right stick at it; then A |
| Hold-click for the action menu | Hold A (left stick steers) or hold RB (right stick steers): action wheel |
| Hover to read a name | The focus tag shows it |
| Binoculars / Look | Y, or the action wheel's ← wedge |
| Reach an item under a critter, on a shelf, behind a wall, wall-mounted | D-pad ←/→ step through every thing on screen. While browsing, things in one direction own neighbouring slices, the nearest in the middle. Candidates come from the object list, not pixels |
| Find tiny ground items by pixel hunting | Hold LT: every interactable is outlined and named |
| Use an item on an object | Hold A → "Use item on…" → item picker (§4.11). Or equip it, RT, choose the target (§4.5) |
| Use a skill on an object or person | Hold A ↓ "Use skill on…" → Skilldex. Or Skilldex from the shortcuts wheel, pick the skill, choose the target (§4.5) |
| Use an item or skill on yourself | "Self" is the first target in §4.5. Or hold A with no focus for the wheel on yourself |
| Rotate the character | Hold A with no focus, up-left |
| Push a critter (Fallout 2) | Hold A on them, up-right |
| Pick up, open, search, climb, pull a lever | A on the focus |
| Walk onto an exit grid | Walk into it; or focus it and A ("Leave to…") |
| Right-click to cycle cursor modes | Not needed: there are no cursor modes. A moves or interacts, RT attacks |
| Edge-scroll or arrow keys to pan | Hold LT, right stick |
| Home to centre | Tap LT; it also happens by itself when the character next moves |
| Scroll the message window | T2: hold View, then D-pad or RS. Until then the window shows its latest lines only |
| Interface bar: INV | View (or the shortcuts wheel ↑) |
| Interface bar: Options | Menu |
| Interface bar: Skilldex | Shortcuts wheel ↗; or hold A ↓ on a thing |
| Interface bar: MAP | Shortcuts wheel ↘ |
| Interface bar: CHA, PIP | Shortcuts wheel ↖ and → |
| Interface bar: swap hands | D-pad ↑ |
| Interface bar: click the item button | RT |
| Interface bar: right-click the item button (mode) | D-pad ↓ |
| Reload (mode cycle to Reload, click) | X |
| Start combat (A key or combat button) | Hold Y in exploration; or tap RT with a weapon ready (the item button) |
| Sneak | Hold D-pad ↓; or Skilldex |
| Rest | Shortcuts wheel ↓; or Pip-Boy, Y |
| Quick save / quick load (F6 / F7) | Shortcuts wheel ← / down-left |
| Pause | Menu (Options pauses) |

### 5.2 Combat

| Original mouse interaction | Gamepad path |
|---|---|
| Hover a hex to see the AP cost, click to move | LS chooses the destination hex, which shows the cost (T2: and the path); A walks |
| Click a critter with the crosshair | D-pad ←/→, or point the right stick, to choose; RT attacks |
| Hover a critter for the hit chance | Target panel |
| Target something that is not a hostile (neutral, party member, door) | Step past the last hostile with D-pad →, or point the right stick; RT (with the non-hostile prompt) on a critter. Doors are not attacked with the pad (the native crosshair click can still) |
| Aimed shot: cycle to an aimed mode, click, pick a body part | Hold RT, pick the part (§4.6) |
| Change fire mode | D-pad ↓ |
| Throw a grenade, spear or rock at a critter | Select the target, RT, in the weapon's throw mode |
| Throw or fire at an empty hex | Only if the engine allows it (Fallout 2 CE does not): "Ground" in the target list, meaning the destination hex (§4.4, tier 3) |
| Use a hand item (stimpak, tool) on self or another | RT, then §4.5 with Self first |
| Use a skill in combat | Skilldex from the shortcuts wheel, then §4.5; or hold A ↓ on the target |
| Open a door, loot a corpse mid-fight | Step or point to it, then A or hold A |
| End turn / end combat buttons | Hold Y |
| Open inventory | View |

### 5.3 Screens

| Original mouse interaction | Gamepad path |
|---|---|
| Click any button on any mapped screen | Focus graph (§4), A; most also have a direct badge |
| Hover a dialogue reply, click it | Focus list, A |
| Click the reply text's scroll areas | RS, LT/RT |
| Drag an item to a hand or armour slot | A (Equip / Wear), or X menu → Equip in Item 1 / Item 2 |
| Drag an item out of a slot | A (Unequip) |
| Drag ammunition onto a weapon | A or X menu → Load into… |
| Drag an item into a bag; open a bag | X menu → Put item in…; A (Open) |
| Inventory action menu: use, drop, unload, look | X menu; Y for Look |
| Drag between loot or barter panels | A moves the item across; X menu for whole stacks |
| Type or click a quantity | Adjuster with ±1, ±10, All, minimum (§4.13) |
| Set an explosive's timer | Same adjuster |
| Click scroll arrows | Lists scroll with focus; RS; LT/RT |
| Click a stat, skill or trait to read about it | Focus it; the info card follows focus |
| Click + / − on SPECIAL or the skill slider | ←/→ on the focused row |
| Click a perk, then Done | A on the perk, A on Done |
| Click Pip-Boy text lines (quests, holodisks, maps, rest durations) | Content list, A |
| Look at an automap in the Pip-Boy | Automaps → place → level; B returns |
| Click the Pip-Boy's Back / More | LT/RT; B for Back |
| Drag a preferences slider, click a knob position | ←/→ on the focused control |
| Click a save slot, type a description | Slot list, A; the description is pre-filled; X to focus the field for a physical keyboard |
| Type a character name | Default name; or a physical keyboard |
| Click anywhere on the world map to travel | Steer the party there with LS (§4.16) |
| Click a town circle or a town button | D-pad ←/→ or the location list choose it, A travels |
| Click the party marker to enter a place | A, with no other place chosen and the party on a location |
| Click while travelling to stop | A or B |
| Click a town-map entrance | Focus ring, A |
| Click an elevator floor | Focus list, A |
| Click or press a key to skip a movie | B or Menu twice |
| Click through the death screen | A, B or Menu |
| Type a keyword in Fallout 1's "Tell me about" | T3: physical keyboard only. Optional content |
| Press F1 for the original help image | Controller settings → "Original help screen" (T3) |
| Any button on an unmapped mod screen | Geometric focus (§3.9, rung 1) |
| Any hotkey on a mod screen without buttons | Key equivalents (rung 2); T2 key palette for arbitrary keys |
| A mod screen that reads raw mouse positions only | Cell grid (rung 3): step to a cell, A clicks its centre |

No row needs a pointer. The cell grid is coarse, so a mod screen that depends on it is a candidate for a proper graph; neither original game has such a screen.

### 5.4 Audits: what names a place, and stick clicks

**Anything that names a place instead of a thing.** These are the only spots where the design comes near a pointer. Each is listed so that none is kept silently; they are an owner question to decide in batch 4 (§9, C).

| Where | What it is | Why it is not a cursor | Alternative that avoids it | Recommendation |
|---|---|---|---|---|
| Combat: destination hex (§4.4) | The left stick moves a hex selector | Snaps to hexes; fenced into the hexes the character can reach; never selects a thing; answers only "walk where?" | *Approach* on the action wheel (tier 2) covers walking up to a target. Walking directly by stick was rejected: it spends AP with no undo | **Keep.** Some way to name a hex is part of the game's rules |
| Combat: "Ground" target (§4.4, tier 3, unverified) | Reuses the destination hex as a target for thrown weapons | Appears only if the engine accepts hex targets | None | Build only if the engine allows it and the owner wants it |
| World map (§4.16) | Nothing: steering and stepping, no marker | — | — | If steering cannot be made to work: a destination chosen by map square (snapped). The owner is told before that is built |
| Unmapped mod screens (§3.9, last rung) | A 48 px cell grid stepped with the D-pad; A clicks the cell | A coarse grid, not a pointer; appears only on mod screens that have no buttons and read raw mouse positions | Hand-made data for that mod's screen | **Keep as the last resort**, tier 2 |
| Use-on and attack targeting (§4.4, §4.5) | Nothing: lists only | — | — | — |

**Stick clicks.** Rule (§2.2): a stick's click is never used while that stick is steering something.

| Context | Left stick steers | Right stick steers | L3 | R3 |
|---|---|---|---|---|
| Exploration, combat, targeting | The character or the destination hex; the camera while LT is held | Browsing; the action wheel while RB is held | Unbound; cannot be bound | Unbound; cannot be bound with the default stick roles (a layer that sets the right stick `off` may bind it) |
| Action and shortcuts wheels | The wheel (while the button is held) | The wheel (once the button is released) | Unbound | Unbound |
| Every menu and screen (§4), the fallback ladder | The focus | Scrolling | Unbound; cannot be bound | Unbound; cannot be bound |
| World map | The party | The map, with LT | Unbound; cannot be bound | Unbound; cannot be bound |
| Movies, slides, death screen | Nothing | Nothing | Unbound | Unbound |

No default binding uses a stick click in any context, and the remapping screen and the validator refuse one where the table says "cannot be bound".

---

## 6. Glyph badges

### 6.1 Badges on the original layout

The original UI was drawn for 640×480, so badges are small and exact. All sizes below are in 640×480 logical pixels; the overlay scales them with the game image and rasterises glyphs at the output resolution, so they stay sharp on a Deck or a 4K screen.

| Property | Value |
|---|---|
| Badge size | 11×11 px for face buttons and D-pad directions; 15×9 px for bumpers, triggers, View and Menu |
| Outline | 1 px dark rim on every badge, so it reads on any art |
| Stick directions | The stick's letter (L or R) beside a short arrow ("L↑", "←L", "L→"), so the left and right sticks' directions differ; drawn on the 640×480 pixel grid so both stay crisp at 1x |
| Hold marker | A small arc under the badge means "hold"; the arc fills as a progress ring for hold-to-confirm |
| Focus frame | 2 px amber frame around the focused element's own rectangle, with a 1 px dark outer rim |

Placement rules, by the kind of original control:

| Original control | Badge placement |
|---|---|
| Small round red button with a text label beside it (main menu, Options, Done / Cancel, Barter, Take All) | **On the red button itself**, covering its cap. The round button already looks like a face button, and its label stays untouched |
| Large plaque buttons on the interface bar (INV, MAP, CHA, PIP, Skilldex, swap hands, combat buttons) | Top-left corner, overlapping the plaque by 2 px |
| Active item button | RT at its top-right corner, D-pad ↓ beside the mode text, X beside the ammo bar |
| Rows in lists (items, replies, save slots, Pip-Boy lines, skills) | A at the left outer edge of the **focused** row only |
| Adjusters (SPECIAL +/−, quantity +/−, sliders, knobs) | ← and → arrow badges on the +/− buttons, or at the two ends of a slider, on the focused control |
| Scroll arrow pairs | One RS badge between the two arrows |
| Tabs and regions | LB and RB badges at the two ends of the tab row; where a screen has regions but no tab row, no badge |
| World objects | The focused object always has its outline and a **name label** above it, with **[A] <verb>** beside it ("Door [A] Use"). Nothing else: no LB, LT, D-pad or hold-A badge anywhere in the world. Target panel in combat: RT, hit chance, AP |
| Browsing (LB) | Nothing extra is drawn. The normal outline and name label move to the thing the stick points at. No ring, beam or markers |
| Stepping (D-pad ←/→) | The normal outline and name label, plus the place in the list ("3 / 7") beside the name for 2 s |
| Action wheel (hold A or RB), shortcuts wheel | The only drawn wheels: eight wedges with the engine's icon and a word each, the name and the opening button's glyph in the centre, the highlighted wedge in amber wearing the glyph of the button that picks it (the held A or RB while held, else A), dimmed wedges for verbs that do not apply. No text line |
| Look-around (LT held) | Every candidate gets a faint outline and a small name label; only the focused one has its full label with "[A] <verb>". An edge arrow marks the character when off screen |
| The destination hex | A small tag below it: A and "Walk 3 AP" |
| Path line (combat T2) | A 2 px amber line with a dark rim through the hex centres of the planned path, ending at the destination |

Rules:

- **Always-on badges** mark buttons with their own shortcut, which work from anywhere on the screen (X on Take All or Barter, Y on Review, Menu on Offer, B on Cancel / Done / Back, Y on the Pip-Boy clock, everything on the interface bar). They come from the screen graph's bindings, and the validator requires them (`shortcut_badge`) and checks they overlap no other control (`badge_overlap`). A focused button that also wears an always-on badge shows A beside it. The interface bar's Skilldex, MAP, CHA and PIP buttons carry the Menu badge with the hold arc and a small arrow for their wedge's direction; INV carries View.
- **Focus badges** (A, and X / Y where the focused element has them and no button wears them permanently) appear only on the focused element, so a list is not wallpapered with A glyphs.
- Disabled elements show no badge.
- A badge never covers a number or a text label. Where the default anchor would, the screen data moves it.
- Every node in every graph declares its anchor, or declares "none" with a reason; the validator enforces it (§3.8).

### 6.2 No hint bar (owner decision, 2026-12-19)

The owner rejected the hint bar: "there's not supposed to be a list of button bindings, but glyphs next to focused gui options". Hints are glyph badges only:

1. **Menus and screens.** A glyph next to the focused button (A). Every button with its own direct shortcut always wears its glyph: Y Review, X Barter, B Cancel / Done / Back. The screen graph's bindings say which (§6.1).
2. **World.** Beside the focused thing's name label: A and its verb ("Door [A] Use"). Nothing else: no LB, LT, D-pad or hold-A hints, whether the focus came from the automatic focus, stepping, LB browse or LT Survey (only the focused thing gets the verb).
3. **Wheels.** The highlighted wedge wears the glyph of the button that picks it (let go of A or RB while held, else A); the centre keeps the opening button's glyph. No text line.
4. **Toasts** stay (§6.3).
5. **Screens without a graph** (the fallback, §3.9): a glyph on the focused control or cell, no line of key bindings.

There is no peek, no first-run coach, no verbosity setting and no margin rail. View is unbound in menus. *Large badges* (§7) doubles the badges and enlarges toasts.

### 6.3 Toasts

Short text over the world view for state changes the original shows poorly or not at all: fire mode ("BURST"), active hand item, "Quick saved", "Sneaking", "Nothing nearby", AP shortfalls, "Controller disconnected", "Controller not recognised: add it to gamecontrollerdb.txt" (§6.4), "Settings not saved: can't write fallout-gamepad-tuning.json" when Controller settings could not be saved on Done (only shown for a real change, since Done skips the write when nothing changed; the page has closed, so its status line can't say it; the values still apply for the session), and the text of a modal box the pad path skips (the character editor's skill refusal reason, §4.2.3; `overlay.host_notices`). One line, 1.5 s, never over the interface bar. No toast ever needs a button press.

### 6.4 Device detection and glyph family

| Rule | Behaviour |
|---|---|
| Input mode | **Per event.** Any pad input switches to gamepad mode: badges and the focus frame appear. Physical mouse movement beyond 3 px, a mouse click or a key press switches to mouse/keyboard mode: all of it fades after 1.5 s and the game looks original. Nothing needs restarting or a settings change |
| Drift | Stick input below the deadzone never switches modes |
| Glyph family | Follows the pad that produced the most recent input: Xbox, PlayStation, Nintendo, Steam Deck, generic |
| Override | Setting *Glyphs: Auto / Xbox / PlayStation / Nintendo / Steam Deck / Generic*. Needed because Steam Input presents every pad as an Xbox pad |
| Steam Deck | Detected by the Deck's own controller identity, or by the `SteamDeck=1` environment variable when Steam Input hides the hardware (to be verified on a Deck) |
| Several pads | Single-player: all pads feed one input state; glyphs follow the last used |
| Disconnect | Every held input is released, wheels and holds cancel, a toast says "Controller disconnected". The game is not paused (Options is one press away once a pad returns) |
| Focus loss | Same release; the sticks must return to neutral before they count again (after a disconnect too, once the pad is back). Pad input is ignored while the window is unfocused |
| Unrecognised pad | A joystick neither SDL nor the bundled SDL_GameControllerDB (`gamecontrollerdb.bundled.txt` next to the executable, used only for pads nothing else maps) has a mapping for does nothing, so it is announced instead: a toast "Controller not recognised: add it to gamecontrollerdb.txt", once per pad per session, at the first menu or world screen (not during movies), plus a log line with its name, VID:PID and GUID. `gamecontrollerdb.txt` is read at start-up from the executable's folder, then the game folder, then the user dir (`FGP_USER_DIR`); later lines win. `SDL_GAMECONTROLLERCONFIG` beats all of them (architecture §3.1). Wheels, flight sticks and similar devices are only logged |

### 6.5 Steam Input on a desktop

*The double-input notice and flap detector are dropped (owner, 2026-12-19); the advice below stays as plain documentation.*

**The problem.** When Steam is running in the background and the game was started outside Steam, Steam treats the game as "the desktop" and applies its **desktop layout** to the pad. The pad then also sends mouse movement and key presses: typically the right stick moves the mouse pointer and some buttons send Enter, Escape or clicks. The game receives every input twice in two forms. Symptoms are the UI flickering between gamepad and mouse mode, the camera stick dragging a pointer around, and buttons doing two things.

**What we tell users**, in the README, the Controls help page and a one-time in-game notice:

> **Using Steam with this game**
> 1. Best: add the game to Steam (*Add a Non-Steam Game*) and start it from Steam. Steam then uses a game layout, not the desktop one. Keep the layout on the plain "Gamepad" template.
> 2. Or: in Steam, open *Settings → Controller* and disable the desktop layout for your controller, or switch off Steam Input for that controller type. (Menu names vary between Steam versions.)
> 3. Or: quit Steam before playing.
>
> If your stick moves a mouse pointer or the button badges flicker, this is the cause.

**What the library does.**

| Tier | Behaviour |
|---|---|
| MVP | **Flap detector.** If the input mode flips between pad and mouse six or more times within 2 s while a stick is deflected, show the notice above once per session (with "Don't show again") and log it. This needs no knowledge of Steam |
| MVP | **Stay in gamepad mode under double input.** Mouse movement that arrives only while a pad stick is deflected does not switch the input mode. Pad players keep their badges even if they never fix the Steam setting |
| T2 | **Startup check.** If a Steam process is running, the game was not launched by Steam (no Steam launch variables in the environment) and a pad is attached, show the notice once before the first flap |
| T2 | **Duplicate key suppression.** An Enter or Escape key event arriving within 30 ms of an A or B press is treated as the desktop layout's echo and dropped while in gamepad mode |

These are behaviours to verify on real hardware during the first device test; the detection details belong to the architecture.

### 6.6 Steam Deck

- Started from Gaming Mode, the game always has a Steam layout. Recommended template: **Gamepad with Mouse Trackpad**. The right trackpad is then an ordinary mouse, which the game treats as physical mouse input (§6.4): touching it fades the pad UI, and any button brings it back.
- **Back buttons** are unbound by default. Suggested optional bindings, shown in Controller settings when a Deck is detected: L4 Quick save, L5 Quick load (still asks), R4 Pip-Boy, R5 Character. Nothing in the design depends on them.
- **Touchscreen** taps are mouse clicks and need nothing from us.
- **Readability.** At 1280×800 a 640×480 image is scaled 1.67×, so an 11 px badge is about 2.2 mm on the Deck's screen, and the game font's capitals about 1.6 mm. That is the same size as the game's own text. A *Large badges* setting doubles the badges for players who want it.
- The system keyboard (Steam + X) keeps working for players who want to type custom text.

---

## 7. Accessibility and comfort

Everything here lives in Controller settings (Options, Y) and is stored in the user file described in `architecture.md` §3.9. Defaults for anything that affects feel (speeds, curves, thresholds, hold times, repeat rates) are starting values; the owner sets them by playing (§8.2).

| Area | Setting | Default | Range / notes |
|---|---|---|---|
| **Remapping** | Rebind any action in any context | — | T2 screen; MVP by editing the user file. Conflicts are shown and must be resolved before leaving. *Reset to defaults* per context. Confirm, Back and Options cannot be left unbound |
| | Swap confirm / cancel | Off | Positional A/B swap, glyphs follow |
| | Presets | Default | Default, Southpaw (below) |
| **Left-handed** | Southpaw | Off | A full mirror of the two-handed controls: walking, the destination hex and the camera pan (hold the mirrored LT, i.e. RT) on RS; browsing and scrolling on LS, the action wheel on hold LB (the mirrored RB); bumpers and triggers swap sides. The stick-click rule (§2.2) follows the swap |
| | Mirror bumpers | Off | LB↔RB, independent of Southpaw |
| **Browse** | LB | Hold | Or toggle: a press starts it, a second press keeps the highlighted thing, B cancels |
| | Selection tuning | §4.3 defaults | Near radius, direction tolerance and slice width are exposed as three sliders; the rest stay in the config file |
| | Mirror D-pad and face buttons | Off | For one-sided reach |
| **Sticks** | Inner deadzone, per stick | 0.15 | 0.05–0.40, wheel. A live test picture shows raw and filtered input, so drift is visible |
| | Outer deadzone | 0.97 | 0.80–1.00, for worn sticks that no longer reach the edge |
| | Destination step rate (combat) | 12 hexes/s at full push | 4–20 |
| | Stick response curve, one for both sticks (`stick.curve`; the old per-stick keys `stick.l.curve` / `stick.r.curve` are read as aliases, the left one winning when a file has both) | 1.0 (linear) | 1.0–3.0; applies to every stick use; thresholds are judged on the curved value |
| | Camera pan speed (LT + LS) | 1.0 | 0.4–2.5 |
| | Run threshold | 0.75 | 0.4–0.95; *Always run* on/off; or the game's Running preference (`walk.run_source`: `deflection` / `game_pref`); with `game_pref` and the preference on, `walk.pref_run_on` 0.35 (0–0.95) and `walk.pref_run_off` 0.25 (0 = always run) |
| | Seamless re-issue (`walk.seamless`) | On | On: a re-issue while walking continues the running walk cycle in place (no standing frame between hexes; needs the host's `move.seamless`). Off: the plain stop-and-start. Default on by owner decision (F2) |
| | Invert camera X / Y | Off | |
| **Triggers** | Engage / release threshold | 0.35 / 0.20 | For hair triggers and digital triggers |
| **Hold versus toggle** | Wheels | Hold (§2.4) | Or toggle: a hold only opens the wheel; A picks, B closes |
| | Camera hold (LT) | Hold | Or toggle: a tap of LT enters camera mode, another leaves it, and a double tap recentres |
| | End turn | Hold 400 ms | Or tap with a confirm box, or plain tap |
| | Aimed shot on hold RT | On | Off: aim through the fire mode cycle, as in the original |
| | Sneak | Hold D-pad ↓ | Or Skilldex only |
| | Hold time (all holds) | 1.0× | 0.5×–2.0× |
| **Timing** | Navigation repeat delay / rate | 350 / 120 ms | Rate can be set to "off" for players who trigger repeats by accident |
| | Dialogue guard | 350 ms | 0–800 ms |
| | Movie skip | Two presses | Or hold 800 ms |
| **Stick clicks** | L3, R3 | Unbound | L3 cannot be bound: the left stick always steers something (§2.2). R3 may be bound in the world only (quick save, Pip-Boy, Character, the tier 3 Nearby list) and is ignored while the right stick is in use |
| **Safety prompts** | Attack non-hostile, quick load, discard changes | On | Each can be turned off |
| **Vision** | Focus frame | Amber, 2 px | High contrast: white with a black rim, 3 px |
| | Large badges | Off | 2× badges, larger toasts |
| | Target marking | Colour and shape | Hostile: red, corner brackets. Neutral: yellow, round brackets. Party: green, underline. Never colour alone |
| | Toast duration | 1.5 s | 1–5 s |
| **Rumble** | Strength | 50% | 0–100%; 0 disables |
| | Events | See below | Each can be switched off |
| **Camera** | Follow the player while walking | On | Off for players who get motion discomfort from scrolling; the camera then moves only with LT |
| | Return after looking around | On the next step | Or "only on tap LT" |
| | Ease time | 400 ms | 0 (cut) – 1000 ms |
| | Recentre on turn start | On | |

**Rumble events.** All are short and low; none carries information that is not also on screen.

| Event | Pattern |
|---|---|
| Combat starts | One 80 ms pulse, low motor |
| Player takes damage | 60–150 ms, scaled by the share of hit points lost |
| Player scores a critical hit | 60 ms, high motor |
| Hold-to-confirm completes | 30 ms tick |
| Declared edge, refused action | 20 ms tick (off by default) |
| Quick save done, quick load done | 40 ms |

**One-handed and limited-mobility play.** Every menu is fully usable with the D-pad and A/B alone. In the world, the toggles for the wheels, the camera and browsing remove every hold, and D-pad stepping reaches every thing without the right stick. Triggers can be remapped to face buttons.

---

## 8. Playtest plan

### 8.1 Instrumentation

*Telemetry and these metrics are dropped (owner, 2026-12-19); the table is kept as history, nothing is built.*

Local, opt-in, JSONL (`architecture.md` §3.10). Nothing leaves the machine. These are measurements. The "Signals" column says what a number may point to; it is not a verdict (§8.2). Per screen and per context:

| Metric | Definition | Signals |
|---|---|---|
| **Pointer-fallback rate** | Physical mouse, trackpad, touch or keyboard events while in gamepad mode ÷ all activations, per screen. With no virtual cursor, this is the "gave up on the pad" measure | A screen the graph serves badly |
| **Fallback-ladder rate** | Activations made through §3.9 ÷ all activations, per screen signature and per rung | Unmapped screens; rung 3 use marks the worst ones |
| Bump rate | `nav.bump` per node and direction ÷ focus moves | Missing neighbours |
| Path efficiency | Presses used to reach the activated node ÷ shortest path in the graph | Confusing layouts, bad entry nodes |
| Regret rate | Actions followed within 1.5 s by B, a re-open, or the opposite action | Wrong focus picks, mis-presses |
| Focus source | Share of A presses made on an automatic, a stepped and a browsed focus | Which way of choosing carries the load |
| Steps per choice | D-pad presses between the first step and A; wraps per choice | Stepping order unhelpful; too many candidates |
| Browsing | Holds per minute; time held; highlight changes per hold; releases at centre; time on "Nothing that way"; pages used | Reach radius, direction tolerance, slice width |
| Wheel use | Which stick steered; one-motion against two-step picks; time open; picks followed by B | Whether the either-stick wheel is right (§2.4) |
| Re-choose rate | A choice followed by another within 1 s, or by B | The first choice was wrong |
| Unprompted focus changes | Focus changes with no D-pad, bumper or walking input | Must be zero; anything else is flicker |
| Press-guard hits | A presses redirected by the press guard | Automatic focus switching too eager |
| Camera use | LT holds per minute, pan distance, taps; time with the character off screen | Whether auto-follow shows enough; lost players |
| Stuck time | Stick deflected with no movement for more than 1 s ÷ exploration time | Walk blocked by geometry or by a defect |
| Hold aborts | Holds released before completing, per action | Thresholds too long |
| Accidental opens | Wheels closed with B within 600 ms of opening, or left open untouched for 3 s | Hold threshold too short; the stay-open rule gets in the way |
| Guard hits | A presses swallowed by the dialogue guard | Guard too long or too short |
| Unintended exits | Map left and re-entered within 10 s | Report to the owner (guard declined 2026-12-19; owner may revisit) |
| Mode flaps | Pad↔mouse switches per minute | Steam Input trouble |
| Soft locks | Recovery chord uses; sessions ended by killing the game | Hard failures |
| Task time | Wall time per scripted task | Compared with a mouse baseline by the same player |

### 8.2 Who verifies and who decides

**Agents do not judge how the controls feel.** They cannot hold the pad, and the owner has reserved that judgement. The split is:

| | Agents (through the harness and the validator) | The owner (by playing on a real pad) |
|---|---|---|
| Kind of question | Objective and mechanical: does it work, is anything unreachable, does anything break | Is it good: does it feel right, is it comfortable, is it what was meant |
| Examples | No crash; never leaves the map; path requests succeed; no stuck states; overshoot in hexes; frame-time hitches; every graph node reachable; every candidate reachable by stepping; no action without its second step | Held-selection and stepping values; stick speeds and curves; hold times; repeat rates; badge size; rumble |
| Output | Pass or fail on the mechanical gates (§8.6), plus **measurements presented as data** | The decision, and the values |
| Forbidden | Verdicts such as "feels good", "responsive enough", "passes" on anything in the right-hand column; changing a feel default because a number looked better | — |

What agents owe the owner for every feel parameter:

1. It is a named value in the tunables file, with a range, never a constant in code.
2. It reloads when the file changes and appears on the *Tuning* page of Controller settings, so it can be changed mid-game.
3. The measurements that relate to it (§8.1) are summarised per session in a short report, next to the values that were active.

The numbers in this document for such parameters are starting values so that the first build is playable. The owner's values replace them.

### 8.3 Tasks

These are played by the owner, and by anyone the owner invites. Each player first does the list with a mouse (baseline), then with a pad, on a different save so memory does not help. Tasks are read one at a time with no instructions on controls, which tests the "no manual" claim.

Agents use the same list differently: each task also gets a harness script that performs it with pad input only. A script that completes proves the task is **possible** on a pad. It says nothing about whether it is pleasant.

| # | Task | Exercises |
|---|---|---|
| 1 | Start a new game with a custom character: change three stats, tag three skills, pick a trait, name the character | Editor graph, adjusters, keyboard |
| 2 | Walk across a town map through two doors to a named NPC and talk | Walk, automatic focus, doors |
| 3 | Open a specific locker in a row of lockers and take everything | Choosing among neighbours (stepping, or LB and pointing), loot, Take All |
| 4 | Pick up a small item lying under a standing NPC | Stacked interactables |
| 5 | Pick a lock, fail, try again | Wheel → Skilldex, repeat |
| 6 | Use an item from the pack on a world object | Wheel → item picker |
| 7 | Heal yourself with First Aid, then heal a companion | Self-first targeting |
| 8 | Fight three enemies: move behind cover, shoot, reload, switch to burst, aimed shot to the eyes, end each turn | Combat set |
| 9 | Throw a grenade at a group | Throw mode, targeting |
| 10 | Equip armour, move the weapon to the other hand, load different ammunition, use a drug, drop five of a stack | Inventory verbs, quantity |
| 11 | Sell three items and buy ammunition with exact change | Barter, quantity |
| 12 | Steal an item and plant another | Steal variant |
| 13 | Set an explosive for 30 seconds, drop it, get clear | Timer, drop, walking under time pressure |
| 14 | Rest until healed; read a quest entry; view another level's automap | Pip-Boy |
| 15 | Travel to a known town; then to an empty spot two squares north of it; enter the town by a chosen entrance | World map (stepping to a place, steering), town map |
| 16 | [dropped] Ride an elevator to a chosen floor | Elevator |
| 17 | Level up: spend skill points and take a perk | In-play character screen |
| 18 | Save to a new slot with a custom description; quick save; quick load | Save/load, wheel |
| 19 | Lower the combat speed and turn subtitles on | Preferences |
| 20 | Stand on one exact marked hex | Hold Y combat mode and the destination hex |
| 21 | Without moving, look around the map to find the exit, then walk to it | LT camera, return on moving; LB (browse, paging) to choose something far away |
| 22 | While walking past a row of people, talk to one chosen beforehand without stopping first | Choosing while moving (the right stick, or stepping) |

### 8.4 Choosing things: audit and drills

Choosing the thing to act on is the centre of exploration, so it is tested in three layers. The first is mechanical and agents run it. The other two produce numbers for the owner, who tunes `ambient.*`, `cycle.*` and `select.*` by playing.

**Layer 1: automatic audit (agents).** For every scene dump (candidates with screen positions, taken by the harness on the gauntlet maps), a script replays stepping and sweeps the stick through 360° on every page of browsing, with the active values.

| Measure | Definition | Use |
|---|---|---|
| Reachable by stepping | Every candidate appears exactly once in the step order | **Gate: 100%** |
| Reachable by pointing | Every candidate in scope owns a slice of directions on some page | **Gate: 100%** |
| Highlight matches target | In replay, the thing an A press would act on is always the one outlined | **Gate: always** |
| No unprompted change | With no input, focus never changes over 60 s of a live scene; with a bumper held and the stick still, the highlight never changes | **Gate: 0 changes** |
| Nothing drawn | While browsing the overlay draws nothing but the focus highlight with its name label and "[A] <verb>" | **Gate** |
| Slice widths | Distribution of slice widths per scene; share of candidates not on the first page | Data |
| Direction error | Angle between a thing's bearing and the middle of its slice (the stick angles nearest to it); 0 means nothing moves a thing's direction. Things behind a nearer one within `select.tie_deg` are notes (D-pad steps reach them), not pointing failures | Data |
| Steps to reach | For every candidate, D-pad presses from the automatic focus | Data |

The audit reruns after any change to a value, so the owner sees at once what a new value does.

**Layer 2: drills (the owner's tuning tools).** A harness mode marks one random candidate with a flashing arrow. The player focuses it by any means and presses A; the press is intercepted, so nothing happens in the game. Five prepared scenes, twenty trials each:

| Scene | Content | Exercises |
|---|---|---|
| Sparse | A room with up to 6 interactables | Automatic focus, one or two steps |
| Row | 8 lockers or shelves side by side | Neighbouring directions, stepping order |
| Crowd | A bar or casino floor, 20 or more critters and items | Paging, near against screen selection |
| Stacked | An item under a critter, a container behind a wall, a wall switch | Things in the same direction |
| Fight | 6 hostiles: two adjacent, one distant, one partly hidden | Combat targets |

Sparse and Row are also run while walking. The drill reports, per scene, per method (automatic, stepping, browsing) and per set of values: time from the arrow appearing to A, inputs used, highlight changes, A presses on the wrong thing. Two sets of values can be compared back to back. A second drill names a verb and times the action wheel: opened with A or RB, wrong wedges, cancels.

**Layer 3: free play.** The §8.1 metrics from ordinary sessions: focus source, steps per choice, held-selection figures, re-choose rate, press-guard hits.

**Reference values.** These are this spec's suggestion of what a well-tuned build might measure. They bind nobody: the owner decides when choosing feels right, and may ignore every row.

| Measure | Reference |
|---|---|
| Automatic focus already right when A is pressed, Sparse | around 60–70% |
| Median D-pad presses to reach the target, Sparse and Fight | 1–2 |
| First highlight right with the right stick, Sparse and Row | around 80–90% |
| Mean inputs to focus the target, Crowd | about 3 |
| A on the wrong thing | 1–2% of trials |
| Re-choose rate in free play | under about 15% |

If the owner wants a place to start, the values that move the result most are, in order: near radius, direction tolerance, slice width, boundary margin.

### 8.5 Save-file gauntlets

*Dropped (owner, 2026-12-19): replaced by per-screen smoke scripts in CI-like batch (the existing `walk_graph` scripts) plus a short owner playthrough. §8.3 task scripts and the §8.6 gate runner go with it.*

Prepared saves, kept outside the repository (they are the owner's game data). Each is a 20–40 minute pad-only run with telemetry on, played by the owner or an invited player. Agents may script the same routes to check that each step is mechanically possible.

**Fallout 2**

| Save | Starts at | Must cover |
|---|---|---|
| F2-A "Trial" | New game | Character creation; Temple of Trials end to end (melee and unarmed combat, traps, the locked door, the explosive on the sealed door, the final conversation or fight); Arroyo: the elder, the well (Repair), the garden fight; world map to Klamath |
| F2-B "Trader" | Klamath, level 3–4, one companion | Barter with exact change; recruiting and party trade; rat caves (multi-enemy fight, corpse looting with next/previous container); a locked door; stealing; companion blocking a doorway (Push) |
| F2-C "City" | Vault City or New Reno, level 10–12, with the car | A crowded interior (focus under load); long skill-check dialogues; a level-up one kill away, with a perk due; car and trunk; elevators; a holodisk to read; rifle aimed shots; burst with a companion nearby; grenades |
| F2-D "Rig" | Final area, endgame gear | Computer use (Science), a key item used on scenery, the final fight, the ending slides and credits (skip guard) |

**Fallout 1 through Fallout 1in2**

| Save | Starts at | Must cover |
|---|---|---|
| F1-A "Vault Dweller" | New game | Creation or a premade; the opening cave fight; world map to Shady Sands; conversations there; buying rope; Vault 15 including **rope on the elevator shaft** (item on scenery) and ladders |
| F1-B "Hub" | Junktown or the Hub, level 5–7 | Multi-map town map entrances; shop barter with caps; a bug-planting or delivery errand (item on a person, steal/plant); a companion; a multi-floor building |
| F1-C "Glow" | Outside a late dungeon, level 12+ | Taking anti-radiation drugs first (inventory Use with its extra step); elevator shafts and elevators; a repair task on a machine; holodisks into the Pip-Boy; robot fights |
| F1-D "Countdown" | The final location, endgame gear | The long final conversation; arming the ending and **the timed escape** on foot (walking under real-time pressure, exit grids); the ending slides |

Fallout 1in2 specifics to confirm in every F1 run: both profiles' graphs match what is on screen; any screen that Fallout 1in2 lays out differently is caught by the coverage validator before the playtest, not during it.

### 8.6 Gates and sign-off

**Mechanical gates (agents).** Objective, checked by the validator and by harness scripts. A failed gate is a defect; it blocks the hand-over to the owner.

| Gate | Requirement |
|---|---|
| Validator: coverage and reachability on every shipped graph, both profiles | Pass |
| Live graph walk on every mapped screen | Every node visited, every edge behaves as declared |
| Dead corners | 0: no element the validator or the walk cannot reach |
| Fallback-ladder use on any screen of the original games | 0 |
| Task scripts (§8.3) and gauntlet scripts (§8.5) complete with pad input only | All |
| Soft locks in scripted runs (recovery chord or kill needed) | 0 |
| Harmful action from a single press (attack on a neutral, drug use, turn ended, quick load, movie skipped) | 0 in scripted negative tests |
| Stuck synthetic input after focus loss, disconnect or a context change | 0 |
| Stick-walk: crash, map-bounds violation, stuck state (§1.3, step 1) | 0 |
| Choosing things: the gates of §8.4, layer 1 | Pass |
| Stick clicks: no binding, default or remapped, uses a stick's click where that stick steers (§5.4) | Pass |
| World-map steering: stuck states, positions off the map | 0 |
| Character off screen with no edge arrow | Never |
| Every badge matches a live binding; every shortcut-bound button wears its badge | Pass |

**Owner sign-off.** Everything below is about quality, so it is the owner's call. Agents supply the measurements and the active settings; the reference column is this spec's suggestion and binds nobody.

| Item | What the owner gets | Reference (suggestion only) |
|---|---|---|
| Stick-walk: ship, tune or reject | **Done 2026-12-19: accepted, ships with current values** (§1.3) | — |
| Focus values (automatic focus, stepping order, browsing) | Audit, drill and free-play numbers (§8.4) | §8.4 reference table |
| Gauntlets played pad-only | Completion, time, where a mouse or keyboard was touched | No pointer or keyboard use |
| Pointer-fallback rate per screen | Rate and the moments it happened | Near zero |
| Regret rate, bump rate, path efficiency per screen | Per-screen table, worst first | Regret under about 8%; bumps under about 5%; path efficiency under about 1.5 |
| Task time against the same player's mouse baseline | Per-task ratio | Median near 1.5×; no task beyond about 3× |
| Tasks done without asking how | Count, and which ones needed help | Nearly all |
| Camera: time lost off screen, LT use | Counts | No long losses |
| Hold times, repeat rates, step and pan speeds, dialogue guard | Hold aborts, accidental opens, guard hits, with the active values | — |
| Comfort after 45 minutes; badge legibility on a Deck | The owner's own impression | — |
| Usability questionnaire (System Usability Scale), if invited players are used | Scores | Around 70 for a first release |

The MVP is released when every mechanical gate passes and the owner signs off. Tier 2 repeats the same two steps for the tier 2 features.

---

## 9. Owner questions and decisions

### Decided (owner, 2026-12-19)

- **A. Choosing a thing and the action wheel** (was question 7). One browse mode: **hold LB** and point the right stick (**v4.3, 2026-12-21: no LB, a bare push of the right stick browses; hold LT pans with the left stick**); nearer things win in the same direction; the reach is a tunable (§4.3). The **action wheel** opens on **hold A** (steered with the left stick; walking stops) or **hold RB** (steered with the right stick), one wheel with the same slots and labels; releasing the button picks, releasing it with the stick centred does nothing (§2.4). Tap A is the default action; tap RB does nothing. The same holds in combat on the player's turn. v3's separate near (RB) and screen (LB) selections are gone.
- **B. Where the global shortcuts live** (was question 8). The shortcuts wheel on hold Menu with all eight entries; View = Inventory; D-pad ↑ swap hands; D-pad ↓ attack mode, hold ↓ Sneak (§2.5).

### Decide in batch 4 (combat and world map)

- **C. What still names a place** (was question 9; §5.4). Two things choose a hex or a cell rather than a thing: the combat destination hex and the cell grid on the mod screen (unknown mods). *Recommendation: keep both as specified, snapped and fenced in, because one answers a question the game itself asks ("walk where?") and the other exists only as a last resort.* **Decide in batch 4.**
- **D. World map without a marker** (was question 10; §4.16). Known places are stepped through and travelled to with A, and anywhere else is reached by steering the party with the left stick. *Recommendation: accept, with a "cruise" option later so long trips need no held stick.* **Decide in batch 4.**

### Yours after playing

- **Stick-walk: done.** The owner accepted it on 2026-12-19 and it ships with its current values (§1.3).
- **Tuning values.** Still the owner's call. Every feel value (timings, speeds, radii, the browse and wheel settings) is a tunable with a range, changed on the Tuning page or in the file (§8.2).

### Defaults you can change after playing

These are no longer questions. They are working defaults, changeable like any other setting once played.

- **The pad shows everything.** Stepping, browsing and Survey reach every interactable on screen, tiny or half-hidden items included. A purist option could limit Survey to line of sight.
- **Badge look.** Monochrome badges in the interface's green and amber; coloured face-button glyphs as an option.
- **X reloads.** As in the 3D Fallouts. The *X wheel* preset makes tap X open the action wheel and moves Reload to hold X.
- **Small conveniences.** Melee approach (T3.2: the wheel's Approach wedge and the reach panel; automatic approach-then-attack is not built and waits for the owner), the automatic save description and the loot quantity starting at "all" are on; an animation-speed multiplier may come later, off by default.
- **Rumble.** On, at 50%.

---

## Appendix A: alignment with architecture

**Checked against `architecture.md` v5** (2026-12-19). Both documents now have one owner, so there are no open differences; the tables below are kept as the record of what the spec asked for. Items 10 and 17 were changed again in v4 of this spec (the action wheel on hold A or RB; one browse mode on LB).

**Answers to the architecture's open questions**

| Question | Answer |
|---|---|
| Default exploration model for MVP | **Stick-walk** (owner decision; accepted after playing, 2026-12-19, §1.3). There is no exploration marker toggle |
| Positional confirm on all pad families | Yes, with a swap setting (§2.1) |
| Hint bar always visible in the world | No hint bar at all (owner decision 2026-12-19): glyph badges only (§6.2) |
| Object wheel replaces the native action menu by default | Yes (§2.4) |
| Which stick drives the marker and which pans | Left stick is always the subject (character, destination hex, focus). The right stick is idle in the world unless LT (camera) or RB / LB (choose a thing) is held or a wheel is open; it scrolls in menus |

**Differences from architecture v2**

The coordinator ruled on the five substantive ones in this spec's favour; they are marked resolved and the architecture follows this document.

| # | This spec | Architecture v2 | Status |
|---|---|---|---|
| 1 | Stick-walk is built first and is the default; the owner decides whether it ships (accepted 2026-12-19) | Direct walking in phase 4 | **Resolved: this spec** |
| 2 | v3: the combat destination steps hex by hex in twelve directions and is limited to reachable hexes; `dest.motion` keeps the v2 glide as a tunable | The stick picks one of six hex directions and steps on the repeat curve | **Close to the architecture again**; twelve directions rather than six |
| 3 | The shortcuts wheel is not on West (West is Reload). After the LT change it lives on **hold Menu** (§2.5) | Quick wheel on hold West | **Resolved: this spec** |
| 4 | Aimed shot on **hold RT**; no chord, no third wheel | "A wheel or chord gives the called shot" | **Resolved: this spec** |
| 5 | v3: the world map has no marker. The party is steered; places are stepped through | A world-map marker; the list panel is a separate focus-graph screen | **Changed in v3, needs the architect** |
| 6 | D-pad ←/→ step through things and ↑/↓ are swap hands and attack mode; the D-pad never moves a marker | Stick or D-pad steps the marker | Open, minor |
| 7 | v3: use-on and attack targeting have no marker at all | A marker is shown | **Changed in v3** |
| 8 | A key palette (tier 2) on top of the digit cycler | Digit cycler only | Open, minor |

**Additions this spec needs**

| # | Request | Used by |
|---|---|---|
| 1 | **Stick-walk** per the behaviour contract in §1.3 (projection, scrollable-area clamp, detour limit, re-issue cadence, stop at the next hex). No walk/marker toggle | §1.3 |
| 2 | Node type **adjuster** with edge values for "adjust −/+", and larger steps on LT/RT | §3.2 |
| 3 | **Regions** with LB/RB cycling and per-region memory, separate from tabs | §3.5 |
| 4 | Computed neighbours for dynamic nodes: nearest in direction with **ring-order fallback** | §4.17 |
| 5 | `nav.commit` (Menu activates the screen's Done-type node); `hints.peek` was retired with the hint bar (2026-12-19) | §2.6 |
| 6 | Validator additions: D-pad-only reachability, reach budget, glyph-anchor completeness, badge/binding consistency (`shortcut_badge`, `badge_overlap`); `nav.bump` telemetry | §3.8 |
| 7 | Coverage for the **interface bar**: each of its elements must map to a bound action in the world context | §4.3 |
| 8 | Dialogue guard as a **time after each new reply set**, not only on entry | §2.2, §4.7 |
| 9 | Hold-to-confirm gesture with a progress value the overlay can draw; a separate hold threshold for triggers | §2.2 |
| 10 | Wheel: fixed slot positions with dimmed (not removed) entries; a highlight latch; the player as a wheel target. **v4:** the action wheel opens on hold A (left stick steers, walking stops, the left stick must be neutral again before walking resumes) or hold RB (right stick steers); release picks, release with the stick centred cancels. The shortcuts wheel (hold Menu) is steered by either stick and stays open when released with nothing highlighted; then A picks, B closes | §2.4, §2.5 |
| 11 | Target sets: last-attacked-first ordering for `hostiles`; a "Ground" pseudo-candidate gated by a host query (tier 3) | §4.4 |
| 12 | Host queries: saves exist, most recent save, current elevator floor, unspent skill points, can end combat, tile attacks legal, attack mode name, AP cost to open the inventory | §4 |
| 13 | Host actions that have no hotkey: reload without cycling modes, sneak toggle, open the rest list, and the inventory verbs (equip to a named hand, load ammunition, put in a bag) where activating existing elements cannot do it | §2.3, §4.10 |
| 14 | Overlay may draw in letterbox and pillarbox margins | §6.2 |
| 15 | Double-input handling: flap detector; ignore mouse motion that coincides with stick deflection | §6.5 |
| 16 | Telemetry: pointer-fallback and fallback-ladder rates as defined in §8.1 | §8.1 |
| 17 | **Removed in v3:** the right-stick picker. **v4:** one **browse** mode (`select.browse`, hold LB; **v4.3: the bare right stick, no LB**): while browsing the right stick maps to candidates by screen direction from the character (closest bearing from the character on screen, the nearest winning among bearings within a small tie band, a maximum angle, optional paging by distance on the D-pad, a boundary margin, a release latch, a reach radius where 0 = the whole screen). It draws nothing but the focus highlight. Every value is in the tunables file | §4.3 |
| 18 | **Automatic focus** rules: switch margin and time, never overriding a chosen focus, and the press guard | §4.3 |
| 19 | **Camera hold** (`camera.look` while LT is held, `camera.center` on a tap): the right stick's role switches to pan only while held; follow is suspended; return eases in on the subject's next move; an off-screen arrow for the subject | §4.3 |
| 20 | Survey (highlight and label all candidates) tied to the camera hold | §4.3 |
| 21 | Tap/hold on Menu: tap Options, hold-release the shortcuts wheel | §2.5 |
| 22 | World map: **direct steering** of the party with the left stick (a destination re-issued a short way ahead; stop on release); known places as a step list; no marker. Contingent: a destination chosen by map square | §4.16 |
| 23 | Harness: scene dumps for the audit, and drill modes (choose a thing, pick a verb) that intercept A | §8.4 |
| 24 | Walk clamp uses "inside the area the camera can scroll to", not "currently on screen", so walking works while the camera is panned away | §1.3 |
| 25 | **Path query** from the adapter: for a target hex, the engine pathfinder's own path from the player (ordered hexes), its length, whether it is reachable, and in combat its AP cost. It must be the same path the walk will take, so the line never lies. Asked only when the marker enters a new hex, at most about 15 times a second | §4.4 |
| 26 | [dropped] **Path line** overlay widget for the combat destination (tier 2) | §4.3, §4.4, §6.1 |
| 28 | Harness **mechanical walk report**: scripted stick routes with bounds, path-success, stuck, overshoot, latency, animation-restart and frame-time measurements | §1.3 |
| 29 | **Tuning**: every feel value in the tunables file with a range, hot reload of that file, and a *Tuning* page in Controller settings; a per-session report of measurements next to the active values | §8.2 |
| 30 | Tap LT in combat also clears the destination; L3 and R3 carry no default bindings; the remapper and the validator refuse a stick click in any context where that stick steers | §2.2, §5.4 |
| 31 | **Stepping** (`target.prev` / `target.next` on D-pad ←/→): a fixed order while stepping, groups in combat (hostiles, other critters, objects), the "3 / 7" label | §4.3, §4.4 |
| 32 | **Combat destination**: hex steps in twelve directions, limited to the reachable set. The adapter exposes the hexes reachable with the AP left, or a per-hex AP query cheap enough to build that set | §4.4 |
| 33 | [dropped] Telemetry for focus source, steps per choice, held-selection use and wheel use | §8.1 |

## Appendix B: possible later additions

- A gamepad virtual cursor (hold-to-point precision pointer) as an opt-in extra for mod screens that only read mouse positions.
- The Nearby list in MVP form; animation-speed control; a "cruise" heading lock on the world map.

## Revision history

**F8 (2026-12-27), locked containers in loot stepping**

- Hold-LB loot stepping counts a locked container as lootable whatever it holds (owner-delegated, the no-leak rule of F4); before, only a locked container with loot counted. A on a locked empty one gives the engine's "It is locked.", as a mouse click does (§4.3).

**T3.3 (2026-12-24), loot-only stepping on hold LB (exploration)**

- LB, free since v4.3, gets a default again: held in exploration it pushes the `world.loot` overlay, where D-pad ←/→ step only through the lootables (§2.3, §4.3). Proposed default, owner question: the button, whether the right stick should filter too, combat, the label wording ("n / m" or "n / m Loot") and whether locked containers count.
- The choose-audit (offline and live) gains the `loot_stepping` gate.

**v4.3 (2026-12-21), sticks swap jobs under LT; the bare right stick browses**

- Owner request: "make LS move the camera instead of RS. Also, RS should not need any combo button to browse the targetables." Hold LT now pans with the **left** stick (`world.look` gives LS the `pan` role); the character does not walk (nor the combat destination move) while LT is held, and after LT is released the left stick walks again only once it has centred (camera.cc `leave_look` gates it).
- The right stick has the `select` role in `world`, `combat.turn`, `combat.wait` and both targeting contexts: a bare push browses (world/focus.cc `stick_browse`), letting it centre chooses, B while pointing cancels, the D-pad pages while it points, and RB/Menu held take the stick for their wheel. The default LB binding (`select.browse`) is removed, so **LB is free in the world** (until T3.3 gave held LB loot-only stepping in exploration); the `world.select` overlay and `select.browse` stay for layers that bind it.
- Consequence for stick clicks: R3 can no longer be bound in the world with the default roles (§2.2, §5.4).
- The choose-audit (offline and live) and the world harness scripts drive browsing by the bare stick; the centred-release gate is now "B while pointing changes nothing".

**v4.2 (2026-12-19), no hint bar**

- Owner decision: "the whole idea is completely wrong. there's not supposed to be a list of button bindings, but glyphs next to focused gui options". The hint bar is removed in every context (world, menus, library screens, the fallback line, wheels), with the coach line, the View peek (`hints.peek`), the verbosity setting and the margin rail (§6.2). Hints are glyph badges only: A beside the focused control, always-on badges on buttons with their own shortcut, "[A] <verb>" beside the world focus' name label, the picking button's glyph on the highlighted wheel wedge. Toasts stay. *Large hints* is now *Large badges*. The validator gains `shortcut_badge` and `badge_overlap` (§3.8).

**2026-12-19, owner: scope cut.** Dropped: path line, Steam double-input notice, telemetry/metrics, the MVP gate gauntlet (§6.5, §8.1, §8.5; Appendix A rows 15, 16, 26, 33). Hints are badges only.

**2026-12-19, owner decision: no on-screen keyboard.** §4.23 is dropped, with the `osk` binding context and every OSK mention. Text entry is A on the field plus a physical keyboard; the character name keeps its premade or default value unless typed; the save description keeps its pre-filled form, and the automatic fill is a backlog convenience (not built).

**v4.1 (2026-12-19), stick-walk accepted**

- The owner played the batch-2 build and **accepted stick-walk as the default with its current values** (§1.3). The contingent hold-RT path walk is dropped, with its `world.pathwalk` context, its tunables and its build option; it is not kept as an option. The path line stays only as the combat destination's tier-2 widget (§4.3, §4.4). Question C now names two places: the combat destination hex and the mod-screen cell grid; it stays for batch 4.

**v4 (2026-12-19), owner decisions on choosing and acting**

- **One browse mode on hold LB** replaces v3's near (RB) and screen (LB) selections: point the right stick, nearer things win in the same direction, the reach is a tunable (`select.radius_hexes`, 0 = whole screen) (§4.3).
- **The action wheel opens on hold A or hold RB**, one wheel with identical slots. Hold A: the left stick steers, the character stops walking, and the left stick must return to neutral before walking resumes. Hold RB: the right stick steers. Releasing the button picks; releasing it with the stick centred does nothing. Tap A stays the default action (threshold `hold.action_wheel_ms`); tap RB does nothing. The same in combat on the player's turn (§2.4).
- The shortcuts wheel keeps the stay-open rule, because Menu is under the right thumb (§2.5).
- §9 rewritten: A (choosing and the wheel) and B (shortcuts) are decided; C (place-naming) and D (world map) are decided in batch 4; the former standing decisions are now defaults you can change after playing.
- Owner changed from UX to the architect.


**v3 (2026-12-19), owner rework: no cursor creep**

- **The directional right-stick world picker is removed**, with its cone, scoring, same-direction stepping, pins and pick beam, and every `pick.*` tunable (§4.3 lists them). The owner's words: "this scheme is creeping back into a cursor design".
- **D-pad ←/→ step to the previous / next thing** (interactables in exploration, hostiles first in combat) in a fixed order. The automatic focus on the thing ahead stays as the starting point.
- **Held selection:** hold **RB** (things near the character) or **LB** (everything on screen) and point the right stick; the thing in that direction gets the normal highlight; letting go keeps it. No wheel, ring or marker is drawn for it.
- **The right stick is idle in the world** unless RB, LB or LT is held or a wheel is open. LT + right stick is still the camera.
- **The action wheel stays on hold A** and is a drawn wheel. It can be steered with either stick, because A and the right stick share a thumb (§2.4, owner question 7).
- **The shortcuts wheel stays on hold Menu as a recommendation** (owner question 8). Inventory moved to View; swap hands and attack mode moved to D-pad ↑/↓; Sneak is hold D-pad ↓.
- **New rule: a stick's click is never used while that stick steers** (§2.2), with an audit of every context (§5.4).
- **Markers cut back.** Combat: the destination is a hex selector that steps, is fenced into reachable hexes and no longer selects things; non-hostiles and objects are reached by stepping. Use-on and attack targeting: no marker. World map: no marker; the party is steered and places are stepped through. What remains is listed in §5.4 as an owner question.
- Bumpers: held selections in the world, tabs and regions on screens (§2.3, §2.6). The *Camera stick* preset is gone; Southpaw is updated.
- Coverage (§5), glyph and hint rules (§6), accessibility (§7), instrumentation, tasks, the audit and drills (§8) and Appendix A follow. "Radial" is now "wheel" throughout.


**v2 (2026-12-19), owner decisions**

- The right stick **picks interactables by direction** in exploration and hostiles in combat (§4.3, §4.4). It no longer pans. It still scrolls in menus.
- The camera is **hold LT + right stick**, with tap LT to recentre; the camera stays where it was put until the character next moves (§4.3, camera rules).
- The **shortcuts wheel moved from hold LT to hold Menu**; tap Menu is still Options (§2.5).
- **L3 and R3 are unbound.** Survey moved onto the LT hold; recentre (and, in combat, marker home) moved to tap LT. The exploration marker mode on L3 is gone.
- **Stick-walk is the default and is built first.** The combat marker draws a path line.
- Two inconsistencies fixed while drawing the manual: on the world map LT is the map-scroll hold, not list paging (§2.7).
- **Agents do not judge feel.** The stick-walk pass/fail bars are replaced by a mechanical report and an owner playtest step (§1.3). §8 is split into mechanical gates that agents verify and owner sign-off items with non-binding reference values (§8.2, §8.6).
- Southpaw is now a full mirror including the camera hold; a *Camera stick* preset restores a panning right stick (§7).
- World map: the right stick jumps between known locations; LT + right stick scrolls; tap LT returns to the party (§4.16).
- New picker configuration table, a section on designing against unreliable proximity selection, and a picking-accuracy audit and drill (§4.3, §8.4).
- The Nearby list dropped from tier 2 to tier 3.
- Appendix A: the five substantive differences with architecture v2 are resolved in this spec's favour. §9: the recommendations are the working decisions.

**v1 (2026-12-19)**

- First version: BG3-referenced model, no pad cursor, focus graphs on every screen, coverage table, hints, accessibility, playtest plan.
