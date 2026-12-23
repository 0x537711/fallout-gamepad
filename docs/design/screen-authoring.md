# Screen authoring guide

How to give one game screen a focus graph, from a live snapshot to a passing `walk_graph`. It is
written for the batch-3 screen tasks (S-xx). The main menu is the worked example throughout. Its
files already exist, so you can compare your work with them:

| What | Where |
|---|---|
| Graph, Fallout 2 | `data/screens/fo2/mainmenu.json` |
| Graph, Fallout 1in2 (patch over fo2) | `data/screens/fo1in2/mainmenu.json` |
| Snapshots | `snapshots/fo2/mainmenu-1.json`, `snapshots/fo1in2/mainmenu-1.json` |
| Walk scripts | `harness-scripts/fo2/mainmenu.fgps`, `harness-scripts/fo1in2/mainmenu.fgps` |

Rules and references:

- **Behaviour.** UX spec §3 sets the rules; §4.x gives your screen's neighbour table.
- **Schema.** `data/schema/screen.schema.json` lists every key. The compiler (`src/focus/graph.cc`)
  is the final word, and its error messages name the file and JSON path.
- **Runtime.** `src/focus/runtime.h` describes what the runtime does with each key.
- Do not judge how navigation feels. Build to the UX table, validate, walk, and leave the feel to
  the owner.

## 1. Snapshot the screen

A snapshot is the live list of the screen's windows and buttons, with their rects and event
codes. It is what you bind against, and the validator uses it to check coverage.

1. Write a harness script that reaches the screen and takes a snapshot. The main menu needs
   nothing before it:

   ```
   # fgps v1
   profile fo2
   timeout 120s
   wait_until screen=mainmenu 90s
   step
   snapshot ui mainmenu
   exit
   ```

   Deeper screens are reached with keys and host actions: `key i`, `host inventory`, or
   `press a` on a focused node. Start from a fixture save (`-L`, see
   `harness-scripts/saves.md`). `wait_until conditions=inventory 15s` waits for a condition bit,
   and `wait_until screen=<tag>` waits for a screen tag.
2. Run it through the launcher. Never start the binary directly. The launcher runs the game
   muted, in Xephyr:

   ```sh
   WS=~/workspace/FO-1-2-controller
   $WS/fallout-gamepad/tools/fo-dev-run -g fallout2 \
     -x $WS/fallout-gamepad/harness-scripts/fo2/<screen>.fgps -o /tmp/<screen>/fo2; echo $?
   ```

   Do the same with `-g fallout1in2` and `harness-scripts/fo1in2/`.
3. Copy `/tmp/<screen>/fo2/<screen>.snapshot.json` to `snapshots/fo2/<screen>-1.json`, and the
   same for `fo1in2`. If the screen has several states (an empty list, a popup, another tab),
   snapshot each one as `-2`, `-3` and so on.
4. Read the codes out of the snapshot:

   ```sh
   python3 -c 'import json,sys; s=json.load(open(sys.argv[1]))
   for w in s["windows"]:
       print("window", w["id"], w["tag"], w["rect"], w["flags"])
       for e in w["elements"]:
           r=e["rect"]; print("  el", e["id"], (r["x"],r["y"],r["w"],r["h"]), e["codes"], e["flags"])' snapshots/fo2/mainmenu-1.json
   ```

   The main menu has one window tagged `mainmenu`. It holds six 39×39 buttons with
   `codes.up` = 105, 110, 108, 111, 99, 101 (`i n l o c e`), all sharing `codes.down` 1111.

## 2. The screen file

`data/screens/fo2/<screen>.json`. The id is the file name.

```jsonc
{
  "screen": "mainmenu",
  "context": "mainmenu",          // the context data/contexts.json selects for this screen
  "root": true,                   // only the main menu: B may be an edge
  "match": { "screen_tag": "mainmenu", "window_tag": "mainmenu" },
  "entry": { "rule": "saves.exist", "then": "load", "else": "new" },
  "fallback_chain": ["new", "exit"],
  "nodes": { "...": "..." },
  "back": "edge",
  "ignore": []
}
```

