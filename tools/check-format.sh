#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.
#
# Check (or with --fix, apply) clang-format on our own sources. Vendored code is excluded.
# CLANG_FORMAT overrides the binary; by default the version pinned in ci.yml is used.
set -eu
cd "$(dirname "$0")/.."
# Without CLANG_FORMAT, use the exact version CI pins (ci.yml), installed once into a cached venv.
if [ -n "${CLANG_FORMAT:-}" ]; then
    CF="$CLANG_FORMAT"
else
    ver=$(sed -n 's/^ *CLANG_FORMAT_VERSION: *"\(.*\)"/\1/p' .github/workflows/ci.yml)
    venv="${XDG_CACHE_HOME:-$HOME/.cache}/fallout-gamepad/clang-format-$ver"
    if [ ! -x "$venv/bin/clang-format" ]; then
        echo "check-format: installing clang-format $ver into $venv" >&2
        python3 -m venv "$venv" >&2
        "$venv/bin/pip" install -q "clang-format==$ver" >&2
    fi
    CF="$venv/bin/clang-format"
fi
files=$(find include src tests tools \( -name '*.cc' -o -name '*.h' -o -name '*.c' \) | sort)
[ -n "$files" ] || exit 0
if [ "${1:-}" = "--fix" ]; then
    # shellcheck disable=SC2086
    "$CF" -i $files
else
    # shellcheck disable=SC2086
    "$CF" --dry-run --Werror $files
fi
