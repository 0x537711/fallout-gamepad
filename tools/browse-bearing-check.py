#!/usr/bin/env python3
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.
"""Independent check of LB browse picks (src/world/select.h "THE RULE").

Reads the dump dir of harness-scripts/fo2/browse-bearing.fgps: bb-scene.scene.json (player and
candidates) and bb-<dir>.state.json after each LB + stick release. Recomputes, without the
library (origin: the player's hot point from its sprite rect; points: the candidates' hot
points), which candidate the rule names for each of the eight stick directions and compares it
with the focus the game ended up with.

Usage: browse-bearing-check.py DUMP_DIR [--max-angle 45] [--tie 3]
Exit 0 when every direction matches.
"""
import argparse
import json
import math
import os
import sys

DIRS = [("n", 0), ("ne", 45), ("e", 90), ("se", 135), ("s", 180), ("sw", 225), ("w", 270),
        ("nw", 315)]


def bearing(dx, dy):
    """Degrees clockwise from screen-up (+y is down)."""
    return math.degrees(math.atan2(dx, -dy)) % 360


def ang_dist(a, b):
    d = abs(a - b) % 360
    return 360 - d if d > 180 else d


def origin(scene):
    """select.h "origin": the player's own hot point (middle column, 3/5 down its sprite)."""
    p = scene["player"]
    r = p.get("rect")
    if r and r["w"] > 0 and r["h"] > 0:
        return r["x"] + (r["w"] - 1) // 2, r["y"] + (r["h"] - 1) * 3 // 5
    return p["x"], p["y"]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("dump_dir")
    ap.add_argument("--max-angle", type=float, default=45)
    ap.add_argument("--tie", type=float, default=3)
    a = ap.parse_args()
    scene = json.load(open(os.path.join(a.dump_dir, "bb-scene.scene.json")))
    ox, oy = origin(scene)
    things = []
    for c in scene["candidates"]:
        if "interactable" not in c.get("sets", []):
            continue
        dx, dy = c["hot"]["x"] - ox, c["hot"]["y"] - oy
        things.append({"handle": c["handle"], "name": c["name"], "deg": bearing(dx, dy),
                       "dist": math.hypot(dx, dy), "hex": c.get("hex_distance", 0)})
    things.sort(key=lambda t: (t["dist"], t["hex"], t["deg"], int(t["handle"], 16)))
    print(f"origin ({ox}, {oy}); {len(things)} candidates")
    for t in things:
        print(f"  {t['handle']:>6} {t['name'][:28]:28} bearing {t['deg']:6.1f}  {t['dist']:6.1f} px")
    prev = json.load(open(os.path.join(a.dump_dir, "bb-start.state.json")))
    prev_h = prev["modules"]["world_focus"]["handle"]
    bad = 0
    for name, deg in DIRS:
        best = min((ang_dist(deg, t["deg"]) for t in things), default=999)
        want = None
        if best <= a.max_angle:
            for t in things:  # distance order: the first near-tie is the nearest
                d = ang_dist(deg, t["deg"])
                if d <= best + a.tie and d <= a.max_angle:
                    want = t
                    break
        st = json.load(open(os.path.join(a.dump_dir, f"bb-{name}.state.json")))
        wf = st["modules"]["world_focus"]
        got_h = wf["handle"]
        want_h = want["handle"] if want else prev_h
        ok = got_h == want_h
        bad += not ok
        wn = f"{want['name']} ({want['deg']:.1f} deg)" if want else "nothing (focus unchanged)"
        print(f"{'OK ' if ok else 'BAD'} stick {name:>2} {deg:3d}: rule -> {wn}; "
              f"game chose {wf.get('name', '')} [{got_h}]")
        prev_h = got_h
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