- **`context`.** Use the context id whose rule in `data/contexts.json` matches your screen tag or
  condition. If no rule matches, the base context becomes `fallback`: X, Y, LB and RB then
  belong to the fallback ladder and your graph's X/Y/LB/RB do nothing. Adding a rule is a data
  change to `contexts.json`; keep it to one line. A context with a rule (or an overlay whose
  `pushed_by` action is bound) gets its own Controls help section unless its table equals another
  one's; name it with `help.contexts.<id>.title` in your data (else the page shows the id).
- **`match`.** The fields are `screen_tag`, `window_tag`, `window_size`, `modal`, `conditions`
  and `has_element`. The top-most window that matches gets the graph. A popup is its own screen
  with `"modal": true` and its own `window_tag`. It is pushed over the parent, and the parent
  gets its focus back when the popup closes.
- **`entry`.** Three forms:
  - `"node"` or `{"fixed": "node"}`
  - `{"memory": "node", "key": "<subject query>"}`, for screens the player comes back to.
    `key` is a host query such as the container or trader id, so each subject has its own
    memory.
  - `{"rule": "<query>", "then": …, "else": …}`, where the rule is `name`, `!name`, `name(arg)`,
    `name OP int` or `cond:<condition>`.
- **`fallback_chain`.** Used when the entry node is absent or disabled. It must end at a node
  that always exists, such as Cancel or Done (not a list).
- **`back`.** One of:
  - a node, whose activation runs (usually Cancel or Done)
  - `"focus:<target>"` (dialogue: the last reply)
  - `key:`, `host:` or `cmd:`
  - a `{"rule", "then", "else"}`
  - `"edge"`, on the root screen only
- **fo1in2.** Its file is a merge patch, `{"extends": "fo2", …}`. Write only what differs, as in
  `data/screens/fo1in2/mainmenu.json`. Both profiles must pass validation.

## 3. Binding nodes

Every enabled element in the snapshot must end up as one of:
- a node
- a list's scroll control (`scroll_control_of`)
- an adjuster's +/- button (`adjust_control_of`)
- an `ignore` entry with a reason

### By button code

```jsonc
"intro": {
  "type": "button", "label": "Intro",
  "bind": { "element": { "code_up": 105 } },        // or "key:i"; the two are the same
  "focus_rect": { "pad": [21, 6, 227, 6] },         // highlight: the plaque, not the 39x39 button
  "edges": { "up": "exit", "down": "new", "left": "edge", "right": "edge" },
  "glyph": { "anchor": "on_button", "focus": "nav.activate" }
}
```

- Any of `code_enter`, `code_exit`, `code_down`, `code_up`, `code_rdown` and `code_rup` can be
  used. When you give several, all of them must match.
- Add `"nth": k` when two elements share the same codes. It picks the k-th match in reading
  order.
- `"window": "screen"` is the default (the matched window). `"any"` means any window in the
  modal scope, and anything else is a window tag.
- `{"from": a, "to": b}` is a code range. It gives one list item per matching element, in code
  order: inventory `code_enter` 1000+, barter 2000/2300/2400+, dialogue 1200+.
- `focus_rect` sets the highlight when it should differ from the click rect. It takes one of:
  - `pad` (l, t, r, b)
  - `element_rect` (x, y, w, h relative to the button)
  - `window_rect` (x, y, w, h relative to the window)

### By region

Use a region for something that is not a GNW button but still needs focus, such as an inventory
slot or a text area.

```jsonc
"armor_slot": { "type": "button", "bind": { "region": { "rect": [154, 183, 90, 61] } }, ... }
"slots": { "type": "list",
           "bind": { "region_list": { "origin": [55, 87], "size": [200, 18], "step": [0, 20],
                                      "count_query": "saveload.rows" } }, ... }
```

The rect is relative to the window. `region_list` gives N rows, with `count` or `count_query`.
Clicking a region clicks its centre. A region is always present while its window is. Add
`"require_element": true` when the engine makes the button only sometimes (the dialogue's Combat
Control, party members only): the node is then present only while an element of the window has its
centre inside the rect.

### Other binds

- `virtual: {anchor_node, offset, size}`: a glyph anchor only, never a focus stop.
- `scroll_control_of` and `adjust_control_of`: see §6 and §5.

### Activations

- `activate` is A. Its default is `click` for buttons and toggles, `open_osk` for text fields,
  and nothing for info nodes and adjusters.
