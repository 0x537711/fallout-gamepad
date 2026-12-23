# Choose drill (R03)

An owner tool for comparing ways of choosing a thing: the automatic focus, D-pad stepping and
hold-LB browsing, each under different sets of tuning values. The drill records numbers. It
judges nothing (architecture §6.7, UX §8.4 layer 2).

## What you see

- A header line at the top left: `DRILL choose sparse  trial 3/20  set current  (A does nothing)`.
- A **red arrow flashing above one thing** (under it when there is no room above). The arrow stays
  on the thing. Nothing is drawn that follows a stick.
- Focus the marked thing however you like (let the automatic focus find it, D-pad left/right,
  push the right stick towards it) and press **A**. A is intercepted: the library issues no interact and the
  engine adapter is told `intercept_actions(1)`, so nothing happens in the game. A on the right
  thing ends the trial; A on anything else (or on nothing) is recorded as a wrong A and the trial
  goes on. A while the right stick browses does nothing in the game and is not counted.
- Between trials (0.7 s) any chosen focus is dropped, as B does, so each trial starts from the
  automatic focus.
- Opening a screen (inventory, menu) stops the clock; it resumes when you are back on the map.

## Starting it

The drill is a harness script command, so it runs through `fo-dev-run` (muted, in its own Xephyr
window on i3 workspace 8; click into the window to give it your pad). For the Sparse scene on the
fixture save `fo2/scene-sparse` (`harness-scripts/saves.md`):

```sh
WS=~/workspace/FO-1-2-controller
mkdir -p ~/Games/fo-ce-dev/drill-records
$WS/fallout-gamepad/tools/fo-dev-run -g fallout2 -L fo2/scene-sparse -l 1 -t 2400 \
  -x $WS/fallout-gamepad/harness-scripts/fo2/r03-drill-sparse-owner.fgps \
  -o ~/Games/fo-ce-dev/drill-records/sparse-$(date +%Y%m%d-%H%M)
```

The script loads the save, then runs `drill choose sparse trials=20 human=on values=...`. Edit
its last lines to change the drill. The game exits when the trials are done (or at `-t`).

```
drill choose SCENE [trials=N] [values=SET[,SET]...] [block=K] [seed=N] [walking=on] [human=on] [bot=on] [report=NAME]
```

| Option | Meaning |
|---|---|
| `SCENE` | `sparse`, `row`, `crowd`, `stacked` or `fight`. A label for the records: the script has to load the scene's save first (`harness-scripts/<profile>/r02-scene-<scene>.fgps` show how; Row, Crowd, Stacked and Fight are on fo1in2). In `fight` the arrow marks combat targets; A there only counts once combat targeting binds it (task X01). |
| `trials=N` | Trials per value set (default 20). |
| `values=` | Comma-separated value sets. A set is a **preset name** (`walk-long`), `default` (all session overrides dropped), `current` (the values as they were when the drill started), or **`key=val;key=val`** (tunables by name, numbers only; an enum is its position). No `values=`: one set, `current`. |
| `block=K` | Trials per block. Default `trials`: set 1 completely, then set 2 (back to back). `block=1` alternates every trial. Blocks repeat until every set has `trials` trials. |
| `seed=N` | Fixes the random choice of arrows (default: from the clock; the seed is in the record). |
| `walking=on` | Only labels the record. Sparse and Row are also run while walking: walk about with the left stick while choosing. |
| `human=on` | The real pad works during the drill (otherwise a script drives the pad). Use it. |
| `bot=on` | The script device chooses (D-pad right until the focus is on the arrow's thing, then A). The smoke test: `r03-drill-sparse.fgps`. |
| `report=NAME` | File stem of the records (default `drill-choose-<scene>`). |

Tuning values changed for a set are put back when the drill ends. Values you set on the Tuning
page before the drill are what `current` means.

## Where the records go

The `-o` directory (`FGP_DUMP_DIR`):

- `drill-choose-<scene>.json`: format `fgp-drill-choose`. `rows` (one per trial: set, block, trial,
  target, hex distance, **method**, `ms`, `inputs`, `browses`, `highlight_changes`, `wrong_a`
  and what they hit, `retargets`, `focus_already_on_target`), `sets` (with the session
  overrides in force), `summary` (per value set, with `methods`), and `compare` (per method, the
  sets side by side).
- `drill-choose-<scene>.md`: the same summary as a table (value set × method).
- `result.json`, `debug.log`, `launcher.log`: the usual run files.

Use a new `-o` directory per run: the files are overwritten. Definitions:

- **method**: the focus source when A went down: `auto` (the automatic focus), `step` (D-pad),
  `browse` (the right stick), `wheel`.
- **ms**: from the arrow appearing to that A. Time with a screen open is not counted.
- **inputs**: button presses other than A. **highlight_changes**: times the outlined thing
  changed. **wrong_a**: A presses on another thing or on nothing. **retargets**: the marked thing
  vanished (a critter walked off) and another was marked, restarting that trial.

The session report (`<user_dir>/reports/`) also gets `drill.choose_*` totals per value set.

## Checked mechanically

`tests/test_drill.cc` (FakeHost): per-method rows, per-value-set blocks, wrong A, restored values,
A intercepted (no INTERACT or LOOK in the `perform` log; the same A without the drill does
perform). Live smoke 2026-12-19, fo2 `scene-sparse`, `bot=on`, two sets, `block=1`: 6 trials
recorded, no game action from A, the arrow and header drawn. Mechanics only; nothing here says
which method or values are better.
