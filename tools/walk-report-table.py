#!/usr/bin/env python3
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.
"""Summarise walk_route reports (fgp-route-report JSON) as one markdown table.

Usage: walk-report-table.py REPORT.json... > table.md
One row per report: map, preset, completed, bounds violations, stuck events, map changes,
overshoot (min / median / max hexes), input-to-movement latency (median / worst ms, from rest
and turns), path requests accepted, restarts per 20 hexes, pose drops per 20 hexes (steady legs;
T1.1 trace), camera steps per frame 0/1/2/3+, frame hitches. "n/a" where a report has no trace
section (reports before T1.1, or a host without player.pose). Measurements only.
"""
import json
import sys


def dist(d, unit=""):
    if not d or d["n"] == 0:
        return "-"
    return f'{d["min"]:g} / {d["median"]:g} / {d["max"]:g}{unit}'


def lat(d):
    if not d or d["n"] == 0:
        return "-"
    return f'{d["median"]:.0f} / {d["max"]:.0f}'


def pose_drops(r):
    m = r.get("motion")
    if not m or not m.get("available") or not m.get("pose_drops"):
        return "n/a"
    pd = m["pose_drops"]
    return f'{pd["per_20_hexes"]:g} (re-issue {pd["reissue_per_20_hexes"]:g})'


def cam_steps(r):
    c = r.get("camera")
    if not c:
        return "n/a"
    return " / ".join(str(n) for n in c["step_histogram"])


def main(paths):
    rows = []
    for p in paths:
        with open(p, encoding="utf-8") as f:
            r = json.load(f)
        if r.get("format") != "fgp-route-report":
            print(f"{p}: not an fgp-route-report", file=sys.stderr)
            return 2
        rows.append(r)
    order = {"walk-short": 0, "walk-medium": 1, "walk-long": 2}
    rows.sort(key=lambda r: (r["profile"] != "fo2", r["route"], order.get(r["preset"] or "", 9)))
    print("| Map | Preset | Completed | Bounds | Stuck | Map changes | Overshoot, hexes (min / median / max, n) "
          "| Latency from rest, ms (median / worst) | Latency on a turn, ms (median / worst) "
          "| Path requests accepted | Restarts per 20 hexes | Pose drops per 20 hexes | Camera steps per frame 0/1/2/3+ "
          "| Hitches (worst ms) |")
    print("|---|---|---|---|---|---|---|---|---|---|---|---|---|---|")
    for r in rows:
        o = r["overshoot_hexes"]["all"]
        pr = r["path_requests"]
        print(f'| {r["route"]} ({r["profile"]}) | {r["preset"] or "default"} | {"yes" if r["completed"] else "no"} '
              f'| {r["defects"]["bounds_violations"]} | {r["defects"]["stuck"]} '
              f'| {r["exits"]["map_changes"] + r["exits"].get("left_map", 0)} | {dist(o)} (n={o["n"]}) '
              f'| {lat(r["latency_ms"]["from_rest"])} | {lat(r["latency_ms"]["turn"])} '
              f'| {pr["accepted_share"] * 100:.1f}% of {pr["accepted"] + pr["refused"] + pr["rejected"]} '
              f'| {r["restarts"]["per_20_hexes"]:g} | {pose_drops(r)} | {cam_steps(r)} '
              f'| {r["hitches"]["count"]} ({r["hitches"]["worst_ms"]:g}) |')
    return 0


if __name__ == "__main__":
    if len(sys.argv) < 2:
        print(__doc__)
        sys.exit(2)
    sys.exit(main(sys.argv[1:]))
