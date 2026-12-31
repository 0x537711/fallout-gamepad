# Fixture saves

Saves used by harness scripts live in `~/Games/fo-ce-dev/saves/<game>/<name>/` (one save slot
directory each) and are **never committed**. `tools/fo-dev-run -L <game>/<name> -l <slot>` copies
one into `<gamedir>/data/savegame/SLOTnn` for the run and removes it afterwards. The scripts below
load from slot 1 (main menu `l`, then Enter on the first slot), so pass `-l 1`.

| Save | Game dir | Where | Player tile | Made by |
|---|---|---|---|---|
| `fo2/arroyo-temple` | `fallout2` | Temple of Trials entrance (map 126), first premade character | 17488 | `fo2/make-save-arroyo.fgps` |
| `fo1in2/vault13` | `fallout1in2` | Vault 13 entrance cave by the door (map 35), first premade character | 17690 | `fo1in2/make-save-vault13.fgps` |
| `fo2/v01-items` | `fallout2` | `fo2/arroyo-items` plus Leather Armor (1), a loaded 10mm Pistol (8), 24 boxes of 10mm JHP (29) and a Back Pack (90); nothing equipped, active hand Item 2. List top to bottom: Back Pack, JHP, Pistol, Leather, Healing Powder, Fruit, Knife ×2 | as arroyo-items | load `fo2/arroyo-items`, F6 into slot 2 ("v01"), with a one-off `FGP_DEV_GIVE="1:1,8:1,29:24,90:1"` patch in the engine build (`gamepadAdapterSafePoint`: `objectCreateWithProtoId` + `itemAdd`; not committed); then move `SLOT02` out |
| `fo2/v01-combat` | `fallout2` | `fo2/v01-items` plus Combat Armor (17), AC 8: the fixture of `fo2/v01-wheel.fgps` (item wheel, tap A wears armour; load with `-l 28 -- --dev-load-game=28`). List top to bottom: Combat Armor, Back Pack, JHP, Pistol, Leather, Healing Powder, Fruit, Knife ×2 | as arroyo-items | in a private copy of the game dir (`-g fallout2-invwheel`, made as in "R02" below): `fo-dev-run -L fo2/v01-items -l 27 -- --dev-load-game=27` with the one-off `FGP_DEV_GIVE="17:1"` engine build (the `gamepadAdapterSafePoint` patch above, not committed) and a one-off script that quick saves (F6, slot 1, "comb"); then `SLOT01` moved out |
| `fo1in2/v01-items` | `fallout1in2` | `fo1in2/vault13` plus the same four items; nothing equipped, active hand Item 1. Reading order: Back Pack, Leather, Brass Knuckles, Flare ×2, Stimpak ×4, JHP, Pistol ×2, Knife | 17690 | the same, from `fo1in2/vault13` |
| `fo2/chareditor-levelup`, `fo1in2/chareditor-levelup` | `fallout2`, `fallout1in2` | the starting map, level 3, 3500 XP, 20 unspent skill points, one perk owed (pressing `c` opens the perk picker, then the editor) | n/a | the make-save script, with a one-off `pcAddExperience(3500)` patch in the engine build (not committed); F6 slot 1 |

## Regenerating a save