- `secondary` is X, and `tertiary` is Y.
- `on_focus` runs when focus lands on the node.
- The forms are:
  - `click`, `right_click`, `hold_click`
  - `click:<node>`, which clicks another node's element
  - `drag:<node>`, which presses on this node's element (the focused list row), moves onto the
    other node's rect and releases there. The engine's loot and barter screens move items by
    drag-and-drop only, so the drop zone is usually a `virtual` node (anchored on a button, with
    an offset and a size) that no focus ever lands on
  - `focus:<node>`, which moves focus to another focus stop as an edge to it would (list memory,
    fallback) and runs its `on_focus`; nothing is clicked. The perk picker's rows select on focus,
    so their A is `focus:done` and a second A takes the perk. Not allowed in `on_focus`; the
    target must be a focus stop (validator `unknown_ref`)
  - `key:<name>`, `host:<action>`, `cmd:<…>`, `open_osk`, `none`
  - a list of steps (a sequence)
  - `{"if": "<rule>", "then": …, "else": …}`, which is chosen when it runs (`else` defaults to
    nothing). A rule without `(n)` is asked with the focused list item's identity (its `item_key`
    value, else its element code). Off lists it gets 0. An unanswered query counts as 0, so name
    the rule after the case that needs the host (inventory X:
    `{"if": "inv.is_armor", "then": "drag:armor", "else": "drag:item1"}`)
  - `{"do": …, "label": "…"}`: the label is a short plain word ("Wear", "Item 1", "Look") drawn
    beside the badge of that activation's button when the node has focus (owner request
    2026-12-21; the hint bar it once fed went on 2026-12-19). Inside an `if`, label the
    branches: the word follows the branch the rule picks for the focused item. When any of the
    focused node's badges has a word, they are all drawn as a small legend beside the node
    instead of at the glyph anchor (overlay/hud.h). `hold_wheel.label` names the held A. A
    focused button's own always badge joins the legend with the button's word (Done: "A Done,
    B Done"), so labelling a button's `activate` names its shortcut too.
- Mark exactly one node `"commit": true` when the screen has a Done/Accept that Menu should press.
- `hold_wheel` opens the library's item wheel on the node when A is held (the context binds A as
  `{"tap": "nav.activate", "wheel": "radial.open:item", "aim": "left"}`): `wheel` names the
  `data/wheels/<wheel>.json` that places the verbs, `name_query` a `query_text` asked with the
  element code whose first line names the target in the wheel's centre, and `verbs` maps each verb
  id to `{"when": <rule>, "do": <activation>}` (no `when`: always offered; verbs of the wheel file
  the node does not list are dimmed). A pick runs `do` on the target the wheel opened on, if it
  still has focus. Example (inventory list): `"wear": {"when": "inv.is_armor", "do": "drag:armor"}`.
  A held A on a node without `hold_wheel` is a plain A.
- `menu:<query>` (an activation) picks a verb in the engine's own press-and-hold menu on the
  target, as the mouse does: the node's `hold_menu.prepare`, press and hold until
  `<highlight>.count` reports the menu open, move the held pointer one `pointer.menu_step_px` at a
  time until `<highlight>.index` equals `<query>(element code)`, release there; `hold_menu.restore`
  once the screen is idle again. A negative `<query>` answer means the menu has no such verb
  (nothing happens). Inventory: `"look": {"when": "inv.menu.look(@code) >= 0", "do": "menu:inv.menu.look"}`.
- Rule arguments: `name(n)` asks with n; `name(@code)` asks with the target's element code (list
  items: their slot's code; single nodes: the code their bind selects).
