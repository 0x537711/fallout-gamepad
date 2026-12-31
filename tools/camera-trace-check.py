#!/usr/bin/env python3
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.
"""Smooth-camera trace check (Task 8): python3 -I camera-trace-check.py DUMPDIR TRACE_NAME
    [--from MS] [--to MS] [-v] [-t]

Reads DUMPDIR/TRACE_NAME.trace.csv and DUMPDIR/result.json. Per sample (shown samples only):
  view motion c = -(delta anchor), off = host residual (map_offset).
  grid g = anchor - off (where the anchor would be drawn with residual 0 at the current centre).
The CSV does not log the centre tile: a centre change is inferred from a change of g (the engine
moved the grid under the view), and the accepted positions are those g values.
Strict-limit check per axis: the view (anchor a) must lie between g (current centre's grid) and the
previous distinct g on that axis (the last other centre the engine accepted), i.e. off == 0 or
a in [min(g, gprev), max(g, gprev)]. Prints violations, reversals with context, settle episodes,
frame-interval stats (move vs still); -v lists the residual 0 <-> non-0 transitions, -t the
command timeline (result.json) for orientation. Data only, no pass marks except the strict-limit
count, which must be 0 (docs/design/smooth-camera.md "Engine check (strict limits)").
"""
import csv, json, os, sys

dd, name = sys.argv[1], sys.argv[2]
lo = float(sys.argv[sys.argv.index("--from") + 1]) if "--from" in sys.argv else -1
hi = float(sys.argv[sys.argv.index("--to") + 1]) if "--to" in sys.argv else 1e18
rows = list(csv.DictReader(open(os.path.join(dd, name + ".trace.csv"))))
res = json.load(open(os.path.join(dd, "result.json")))
cmds = [(c["start_ms"], c["line"], c["command"]) for c in res["timings"]["commands"]]


def cmd_at(ms):
    cur = None
    for s, l, c in cmds:
        if s <= ms:
            cur = (l, c)
    return cur


S = []
last_p = None
for r in rows:
    t = int(r["t_us"]) / 1000.0
    if t < lo or t > hi:
        continue
    p = int(r["presented"])
    if last_p is not None and p != -1 and p == last_p:
        continue  # not shown
    last_p = p
    S.append(dict(t=t, p=p, mg=int(r["map_gen"]), tile=int(r["tile"]), at=int(r["anchor_tile"]),
                  ax=int(r["ax"]), ay=int(r["ay"]), ox=int(r["off_x"]), oy=int(r["off_y"]),
                  mode=int(r["cam_mode"]), mv=r["moving"] == "1", wsx=float(r["walk_sx"]),
                  wsy=float(r["walk_sy"]), px=float(r["pan_x"]), py=float(r["pan_y"]),
                  ctr=int(r["cam_centers_delta"]), steps=int(r["cam_scroll_steps_delta"])))
print("shown samples", len(S))
viol = []
gprev = [None, None]
gcur = [None, None]
revs = []
lastmove = [0, 0]
dts_move, dts_still = [], []
prev = None
max_abs_off = [0, 0]
for s in S:
    for i, (a, o) in enumerate(((s["ax"], s["ox"]), (s["ay"], s["oy"]))):
        max_abs_off[i] = max(max_abs_off[i], abs(o))
        g = a - o
        if prev is not None and (s["mg"] != prev["mg"] or s["at"] != prev["at"]):
            gprev[i] = None
            gcur[i] = None
        if gcur[i] is None:
            gcur[i] = g
        elif g != gcur[i]:
            gprev[i] = gcur[i]
            gcur[i] = g
        if o != 0:
            lim = (32, 24)[i]
            ok = gprev[i] is not None and min(g, gprev[i]) <= a <= max(g, gprev[i])
            if not ok or abs(o) > lim:
                viol.append((s["t"], "xy"[i], a, o, g, gprev[i]))
    if prev is not None and s["mg"] == prev["mg"] and s["at"] == prev["at"]:
        cx, cy = -(s["ax"] - prev["ax"]), -(s["ay"] - prev["ay"])
        dt = s["t"] - prev["t"]
        (dts_move if (cx or cy) else dts_still).append(dt)
        for i, c in enumerate((cx, cy)):
            if c != 0 and prev["mode"] == 0 and s["mode"] == 0 and s["ctr"] == 0:
                if lastmove[i] != 0 and (c > 0) != (lastmove[i] > 0):
                    revs.append((s["t"], "xy"[i], lastmove[i], c, s["mv"], s["ox"], s["oy"], cmd_at(s["t"])))
                lastmove[i] = c
            elif c != 0:
                lastmove[i] = c
    prev = s
print("max |off| x,y:", max_abs_off)
print("strict-limit violations:", len(viol))
for v in viol[:20]:
    print("  t=%.0f axis=%s anchor=%d off=%d g=%d gprev=%s" % v)
print("follow reversals:", len(revs))
for r in revs:
    print("  t=%.0f axis=%s prev=%d now=%d moving=%s off=(%d,%d) cmd=%s" % r)


def stats(a):
    if not a:
        return "n=0"
    a = sorted(a)
    return "n=%d mean=%.2f p50=%.2f p95=%.2f max=%.2f ms" % (len(a), sum(a) / len(a), a[len(a) // 2],
                                                              a[int(len(a) * 0.95)], a[-1])


print("frame interval, camera moving:", stats(dts_move))
print("frame interval, camera still :", stats(dts_still))
# settle episodes: residual leaving 0 / reaching 0 while the player stands
ep = []
was0 = True
for s in S:
    z = s["ox"] == 0 and s["oy"] == 0
    if was0 and not z:
        ep.append(["off", s["t"], s["mv"], cmd_at(s["t"])])
    if not was0 and z:
        ep.append(["zero", s["t"], s["mv"], cmd_at(s["t"])])
    was0 = z
print("residual 0 <-> non-0 transitions:", len(ep))
if "-v" in sys.argv:
    for e in ep:
        print("  %s t=%.0f moving=%s cmd=%s" % tuple(e))
if "-t" in sys.argv:
    for s, l, c in cmds:
        if lo <= s <= hi:
            print("  cmd %8.0f ms  line %3d  %s" % (s, l, c))