The make-save scripts start a new game with the first premade character (`n`, then `t` on the
character selector), wait for the first map, and quick save with F6 into slot 1 (the first quick
save opens the slot picker: Enter takes slot 1, then a description and Enter). The engine writes
the slot into the **real** game dir (`fo-dev-run`'s shadow dir links `data/` through), so the
game dir must have no `data/SAVEGAME` before the run, and the slot is moved out afterwards:

```sh
WS=~/workspace/FO-1-2-controller
BIN=<engine build>/fallout2-ce            # any build with the gamepad layer (FALLOUT_GAMEPAD=ON)
G=~/Games/fo-ce-dev/fallout2              # fallout1in2 for the Vault 13 save
$WS/fallout-gamepad/tools/fo-dev-run -g fallout2 -b $BIN \
  -x $WS/fallout-gamepad/harness-scripts/fo2/make-save-arroyo.fgps -o /tmp/mksave; echo $?   # 0
mkdir -p ~/Games/fo-ce-dev/saves/fo2
mv $G/data/SAVEGAME/SLOT01 ~/Games/fo-ce-dev/saves/fo2/arroyo-temple
rm $G/data/SAVEGAME/slotdat.ini && rmdir $G/data/SAVEGAME
rm -f $G/data/maps/ARTEMPLE.SAV           # fallout1in2: data/MAPS/V13ENT.SAV
```

`/tmp/mksave/*-saved.png` shows "Quick save game successfully saved." in the message box.

Both the load screen and the quick-save picker open on the slot remembered in
`data/savegame/slotdat.ini`, which parallel runs in the same game dir rewrite; the scripts select
slot 1 themselves (left arrow ×10 to page 1, Home, Enter). If another run has `data/savegame`
open, the new slot lands beside its slots: move only `SLOT01` out, and leave its files alone.

Side effects in the game dir (the engine does these on every new game or load, not only here):
`data/worldmap.dat` is rewritten, session protos appear in `data/proto/{critters,items}` and map
state in `data/maps/*.SAV` (Fallout 1in2: `data/MAPS`). The engine erases the `.SAV` and `.pro`
session files itself at the next start (`_InitLoadSave`). A load also writes
`data/savegame/slotdat.ini`; `fo-dev-run -L` removes it with the save dir it created.

The saves are deterministic enough for absolute tile numbers in scripts: the player starts on the
tile in the table, and the walk scripts' paths were the same in every run.

## `fo2/arroyo-village` (C01)

The Arroyo village (`arvillag.map`, player tile 20517, between the Elder's hut and the well): the
scene-dump fixture of `fo2/world-candidates.fgps` (load it with `-L fo2/arroyo-village -l 21 --
--dev-load-game=21`). New games start in the temple, so it is made in a **private copy** of the
game dir whose sfall config starts on the village map:

```sh
P=~/Games/fo-ce-dev/fallout2-village        # scratch game dir (-g name); removed afterwards
mkdir -p $P && for f in ~/Games/fo-ce-dev/fallout2/*; do [ "$(basename $f)" = data ] || ln -s $f $P/; done
cp -r ~/Games/fo-ce-dev/fallout2/data $P/data && rm -rf $P/data/SAVEGAME $P/data/savegame
mkdir -p $P/data/config && printf '[start]\nmap=arvillag.map\n' > $P/data/config/game#patch.cfg
$WS/fallout-gamepad/tools/fo-dev-run -g fallout2-village -b $BIN \
  -x $WS/fallout-gamepad/harness-scripts/fo2/make-save-arroyo.fgps -o /tmp/mksave
mv $P/data/SAVEGAME/SLOT01 ~/Games/fo-ce-dev/saves/fo2/arroyo-village && rm -rf $P
```

The C01 save was made the same way, with a script that saved through Ctrl+S
instead of F6 (same slot 1); either gives the village start.

## Users of the saves (P01)

`fo2/world-focus.fgps` (world focus live smoke) loads `fo2/arroyo-village` the same way as
`fo2/world-candidates.fgps` (`-l 21 -- --dev-load-game=21`) and expects the names of that save
(automatic focus "Arroyo Villager", steps to "Pot" and "Arroyo Elder", browse up "Arroyo Elder",
down "Feargus", right the far "Arroyo Villager" 0x10). `fo2/browse-bearing.fgps` loads it the same
way and browses the eight stick directions; `tools/browse-bearing-check.py DUMP_DIR` recomputes
the expected picks from its scene dump without the library. `fo1in2/world-focus.fgps` loads `fo1in2/vault13` into slot 1 (`-l 1`) and expects
"Bones", "Door Entry Computer", "Vault 13 Outer Door" and a "Cave Rat". A regenerated save with
different contents needs those names updated. Their `snapshot scene` output is committed as
`scenes/fo2/arroyo-village.json` and `scenes/fo1in2/vault13.json` (the choose-audit fixtures).

`fo2/frame-check.fgps` (T1.6) loads `fo2/arroyo-village` from slot 1 through the Load screen
(`-L fo2/arroyo-village -l 1`, like `fo2/dialog.fgps`). It needs the automatic focus on
"Arroyo Villager" (talked to, then left with B and A on the last reply), and the inventory
opening with `host inventory`.

## `fo2/klamath-downtown` (A01)

Klamath downtown (`kladwtwn.map`, player tile 25075), 36 doors, mostly unlocked: the fixture of
`fo2/a01-interact.fgps` and `fo2/rt-door.fgps` (load from slot 1). The door at tile 23290 is reachable from 23291; the one
at 23476 sits inside a fenced area and has no path. Made like the village save, in a private copy of
the game dir (`-g fallout2-a01`) whose sfall config starts on `kladwtwn.map`, with
`fo2/make-save-arroyo.fgps` (description "klam"); the slot was moved to
`~/Games/fo-ce-dev/saves/fo2/klamath-downtown`. A private game dir also keeps parallel runs from
colliding on `data/savegame/SLOT01`.

## `fo2/klamath-barter` (barter stacks)

`fo2/klamath-downtown` plus 5 Stimpaks (pid 40), the player's only item: the fixture of
`fo2/barter-stack.fgps` (load from slot 1), which needs a stack on the player's side as well as
Maida's (her Flares, pid 79, x3, are her first row). Made with a one-off patch in the engine build
(not committed): under `FGP_DEV_GIVE="40:5"`, `gamepadAdapterSafePoint` once creates the items
(`objectCreateWithProtoId` + `itemAdd` on `gDude`) when the player is on a map. The run loaded
`fo2/klamath-downtown` into slot 1, quick saved (F6) into slot 2 (arrow down in the picker,
description "bart"), and `SLOT02` was moved to `~/Games/fo-ce-dev/saves/fo2/klamath-barter`.

## `fo2/u01-klamath`, `fo1in2/u01-casino` (U01)

Fixtures of `{fo2,fo1in2}/u01-use-on.fgps` (load with `-l 21 -- --dev-load-game=21`). Both carry a
Stimpak in the active hand and a high Lockpick skill, given by a one-off patch in the engine build
(not committed, any branch): under `FGP_DEV_U01=1`, `gamepadAdapterSafePoint` once raises Lockpick
(`skillAddForce`), creates a Stimpak (pid 40), adds it and sets `OBJECT_IN_RIGHT_HAND` on it
(`inventoryEquip` refuses a Stimpak: no weapon art), and with `FGP_DEV_U01_LOCK=<tile>` calls
`objectLock` on the door on that tile. Then F6 into slot 1 (description "u01") and the slot moved
out, as above.
- `fo2/u01-klamath`: from `fo2/klamath-downtown`, Lockpick 300 %, the Door at 23290 locked
  (`FGP_DEV_U01_LOCK=23290`; its script handles lockpicking: "You deftly pick the lock"). Player
  tile 25075.
- `fo1in2/u01-casino`: from `fo1in2/scene-crowd` (Gizmo's casino), Lockpick 200 %; the Door at
  21483 is locked in the map itself and its script unlocks it ("You manage to unlock the door.").
  Player tile 18899. Not every locked door can be picked: Lockpick only does something when the
  door's script handles it (the Vault 13 Outer Door, the casino door at 17118 and Junktown 21097
  refuse silently).

Run them in a private game dir (`fallout2-u01`, `fallout1in2-u01`): the scripts unlock doors and
pass game time in `data/maps/*.SAV`.

## R02: walk report and drill scene saves

Made like the village save: a **private copy** of the game dir whose start map is the target map,
then `make-save-arroyo.fgps` (Fallout 2) or `make-save-vault13.fgps` (Fallout 1in2), which quick
save into slot 1. In Fallout 1in2 the start map is the `map=` line under `[start]` of the copy's
own `data/config/game#patch.cfg` (the shipped file already has one: `V13ent.map`); in Fallout 2
the copy gets a `data/config/game#patch.cfg` with `[start]` `map=...`. The copy:

```sh
G=~/Games/fo-ce-dev/fallout2; P=~/Games/fo-ce-dev/fallout2-r02   # scratch game dir (-g fallout2-r02)
mkdir -p $P && for f in $G/*; do b=$(basename $f); case $b in data|debug.log) ;;
  fallout2.cfg|ddraw.ini) cp $(readlink -f $f) $P/ ;; *) ln -s $(readlink -f $f) $P/ ;; esac; done
cp -r $G/data $P/data && rm -rf $P/data/SAVEGAME $P/data/savegame       # Fo1in2: copy config, MAPS,
                                                                       # proto, worldmap.dat; link the rest
mkdir -p $P/data/config && printf '[start]\nmap=denbus1.map\n' > $P/data/config/game#patch.cfg
$WS/fallout-gamepad/tools/fo-dev-run -g fallout2-r02 -b $BIN \
  -x $WS/fallout-gamepad/harness-scripts/fo2/make-save-arroyo.fgps -o /tmp/mksave
mv $P/data/SAVEGAME/SLOT01 ~/Games/fo-ce-dev/saves/fo2/den-east      # then rm -rf $P
```

| Save | Start map | Player tile | Used by |
|---|---|---|---|
| `fo2/den-east` | `denbus1.map` (the Den, by Becky's) | 13292 | `fo2/r02-walk-den-east.fgps` |
| `fo2/vault-city-courtyard` | `vctyctyd.map` (outside the courtyard gate) | 27706 | `fo2/r02-walk-vault-city-courtyard.fgps` |
| `fo1in2/shady-sands` | `shadye.map` (Shady Sands east, by the fields) | 20100 | `fo1in2/r02-walk-shady-sands.fgps` |
| `fo1in2/junktown` | `junkent.map` (Junktown entrance, beside Kalnor) | 27707 | `fo1in2/r02-walk-junktown.fgps` |
| `fo2/scene-sparse` | `V15SENT.MAP` (Vault 15 entrance) | start | `fo2/r02-scene-sparse.fgps` |
| `fo1in2/scene-row` | `junkkill.map` (Killian's store) | start | `fo1in2/r02-scene-row.fgps` |
| `fo1in2/scene-crowd` | `junkcsno.map` (Gizmo's casino) | start | `fo1in2/r02-scene-crowd.fgps` |
| `fo1in2/scene-stacked` | `hotel.map` (Necropolis hotel) | start | `fo1in2/r02-scene-stacked.fgps` |
| `fo1in2/scene-fight` | `v13ent.map`, **in combat** on the player's turn, cave rats | 18688 | `fo1in2/r02-scene-fight.fgps` |

`scene-fight` is not a start-map save. It is made from `fo1in2/vault13` (`-L fo1in2/vault13 -l 1`):
- a short stick route into the cave (the first 20 legs of `routes/fo1in2/junktown.json`, without
  its start tile) until the rats start combat;
- `wait_until context=combat.turn`;
- F6 into slot **2** (slot 1 holds the loaded save, and overwriting it asks a question).

Then store `SLOT02` as `saves/fo1in2/scene-fight`.

The walk scripts also use `fo2/arroyo-village` and `fo2/klamath-downtown` (above); every R02 script
loads slot 1 through the Load screen, so all of them take `-L <save> -l 1`. A walk run changes
`data/maps/*.SAV` and `data/proto` in its game dir, so parallel runs (one per walk preset) each
need their own copy.

## Users of the saves (Q01)

`fo2/q01-wheels-door.fgps` uses `fo2/klamath-downtown` (slot 1; the Door at 23290 from 23291, the
Brahmin pen south of the start for the walk-then-hold-A check) and `fo2/q01-wheels-talk.fgps`
uses `fo2/arroyo-village` (`-l 21 -- --dev-load-game=21`; the Arroyo Villager beside the start).
`fo1in2/q01-wheels.fgps` and `fo1in2/q01-wheels-talk.fgps` use `fo1in2/scene-row` (slot 1): the
first D-pad step from the start is the closed Door at 21097, the seventh is Marcelles. Run them in
a private game dir (the door script moves the player and opens doors in `data/maps/*.SAV`). `q01-wheel-icons.fgps` uses the same saves as the door scripts (`fo2/klamath-downtown`, `fo1in2/scene-row`, slot 1).

## `fo2/corrupt-slot`, `fo1in2/corrupt-slot` (S-saveload)

One slot directory holding a single `SAVE.DAT` of 4096 random bytes, to get the one-button message box
("Error loading save") out of the Load screen. They are made by hand and never committed:

```sh
for g in fo2 fo1in2; do mkdir -p ~/Games/fo-ce-dev/saves/$g/corrupt-slot
  head -c 4096 /dev/urandom > ~/Games/fo-ce-dev/saves/$g/corrupt-slot/SAVE.DAT; done
```

`{fo2,fo1in2}/dbox_message.fgps` loads it into slot **2** (`-L fo2/corrupt-slot -l 2`; the main menu then has a
save, so its entry is Load Game), focuses `slot2` and presses A. The save is only read; nothing is written.

## S-saveload scripts

`{fo2,fo1in2}/{options,prefs,saveload,dbox,dbox_message}.fgps` all use slot 1 of the normal fixture
(`-L fo2/arroyo-temple -l 1`, `-L fo1in2/vault13 -l 1`) except `dbox_message`. The Save screen is only walked
and cancelled: the overwrite confirm and the quit confirm are answered with No (B), the description popup with
Cancel, and Done is never pressed on a save.


## Users of the saves (M02)

`fo1in2/m02-dest.fgps` uses `fo1in2/scene-fight` (slot 1; the player's turn at load on 18688 with
6 AP, three hexes east is 19085). `fo2/m02-dest.fgps` uses `fo2/arroyo-temple` (slot 1) and enters
combat itself with hold Y (9 AP; east of 17488 the stair railing blocks after 17687; three pushes
south end on 18289, a 4-hex path round the railing). No fo2 combat save was needed. Both move the
player and write `data/maps/*.SAV`, so run them in a private game dir.

## S-skilldex scripts

- `{fo2,fo1in2}/{skilldex,worldmap}.fgps`: the normal fixtures, slot 1 (`-L fo2/arroyo-temple -l 1`, `-L fo1in2/vault13 -l 1`). `skilldex` opens the Skilldex with `host skilldex`, walks it, closes it with A on Cancel (no skill is picked). `worldmap` opens the world map with `host worldmap`; each fixture knows one place, which the walker needs (it walks a list's up/down only for a one-row list).
- `{fo2,fo1in2}/{elevator,worldmap_scroll}.fgps` use **no saved game**. They start a new game in a **scratch game dir** (`-g fallout2-s-skilldex`, `-g fallout1in2-s-skilldex`: a full copy of the dev dir with the saves removed, deleted afterwards) and need engine branch `dev/gamepad-s-skilldex`:
  - **Elevator.** The scratch dir's `data/config/game#patch.cfg` has `[start]` `map=vctyvlt.map` (Fallout 2, the Vault City vault clinic) or, in Fallout 1in2, `map=vault13.map` instead of `V13ent.map`. Both maps put the player on tile 17095 with the same Elevator Door (13904) and Elevator (13504). The script walks `move_to 14892`, `move_to 13904` (twice, the door is closed), A to open it, `move_to 13504` (the elevator opens its panel). The elevator has three floors. No floor is pressed; B (Esc) leaves.
  - **World map.** The engine's harness-only host actions `worldmap` (open the world map from the map, as an exit grid does) and `worldmap_all` (every place known first, so the list has 7 rows in Fallout 2 and 15 in Fallout 1in2). A new game in the scratch dir knows several. A row's A travels, so nothing is activated.

## S-final scripts (called shot, movie, credits, death)

- `{fo2,fo1in2}/calledshot.fgps`: `-L fo2/arroyo-temple` / `-L fo1in2/scene-fight`, slot 1, with `FGP_DEV_CALLED=1` and an engine build carrying the local dev hook (key `u` opens the called-shot window; never committed). Use a private game dir (`-g <name>`).
- `{fo2,fo1in2}/death.fgps`: `FGP_DEV_DIE=1` and the local dev hook that kills the player; `-L fo2/arroyo-temple` / `-L fo1in2/vault13`, slot 1. Scratch copy only.
- `{fo2,fo1in2}/movie.fgps`: no save; the game dir needs `skip_opening_movies=0` in its `fallout2.cfg`. `credits.fgps`: no save.

## WM1: world map and town map (no save of its own)

Neither game saves on the world map, so `{fo2,fo1in2}/{wm1-worldmap,townmap}.fgps` load the normal
fixture (`-L fo2/arroyo-temple -l 1`, `-L fo1in2/vault13 -l 1`) and open the world map with the
harness-only host action `worldmap` (engine branch `dev/gamepad-wm1`: a map transition to the world
map, as an exit grid makes; `worldmap_all` marks every place known first). The first A on the
starting place enters its map (a new game's place is not visited yet); the second world map then
has a town map and, in Fallout 2, Klamath known.

Run them in a **private copy** of the game dir (entering writes `data/maps`), with random
encounters off so a trip is not cut short. Fallout 2 gets a new `data/config/game#patch.cfg`;
Fallout 1in2 already has one with a `[worldmap]` section, so the two lines go under it:

```sh
G=~/Games/fo-ce-dev; P=$G/fallout2-wm1     # fallout1in2: copy data/config too, link art, sound, text
mkdir -p $P && for f in $G/fallout2/*; do b=$(basename $f); case $b in data|debug.log) ;;
  fallout2.cfg|ddraw.ini) cp $(readlink -f $f) $P/ ;; *) ln -s $(readlink -f $f) $P/ ;; esac; done
cp -r $G/fallout2/data $P/data && rm -rf $P/data/SAVEGAME $P/data/savegame
mkdir -p $P/data/config && printf '[worldmap]\nencounter_fix=1\nencounter_rate=1000000\n' > $P/data/config/game#patch.cfg
$WS/fallout-gamepad/tools/fo-dev-run -g fallout2-wm1 -b $BIN -L fo2/arroyo-temple -l 1 \
  -x $WS/fallout-gamepad/harness-scripts/fo2/wm1-worldmap.fgps -o /tmp/wm1-fo2      # then rm -rf $P
```

`encounter_fix=1` makes the engine count travel updates between encounter checks and
`encounter_rate` is how many; a million is never reached on a test trip.
## `fo2/temple-fight` (X01)

The Temple of Trials foyer (map 3 of the temple, player tile 27705), **in combat on the player's
turn** with 9 AP and a Giant Ant on the next hex (27505; another at 25507): the fixture of
`fo2/x01-combat.fgps` (`-L fo2/temple-fight -l 1`). Made by `fo2/make-save-temple-fight.fgps` from
`fo2/arroyo-temple` (`-L fo2/arroyo-temple -l 1`) in a scratch game dir: through the exit grid,
towards the nearest ant until combat starts, beside it (`move_to 27705`), hold Y to end that turn,
then F6 into slot **2** on the next turn. Move `SLOT02` to `saves/fo2/temple-fight`.

## Users of the saves (X01)

- `{fo2,fo1in2}/x01-combat.fgps`: `fo2/temple-fight`, `fo1in2/scene-fight` (slot 1). The rat beside
  the player in `scene-fight` (18888) is alive (87 %, 3 AP for a punch).
- `{fo2,fo1in2}/x01-explore-attack.fgps`: `fo2/arroyo-village`, `fo1in2/junktown` (slot 1, out of
  combat): RT on the villager (No, then beside it on 20718 Yes), hold RT on Kalnor beside him
  (26908, Yes, aimed). They start a fight: scratch game dir only.
- `{fo2,fo1in2}/x01-end-combat.fgps`: `fo2/arroyo-temple`, `fo1in2/vault13` (slot 1): hold Y enters
  combat, hold Y ends it.
- `{fo2,fo1in2}/soak-enemy-turns.fgps` (T1.5): `fo2/temple-fight`, `fo1in2/scene-fight` (slot 1),
  `-t 660`. Six enemy rounds; far tiles for the zero-AP rounds: fo2 30105 then 24905, fo1in2 19900
  then 18702 (`query_path` from where the player stands, both longer than the AP). In
  `scene-fight` the rats let combat end at the start (`combat.can_end=true`), so an idle hold Y
  would end the fight: the script punches a rat once in round 1 first.
  Since B3 they also assert the turn-boundary rules at every turn start (camera recentre count,
  `context.turn_notify`, the round-3 `turn_end` clear), so they need an engine with the B3 hook
  (`dev/turn-boundary-notify`, or a `main` that has it merged). With the F1 enemy-turn tick
  (`dev/enemy-turn-tick`) the same asserts pass and `context.entered.combat.wait` reaches 6.
- `{fo2,fo1in2}/wait-live.fgps` (F1, engine branch `dev/enemy-turn-tick`, library API 4):
  `fo2/temple-fight`, `fo1in2/scene-fight` (slot 1), `-t 300`. `move_to` beyond the AP reach (fo2
  30105; fo1in2 19900 after one punch) makes the engine end the turn and the enemies close in. In
  that enemy turn (`context.base=combat.wait`) a Menu tap is dropped (`bindings.wait_dropped=1`,
  toast "Enemy turn", no options screen), and LT plus the left stick pans the camera
  (`engine.combat.wait.scrolls>0`). At the next turn nothing is carried over.
- `{fo2,fo1in2}/t32-approach.fgps` (T3.2, engine branch `dev/gamepad-approach`): `fo2/temple-fight`,
  `fo1in2/scene-fight` (slot 1). The far ant in `temple-fight` is 11 hexes away (25507; a partial
  approach of 9 to 26107); next turn the other ant is 7 hexes away (27505, landing 27305). The
  second rat in `scene-fight` is 13 hexes away (19502; 6 hexes to 19294). The fo2 dev dir has
  `running=0`, the fo1in2 one `running=1`, so the approach walks in one and runs in the other.
- `{fo2,fo1in2}/t31-combat-ap.fgps` (T3.1): `fo2/temple-fight`, `fo1in2/scene-fight` (slot 1),
  run as they are (`walk.seamless` is on by default since F2) and with `-T walk-seamless-off`.
  fo2: three pushes west put the destination on 27308 (3 hexes, 3 AP); after `host load` (Ctrl+L,
  the same slot keys) `hex_probe click=27308` walks there by the mouse's move click: 9 -> 6 AP both
  ways. fo1in2: three pushes east, 19085, 6 -> 3 AP both ways (the M02 destination).
- `{fo2,fo1in2}/t31-mouse-walk.fgps` (T3.1): `fo2/arroyo-village`, `fo1in2/junktown` (slot 1), with
  the default `walk.seamless` on. Mouse clicks (`hex_probe click=@96,0`, then `@-224,0` and a
  re-click `@-128,96` while that walk runs) leave `engine.walk.seamless.*` at 0.
- `{fo2,fo1in2}/t31-sneak-walk.fgps` (T3.1): `fo2/arroyo-village`, `fo1in2/shady-sands` (slot 1;
  not Junktown: Kalnor starts a dialogue with a sneaking player), with and without
  `-T walk-seamless-off`. Hold D-pad down sneaks; full pushes east and west then walk
  (`host.player_flags` 5) and the player still sneaks at rest (4), with four (fo2) or six (fo1in2)
  re-issues.
- `{fo2,fo1in2}/f2-overloaded-run.fgps` (F2): `fo2/overloaded`, `fo1in2/overloaded` (slot 1, below).
  Full pushes walk (`host.player_flags` 9: no `RUNNING`) and each push adds one "You are
  overloaded." (`engine.messages.count` 1 -> 2 -> 3), whatever the re-issues; a light push adds
  none. Then two mouse clicks on one tile (fo2 20916, fo1in2 27507): +1 in fo2 (`running=0`: the
  second click runs), +2 in fo1in2 (`running=1`: both clicks run).
- `{fo2,fo1in2}/r2-overloaded-midpush.fgps` (R2 F-3, engine branch `dev/animation-review-fixes`):
  `fo2/arroyo-village`, `fo1in2/junktown` (slot 1, not overloaded), with
  `FGP_DEV_OVERLOAD_AT=1:1` and an engine build carrying a local dev hook (never committed): in
  `dudeMoveToTile`, right before `dudeRegisterMove`, it counts the run repeats of a push (reset by a
  run request without `runRepeat`) and on repeat `<n>` of `FGP_DEV_OVERLOAD_AT=<pid>:<n>` adds items
  `<pid>` (`objectCreateWithProtoId` + `itemAdd`) until `critterIsEncumbered(gDude)`, logging
  `FGP_DEV_OVERLOAD_AT: added ...` to the debug log. A full push that becomes overloaded on its
  first repeat gets one "You are overloaded." (`engine.messages.count` 1 -> 2), a second push one
  more (3). Before the F-3 fix the first push printed nothing (1 -> 1 -> 2). fo1in2 pushes west
  first: the east run reaches the map-edge scroll zone and the pad stops before a repeat.
- All of these write `data/maps/*.SAV`: run them in a scratch game dir. The engine seeds its random
  numbers with the milliseconds since start, so under the harness the rolls repeat from run to run;
  the fo2 script attacks over four turns so that one punch hits.

## `fo2/overloaded`, `fo1in2/overloaded` (F2)

`fo2/arroyo-village` (player tile 20517) and `fo1in2/junktown` (27707) with the player carrying
more than the carry weight (`critterIsEncumbered`; host JSON `engine.player.encumbered=true`):
36 and 33 Leather Armor (pid 1) added to the first premade characters. Made in scratch game dirs
with a one-off engine patch (not committed, any branch): under `FGP_DEV_OVERLOAD=<pid>`,
`gamepadAdapterSafePoint` once, on the first hex-map safe point, adds that item
(`objectCreateWithProtoId` + `itemAdd`) until `critterIsEncumbered(gDude)`, plus one more. The patch
needs the host JSON field `player.encumbered` (engine branch `dev/overloaded-run`) for the make-save
check. Then:

```sh
FGP_DEV_OVERLOAD=1 $WS/fallout-gamepad/tools/fo-dev-run -g <scratch fallout2 dir> -b <patched build> \
  -L fo2/arroyo-village -l 1 -x $WS/fallout-gamepad/harness-scripts/fo2/make-save-overloaded.fgps -o /tmp/mk
mv <scratch dir>/data/savegame/SLOT02 ~/Games/fo-ce-dev/saves/fo2/overloaded
# fo1in2: -g <scratch fallout1in2 dir> -L fo1in2/junktown, fo1in2/make-save-overloaded.fgps
```

The script expects the start tile and `engine.player.encumbered=true`, then quick saves (F6) into
slot 2 ("heavy").

## `fo2/party-sulik`, `fo1in2/party-ian`, `fo2/long-speech` (S-dialog)

Fixtures of `fo2/dialog-party.fgps`, `fo1in2/dialog-party.fgps` and `fo2/dialog-paging.fgps` (all
`-l 1`). No fixture had a party member, and no early Fallout 2 reply is long enough to overflow the
speech box (four lines, about 280 characters), so a critter is put beside the player by a one-off
patch in the engine build (not committed, any branch): under `FGP_DEV_PARTY=<pid>`,
`gamepadAdapterSafePoint` once creates that critter (`objectCreateWithFrmIdProtoId`) two hexes
south-east of the player (`tileGetTileInDirection(.., ROTATION_SE, 2)`), gives it the script
`FGP_DEV_PARTY_SCRIPT=<scripts.lst line - 1>` (`objectSetScript(.., SCRIPT_TYPE_CRITTER, ..)`)
and adds it to the party (`partyMemberAdd`) unless `FGP_DEV_NO_PARTY` is set. The pid must be a
`party.txt` member for the party buttons. Then F6 into slot 2 and `SLOT02` moved out, as above.

| Save | From | Critter | Env | Made by |
|---|---|---|---|---|
| `fo2/party-sulik` | `fo2/arroyo-village` | Sulik (16777313, `kcsulik.int` = 382), party member; one step left of the automatic focus ("Arroyo Villager") | `FGP_DEV_PARTY=16777313 FGP_DEV_PARTY_SCRIPT=382` | `fo2/make-save-party.fgps` |
| `fo1in2/party-ian` | `fo1in2/vault13` | Ian (16777292, `ian.int` = 234), party member; one step right of "Bones". His script still opens with the first meeting ("What's your name?"); "I'm ..." then "What do you do here?" overflows (two pages) | `FGP_DEV_PARTY=16777292 FGP_DEV_PARTY_SCRIPT=234` | `fo1in2/make-save-party.fgps` |
| `fo2/long-speech` | `fo2/arroyo-temple` | a "Warrior" (16777219) with the temple challenger's script (`actemvil.int` = 748), not in the party; the automatic focus. "I've got some questions for you first.", then "Why do we have to fight?" overflows (two pages). It must be made before the temple is passed: in the village save the script only gives a short line | `FGP_DEV_PARTY=16777219 FGP_DEV_PARTY_SCRIPT=748 FGP_DEV_NO_PARTY=1` | `fo2/make-save-long-speech.fgps` |

Sulik reports Coward as unsupported (`party.txt`): that disposition button is disabled in his
Combat Control panel. The scripts walk the panel without pressing its buttons (`activate=none`).

## Exit grids (stick-walk)

`fo2/exit-grid-walk.fgps` (`fo2/arroyo-temple`: the "Temple: Foyer" exit grid up-left of 17488)
and `fo2/exit-grid-walk-worldmap.fgps` (`fo2/klamath-downtown`: the street's exit grids east of
25075, to the world map) walk onto an exit grid with the stick. Run them in a private game dir:
the map change writes `data/maps/*.SAV`.

## Owner saves: NCR council (stick-walk across scroll-blocker lines)

Two of the owner's own Fallout 2 saves (a Steam install with sfall and the hi-res patch), kept
only in `~/Games/fo-ce-dev/saves/fo2/` and **never committed**: anyone without them skips the two
scripts. Both are on the NCR council map (map 43, no EDG data), where lines of scroll-blocker
objects run through the building. Load them directly (no main menu):
`fo-dev-run -g fallout2 -L fo2/<save> -l <N> -x <script> -o <dir> -- --dev-load-game=<N>`.

| Save | Owner's description | Player tile | Script |
|---|---|---|---|
| `fo2/ncr-tandi-owner` | "ncr bug cant approach tanid": the hallway outside Tandi's office; Tandi at 16857 | 17659 | `fo2/ncr-tandi-walk.fgps` |
| `fo2/cant-leave-room` | "bug cant leave room": the small south-east room, its door at 21659 | 21457 | `fo2/cant-leave-room-walk.fgps` |

`fo2/ncr-tandi` is an older NCR save of the owner's (not used by a script).

## `fo2/v01-items` for the item description box

`fo2/describe.fgps` loads `fo2/v01-items` directly (`-l 27 -- --dev-load-game=27`), not through the
load screen's slot 1, so it does not collide with parallel runs that use slot 1. Then
`tools/describe-compare.py <dir>` compares the box's text with the engine's examine for each item.

## Smooth camera live checks (Task 8)

`fo2/k02-camera-px*.fgps` and `fo1in2/k02-camera-px-edg.fgps` (docs/design/smooth-camera.md
"Verification"), each with its command line in the header:

| Script | Fixture | Game dir |
|---|---|---|
| `fo2/k02-camera-px.fgps` | `fo2/arroyo-village`, slot 21, `--dev-load-game=21` | `fallout2` |
| `fo2/k02-camera-px-blocker.fgps` | `fo2/ncr-tandi-owner` (owner save, local only), slot 43 | `fallout2` |
| `fo2/k02-camera-px-exit.fgps` | `fo2/arroyo-temple`, slot 1 | private copy (map change) |
| `fo2/k02-camera-px-combat.fgps` | `fo2/temple-fight`, slot 1 | private copy |
| `fo2/k02-camera-px-elevation.fgps` | none: new game, `[start] map=vctyvlt.map` | scratch copy (as `elevator.fgps`) |
| `fo1in2/k02-camera-px-edg.fgps` | `fo1in2/junktown`, slot 1 | `fallout1in2` |

The mouse edge-scroll and hover pick in `k02-camera-px.fgps` come from `tools/fo-dev-xdrive.py`
(XTEST, cued by the script's dumps; the plan is in the script header). `tools/camera-trace-check.py
<dir> <trace>` checks the strict limit (the view never past the last grid position the engine
accepted) from the trace CSV.