- `hold_menu` (V01) drives an engine menu that opens while the mouse button is held on an element
  (the inventory's Look / Use / Unload / Drop icons). Its `prepare` / `restore` / `highlight` also
  serve `menu:` activations. Bound to `nav.hold_menu` (no shipped binding uses it since the item
  wheel; `{"tap": "nav.activate", "wheel": "nav.hold_menu"}` brings it back), so a tap of A stays `activate`. At the hold
  the runtime runs `prepare` (if `prepare_when` holds), then presses on the focused element and
  keeps the button down. While A is held, up and down move the held pointer by
  `pointer.menu_step_px`, and releasing A releases the button, which picks the highlighted icon.
  If `prepare` ran, `restore` runs once the screen is on top again with the pointer idle, if
  `restore_when` holds then. Activations on the screen wait until then. `highlight` names a host
  query prefix (`<p>.count`, `.x`, `.y`, `.w`, `.h`) for the highlighted icon, and the A badge sits
  beside it while the menu is held. Example (inventory items):
  `"hold_menu": {"prepare": "right_click", "prepare_when": "inv.cursor == 0", "restore": "right_click", "restore_when": "inv.cursor == 1", "highlight": "actmenu"}`.
  A held A on a node without `hold_menu` is a plain A.

### Glyphs

Hints are glyph badges only (owner decision 2026-12-19): there is no hint bar and no `hints`
list (the key is ignored; do not add it). Every focus stop needs `glyph.anchor`, or
`"anchor": "none"` with a `reason`. `glyph.focus` is the badge on the focused node (usually
`nav.activate`). Every button a shortcut presses must wear that shortcut as `glyph.always`, or
the validator fails with `shortcut_badge`:

- the node `back` activates (also inside `then`/`else`): `"always": "nav.back"`
- the target of another node's `secondary`/`tertiary` click: `nav.secondary` / `nav.tertiary`
- a node a screen binding activates (`activate:<node>`): that binding's action

A focused activatable node that wears only an always badge (no `focus`) gets A beside it
automatically (`focus::focus_badge_action`). A node can wear both: `"focus": "nav.activate", "always": "nav.back"` shows B all the time and,
when focused, A right of the B badge (3 px gap), never on top of it. The always badge (with the
focus glyph beside it when they differ), placed by the anchor at the largest shoulder/face glyph
size, must not cover another control in your snapshot (`badge_overlap`); move it with the anchor
or `dx`/`dy`.

## 4. Neighbour rules

All four directions are mandatory on every focus stop. `page_up` and `page_down` are optional
(LT/RT). Copy the UX §4.x table for your screen row by row. The values:

| Value | Meaning |
|---|---|
| `"node"` | that node |
| `"list[i]"`, `"list[-1]"` | a list row (negative counts from the end) |
| `"list@memory"` | the list's remembered row (side entries into a list) |
| `"list@nearest"` | the row nearest in height (two lists side by side) |
| `"region@memory"` | that region's remembered node |
| `"edge"` | declared edge: the frame nudges, `nav.bump` is emitted, focus stays |
| `"wrap"` | the other end of the node's list or region (short fixed menus only) |
| `"scroll"` | scroll the list one step, focus stays (lists only) |
| `"adjust:+n"`, `"adjust:-n"` | change an adjuster's value (left/right/page only) |
| `"exit:node"` | leave a list or adjuster to that node |
| `"computed"` | nearest focus stop that way in the node's ring; see below |

Rules the validator enforces:
- Every node must be reachable from the entry node with the D-pad and LB/RB.
- On a screen without adjusters, every node must be reachable with the D-pad alone.
- On a screen with adjusters, every node must be reachable with up/down and LB/RB. Left and
  right belong to the adjusters. The quantity table in UX §4.13 reaches Cancel only with →, so
  add `"down": "cancel"` on Done (as in `tests/fixtures/valid/adjuster-counter.json`) or put the
  buttons in a region.
- Every node must be within 8 presses of the entry node, or within 3 after one LB/RB. This is a
  warning.
- Edges must be symmetric: if A goes right to B, then B goes left to A. Mark deliberate one-way
  moves with `"asym": ["up"]` (or `true`).
- Scrolling lists never use `wrap`. Short fixed menus (main menu, Options, Skilldex, replies)
  wrap. The main menu wraps by naming its ends: Intro ↑ is `exit` and Exit ↓ is `intro`.
- `fallback` on a node gives the target to use while that node is absent. Without one, the
  runtime takes the nearest node in the pressed direction.

**Computed neighbours** (town-map entrances, anything the game places at run time):
- The ring is the node's region. A node with no region uses the whole screen. Rows of a list
  count as members, in row order.
- A press picks the nearest member in that direction. If there is none that way, it takes the
  next member in ring order.
- Pressing the same direction again skips members already visited in that run, so holding one
  direction reaches every member.
- On a list whose `up`/`down` are `computed`, rows have no order: every direction is spatial.
- Example: `tests/fixtures/valid/computed-ring.json`. The entrances list and the Town/World
  button share region `map`, and the button's ↑ is `entrances@memory`.

## 5. Regions, adjusters and lists

### Regions (LB/RB)

```jsonc
"regions": [
  { "id": "tabs",    "nodes": ["tab_items", "tab_stats"] },
  { "id": "list",    "nodes": ["items"], "tab": "tab_items" },
  { "id": "info",    "nodes": ["stats"], "tab": "tab_stats", "entry": "stats" },
  { "id": "buttons", "nodes": ["done", "cancel"] }
]
```

- The order is cyclic. RB steps to the next region and LB to the previous one. Focus lands on
  the node the player last had in that region, else on `entry`, else on the first node that is
  present.
- Each region's memory is kept with the screen's memory. A screen entered by `memory` gets every
  region's node and every list's row back, keyed by the same subject.
- `tab`: LB/RB onto the region first clicks the tab, then lands on the content once it appears.
  A tab is a plain focus stop and belongs to one region only.
- A screen with one region or none: LB/RB are declared edges (`nav.bump`, dir `region_next` /
  `region_prev`).
- Edges into a region use `"<region>@memory"`.

### Adjusters

```jsonc
"value": { "type": "adjuster", "bind": { "element": { "code_up": 20 } },
           "value_query": "counter.value",
           "edges": { "up": "edge", "down": "done", "left": "adjust:-1", "right": "adjust:+1",
                      "page_up": "adjust:-10", "page_down": "adjust:+10" },
           "glyph": { "anchor": "ends", "focus": "nav.left" } },
"minus": { "bind": { "adjust_control_of": { "node": "value", "role": "dec", "element": { "code_up": 21 } } } },
"plus":  { "bind": { "adjust_control_of": { "node": "value", "role": "inc", "element": { "code_up": 22 } } } }
```

- **How a step is made.** Either:
  - `inc`/`dec` activations (`key:`, `host:`, `click:<node>`), or
  - the `adjust_control_of` button with role `inc` or `dec`.

  An `adjust:` edge with no way to make its step is the `adjuster_step` error.
- **Per-row buttons.** In a list of adjusters (`"type": "list", "item_type": "adjuster"`, as in
  SPECIAL), bind the +/- buttons with a code range, for example
  `{"code_up": {"from": 600, "to": 606}}`. Each row then uses its own pair.
- **`value_query`** reads the value, using one of these forms:
  - `name`: asked as `query_int(name, arg)`, where arg is the row's identity for a list and 0
    otherwise
  - `name(arg)`: the same, with the arg you give
  - `lib:<node>`: on library pages

  With a value query:
  - a step that leaves the value unchanged is the adjuster's limit, and the runtime answers it
    with a declared-edge bump
  - the value shows in the state JSON as `modules.focus.value`, so scripts can
    `expect focus.value=5`
  - `walk_graph` checks the sign of each step

  Ask the engine-fork owner for the query name. Do not leave it out because a name is missing.
- **Holding.** Up/down always leave an adjuster. A held step grows after
  `repeat.adjust_accel_ms`: left/right by `repeat.adjust_accel_x`, and LT/RT by
  `repeat.adjust_page_accel_x`.

### Lists

```jsonc
"items": { "type": "list",
           "bind": { "element": { "code_enter": { "from": 1000, "to": 1005 } } },
           "item_key": "inv.pid",
           "empty_fallback": "done",
           "edges": { "up": "tab_items", "down": "done", "left": "edge", "right": "stats" },
           "glyph": { "anchor": "left_outer", "focus": "nav.activate" } },
"items_up":   { "bind": { "scroll_control_of": { "list": "items", "scrolls": "up",   "element": { "code_up": 328 } } } },
"items_down": { "bind": { "scroll_control_of": { "list": "items", "scrolls": "down", "element": { "code_up": 336 } } } }
```

- **Moving.** Up/down move between rows. At the last visible row, ↓ clicks the down arrow and
  focus stays on the boundary row. At the true end of the list, the node's `down` edge applies.
- **`item_key`.** This host query gives each row's identity: `query_int(item_key, <element code
  or row>)`, for example an item pid. Focus follows the item through scrolls and refills.
  "Scrolled but nothing changed" is how the runtime sees the true end. Without `item_key` it
  sees the end only when the engine disables the arrow, so the validator warns
  (`list_true_end`).
- **`describe`.** Names a host `query_text` that describes what the node focuses; the item
  description box (`overlay/describe.h`) shows its answer beside the window while the pad browses.
  It is asked with the element code (list items: their slot's code, not their `item_key`
  identity; single nodes: the code the bind selects) or the row (region lists). Lines are
  separated by `\n`, the first is the title. No answer means no box (empty slots).
- **`empty_fallback`.** Required. It is where focus goes when the list is empty.
- **Scroll arrows** (`scroll_control_of`). Roles are `up`, `down`, `page_up` and `page_down`.
  They are never focus stops.
- **Paging.** LT/RT jump to the first or last visible row, then page. A page uses the page
  arrow, or clicks the line arrow (visible rows − 1) times.
- **RS scrolling.** RS keeps focus on its item while it stays visible, and clamps focus to the
  visible rows otherwise.
- **Text that scrolls but is no list** (the dialogue's speech, whose arrows a wrapping reply list
  cannot own): declare it once for the screen,
  `"text_scroll": { "label": "Speech", "up": "key:arrow_up", "down": "key:arrow_down" }`.
  RS and LT/RT then run one step (a key, click, host or cmd activation) from every node, unless
  the focused node is a list with scroll controls or declares that page edge. Keep the arrows in
  `ignore`. RS sends `nav.scroll_*` only where a context binds `rs_up` / `rs_down` (today: `dialog`).
- Use `list@memory` for edges into a list from the side, and `list@nearest` between two lists
  side by side.
- Dialogue-style lists add a guard:
  `"guards": [{"kind": "reply_set", "list": "replies", "tunable": "guard.dialogue_ms"}]`.

### Text fields

```jsonc
"name": { "type": "text_field", "bind": { "element": { "code_up": 30 } },
          "edges": { ... }, "glyph": { "anchor": "on_button", "focus": "nav.activate" } }
