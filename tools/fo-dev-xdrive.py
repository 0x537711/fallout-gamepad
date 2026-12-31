#!/usr/bin/env python3
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.
"""Outside driver for fo-dev-run harness scripts: real mouse input (XTEST), screenshots and the
game's CPU time, cued by the script's dumps (smooth-camera Task 8, harness-scripts/fo2/k02-*.fgps).

usage: fo-dev-run ... -o OUTDIR > OUTDIR/run.out &  python3 -I fo-dev-xdrive.py OUTDIR PLAN.json
PLAN = {"<dump name>": [[action, args...], ...], ...}: the actions run once OUTDIR/<dump name>.host.json
exists (the script's `dump <name>`), so the script waits after such a dump for them to finish.
The display comes from FO_DEV_DISPLAY= in OUTDIR/run.out (fo-dev-run's stdout); window coordinates
are relative to the largest mapped top-level window (the game). Log: OUTDIR/driver.log.
actions:
  move X Y                      pointer to (X, Y)
  edge right|left|top|bottom MS  pointer on that window edge for MS ms (the engine's edge scroll),
                                then back inside
  sleep MS
  shot NAME                     import -window root -> OUTDIR/NAME.png (Xephyr has no cursor in it)
  cpu LABEL                     log utime+stime of the game process (seconds) and a monotonic time
  hover SCENE MS NAME           first on-screen container/scenery candidate of OUTDIR/SCENE.scene.json
                                (`snapshot scene SCENE`): right click (arrow mode), pointer on its
                                sprite rect centre, wait MS, shot NAME, right click back
Requires python3-xlib and ImageMagick (import).
"""
import json, os, re, subprocess, sys, time

if len(sys.argv) != 3 or not os.path.isdir(sys.argv[1]) or not os.path.isfile(sys.argv[2]):
    sys.exit("usage: fo-dev-xdrive.py OUTDIR PLAN.json  (OUTDIR: fo-dev-run's -o dir, with its "
             "stdout in OUTDIR/run.out; PLAN: see the header)")
outdir, plan = sys.argv[1], json.load(open(sys.argv[2]))
log = open(os.path.join(outdir, "driver.log"), "a")


def L(*a):
    s = "%.3f %s" % (time.time(), " ".join(str(x) for x in a))
    log.write(s + "\n")
    log.flush()


disp = None
t0 = time.time()
while disp is None and time.time() - t0 < 60:
    try:
        m = re.search(r"FO_DEV_DISPLAY=(:\d+)", open(os.path.join(outdir, "run.out")).read())
        if m:
            disp = m.group(1)
    except OSError:
        pass
    time.sleep(0.05)
if disp is None:
    L("no display")
    sys.exit(1)
if int(disp[1:]) < 100:
    # fo-dev-run's Xephyr is always :100 or above; anything lower is a real desktop
    L("refused display", disp)
    sys.exit("fo-dev-xdrive: refusing display %s (fo-dev-run uses :100 and above)" % disp)
L("display", disp)

from Xlib import display as xdisplay, X
from Xlib.ext import xtest

d = xdisplay.Display(disp)
root = d.screen().root


def game_pid():
    for p in os.listdir("/proc"):
        if not p.isdigit():
            continue
        try:
            if not open("/proc/%s/comm" % p).read().startswith("fallout2-ce"):
                continue
            env = open("/proc/%s/environ" % p, "rb").read().split(b"\0")
            # fo-dev-run runs the game from its shadow dir; other games on the machine are not ours
            if ("DISPLAY=" + disp).encode() in env and os.readlink("/proc/%s/cwd" % p).startswith(
                    os.path.join(os.environ.get("TMPDIR", "/tmp"), "fo-dev-run.")):
                return int(p)
        except OSError:
            pass
    return None


def win_geom():
    best = None
    for w in root.query_tree().children:
        try:
            g = w.get_geometry()
            a = w.get_attributes()
        except Exception:
            continue
        if a.map_state != X.IsViewable:
            continue
        if best is None or g.width * g.height > best[2] * best[3]:
            best = (g.x, g.y, g.width, g.height)
    return best


def move(x, y):
    xtest.fake_input(d, X.MotionNotify, x=int(x), y=int(y))
    d.sync()


def cpu(pid):
    f = open("/proc/%d/stat" % pid).read().rsplit(")", 1)[1].split()
    return int(f[11]) + int(f[12])  # utime + stime, clock ticks


pid = None
fired = set()
tick = os.sysconf("SC_CLK_TCK")
while len(fired) < len(plan):
    if pid is None:
        pid = game_pid()
        if pid:
            L("pid", pid)
    if pid and not os.path.exists("/proc/%d" % pid):
        L("game gone")
        break
    for mk, acts in plan.items():
        if mk in fired or not os.path.exists(os.path.join(outdir, mk + ".host.json")):
            continue
        fired.add(mk)
        L("marker", mk)
        g = win_geom()
        L("window", g)
        gx, gy, gw, gh = g
        for a in acts:
            op = a[0]
            if op == "move":
                move(gx + a[1], gy + a[2])
                L("move", a[1], a[2])
            elif op == "edge":
                side, ms = a[1], a[2]
                cx, cy = gw // 2, gh // 3
                pos = {"right": (gw - 1, cy), "left": (0, cy), "top": (cx, 0), "bottom": (cx, gh - 1)}[side]
                move(gx + pos[0], gy + pos[1])
                L("edge-in", side, pos)
                time.sleep(ms / 1000.0)
                move(gx + cx, gy + cy)
                L("edge-out", side)
            elif op == "sleep":
                time.sleep(a[1] / 1000.0)
            elif op == "shot":
                p = os.path.join(outdir, a[1] + ".png")
                subprocess.run(["import", "-display", disp, "-window", "root", p])
                L("shot", p)
            elif op == "hover":
                sc = json.load(open(os.path.join(outdir, a[1] + ".scene.json")))
                cands = [c for c in sc["candidates"] if "on_screen" in c.get("flags", []) and c["kind"] in ("container", "scenery")
                         and 100 < c["rect"]["x"] < gw - 100 and 60 < c["rect"]["y"] < gh - 160]
                if not cands:
                    L("hover: no candidate")
                    continue
                c = cands[0]
                hx, hy = c["rect"]["x"] + c["rect"]["w"] // 2, c["rect"]["y"] + c["rect"]["h"] // 2
                L("hover target", c["name"], c["tile"], c["rect"], "at", hx, hy)
                move(gx + hx + 40, gy + hy)
                time.sleep(0.1)
                xtest.fake_input(d, X.ButtonPress, 3); d.sync(); time.sleep(0.05)
                xtest.fake_input(d, X.ButtonRelease, 3); d.sync(); time.sleep(0.2)
                move(gx + hx, gy + hy)
                L("hover at", hx, hy)
                time.sleep(a[2] / 1000.0)
                p = os.path.join(outdir, a[3] + ".png")
                subprocess.run(["import", "-display", disp, "-window", "root", p])
                L("shot", p)
                move(gx + hx + 40, gy + hy)
                time.sleep(0.1)
                xtest.fake_input(d, X.ButtonPress, 3); d.sync(); time.sleep(0.05)
                xtest.fake_input(d, X.ButtonRelease, 3); d.sync()
            elif op == "cpu":
                L("cpu", a[1], cpu(pid) / tick, time.monotonic())
    time.sleep(0.005)
L("done")
