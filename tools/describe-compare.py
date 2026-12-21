#!/usr/bin/env python3
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.
"""Compare the item description box with the engine's own examine (harness-scripts/fo2/describe.fgps).

For every NAME.state.json in DIR that has NAME-examined.host.json beside it: the box's text before
the press (modules.describe.text) must equal what the engine's mouse examine gave its stats panel
after A (inv.examined in the host JSON), line for line.

Usage: tools/describe-compare.py DIR     Exit: 0 all equal, 1 a difference or nothing compared.
"""
import json
import os
import sys


def main():
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    d = sys.argv[1]
    compared = failed = 0
    for name in sorted(os.listdir(d)):
        if not name.endswith(".state.json") or "-examined" in name:
            continue
        base = name[: -len(".state.json")]
        host_path = os.path.join(d, base + "-examined.host.json")
        if not os.path.exists(host_path):
            continue
        with open(os.path.join(d, name)) as f:
            box = json.load(f)["modules"]["describe"]
        with open(host_path) as f:
            examined = json.load(f)["inv"]["examined"]
        compared += 1
        ok = box["shown"] and box["text"] == examined
        failed += 0 if ok else 1
        print("%s %s" % ("ok  " if ok else "DIFF", base))
        for line in box["text"].split("\n"):
            print("      box    | " + line)
        if not ok:
            for line in examined.split("\n"):
                print("      engine | " + line)
    print("%d compared, %d different" % (compared, failed))
    return 0 if compared and not failed else 1


if __name__ == "__main__":
    sys.exit(main())