```

- **Opening.** A and X click the field (`open_osk`), so the player can type on a physical
  keyboard. There is no on-screen keyboard (dropped, owner 2026-12-19): do not author for one, and
  give every prompt a usable default. The `osk` block and the `text_field_osk` validator rule are
  left over from that plan; leave `osk` out of new screens.

## 6. Validate

```sh
cmake --preset dev && cmake --build --preset dev --target fgp-validate
build/dev/fgp-validate --all --data data --snapshots snapshots           # what CI runs
build/dev/fgp-validate --profile fo2 --profile fo1in2 --snapshots snapshots --json   # for tools
```

- **Output.** One line per finding, errors first:
  `error[<check>] <profile>/<screen>: <file>: <JSON path>: <message>`. The exit code is 0 when
  there are no errors; warnings are allowed.
- **Done means:**
  - no errors in either profile
  - no `coverage` finding against your snapshots
  - no `asymmetric` warning you did not mark `asym` on purpose
- **Codes.** `src/focus/validate.h` lists every check code, with one invalid example per code in
  `tests/fixtures/invalid/<code>.json`.
- **Unbound elements.** For an element you deliberately leave unbound (decoration, a button the
  pad covers some other way), add
  `"ignore": [{"element": {"code_up": N}, "reason": "…"}]`.

## 7. The walk script

Each screen gets `harness-scripts/<profile>/<screen>.fgps`. The script reaches the screen, checks
the entry node, then walks every node and edge live. This is the main-menu script
(`harness-scripts/fo2/mainmenu.fgps`):

```
# fgps v1
profile fo2
timeout 120s
wait_until screen=mainmenu 90s
step
expect screen=mainmenu focus=new          # entry rule: no saves -> New Game
press dpad_down 6
step
expect focus=new                          # six downs wrap back
press a                                   # Options opens Preferences
wait_until conditions=preferences 15s
step
press b
wait_until conditions=!preferences screen=mainmenu 15s
step
expect screen=mainmenu focus=options      # focus memory after the popup
walk_graph report=mainmenu-walk.json frames=on activate=none
exit
```

- **`walk_graph [report=FILE] [frames=on|off] [activate=none|safe] [safe=N1,N2] [screen=ID]`**
  runs the validator on the live screen, then presses every declared direction (and LB/RB, LT/RT)
  from every node. It checks the landing node, that the cursor is inside it, and the engine's
  hover. `"edge"` must produce a `nav.bump`.
- **Activation.** `activate=safe safe=…` also presses A on the listed nodes and backs out with
  B. List only nodes whose A is harmless: one that opens a popup is fine, one that starts a game
  is not.
- **Other checks.** `expect focus=<node>` and `expect focus.value=<n>` check focus and adjuster
  values. `focus <node>` moves focus directly, for example to start a second walk elsewhere.
- **`graph off <screen>` / `graph on <screen>`** leave a screen's graph out for the run (or put it
  back). The screen then runs the fallback ladder (architecture §3.6) as if it had no graph:
  `focus.mode=fallback`, and the state JSON lists the ids under `modules.focus_graph.disabled`.
  Use it to test the ladder on known screens that have graphs; `f01-fallback.fgps` turns off
  `prefs`, `saveload`, `options` and `dbox`. An id with no compiled graph is a script error, so a
  renamed screen fails loudly instead of silently testing nothing.
- **Run it** with `fo-dev-run … -x <script> -o <dir>` in both games. It must exit 0. The walk
  report is in `<dir>/…-walk.json` and `result.json`.
- **Syntax check:** `build/dev/fgps-check harness-scripts`.

## 8. Replay test, then push

Add a FakeHost test that loads your snapshot and drives the shipped graph. See
`TEST_CASE("focus: shipped main-menu graphs (D01) on the E03 snapshot…")` in
`tests/test_focus_runtime.cc`. The pattern:
1. `fgp_test::load_snapshot_file(r.fh, <snapshot>, &err)`
2. `r.tick()`
3. check the entry node
4. press through the UX §4.x table and check each landing

`tests/test_focus_r01.cc` has examples for regions, adjusters (with a fake engine that answers
clicks), lists that scroll, the town map ring and text fields.

Before pushing, follow `AGENTS.md`: run `tools/check-format.sh --fix`, then the `ci` and `asan`
presets, then rebase, retest and push.

## 9. Lessons from the dialogue screens (S-dialog)

- **Buttons with no event codes** (the dialogue's Review and Barter, Fallout 1's Tell Me About: their
  click is a mouse-up callback) cannot be bound by `element`. Bind them as a `region` of their window,
  which needs a window the engine tags (`windowTag()` in `src/gamepad/gamepad_ui.cc`), because a
  region's `window` is `screen` or a tag. Coverage then counts the elements whose centre lies inside
  the region's rect, in that window only. `ignore` also needs a code, so a code-less element must be a
  node.
- **Match on game-mode conditions** when the screen has no tag of its own: `match.conditions` takes
  `dialog`, `!dialog_review` and `!barter`. Overlapping screens (dialogue under review) are told apart
  that way, and the top modal window decides which graph wins.
- **A list with scroll controls may not wrap**, so a short menu whose scroll arrows belong to
  something else (the dialogue's speech text) leaves the arrows in `ignore` and pages that text with
  the screen's `text_scroll`.
- **Two buttons in one spot** (fo1in2's Tell Me About and the party's Combat Control, never both):
  chain them with `fallback` (Barter ↓ Tell Me About, whose fallback is Combat Control). The
  validator and the walker follow a target's fallback chain, as the runtime does.
- **A `fallback_chain` must end on a non-list node.** A one-row list that owns the scroll arrows (review's
  Done) needs a plain node beside it.
- **`click:<node>` from another node** works from any node: when a click moves the pointer, the
  driver waits one more poll before the press (`pointer.click_leave_polls`), because the engine
  leaves the old button on one poll and enters the new one on the next. Before that fix such clicks
  were lost (the dialogue's Review from a reply, Save/Load's Cancel from a slot). `key:` is still
  simpler where the engine has a hotkey (Barter is `b`), but a `back` or shortcut that clicks a
  button (`"back": "cancel"`) is fine.
- A list `scroll` edge clicks the arrow. The runtime now queues the pointer back onto the focused row
  after it (a later A click and the walker's cursor check start there).
