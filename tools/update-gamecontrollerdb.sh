#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.
#
# Refresh the bundled SDL_GameControllerDB (third_party/sdl_gamecontrollerdb/) from upstream,
# pinned to one commit of https://github.com/mdqinc/SDL_GameControllerDB (zlib licence).
#
#   tools/update-gamecontrollerdb.sh            re-fetch the pinned commit (COMMIT file)
#   tools/update-gamecontrollerdb.sh <sha>      pin to <sha> (full 40-hex commit id)
#   tools/update-gamecontrollerdb.sh --latest   pin to upstream's current default branch head
#
# It downloads gamecontrollerdb.txt and LICENSE at that commit, writes the commit id to COMMIT
# and to the THIRD_PARTY.md row. Review the diff, run the ci preset (the test
# "sdl2 bundled gamecontrollerdb.txt" checks SDL accepts every line for this platform), then commit.
set -eu
cd "$(dirname "$0")/.."
repo=mdqinc/SDL_GameControllerDB
dir=third_party/sdl_gamecontrollerdb

case "${1:-}" in
"") sha=$(cat "$dir/COMMIT") ;;
--latest)
    sha=$(git ls-remote "https://github.com/$repo.git" HEAD | cut -f1)
    ;;
*) sha=$1 ;;
esac
if ! printf '%s' "$sha" | grep -Eq '^[0-9a-f]{40}$'; then
    echo "update-gamecontrollerdb: '$sha' is not a full commit id" >&2
    exit 2
fi

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
for f in gamecontrollerdb.txt LICENSE; do
    curl -fsSL --proto '=https' -o "$tmp/$f" "https://raw.githubusercontent.com/$repo/$sha/$f"
done
# A sanity check before anything is replaced: mapping lines, and the zlib licence text.
lines=$(grep -c '^[0-9a-f]\{32\},' "$tmp/gamecontrollerdb.txt" || true)
if [ "$lines" -lt 100 ] || ! grep -q 'arising from the use of this software' "$tmp/LICENSE"; then
    echo "update-gamecontrollerdb: download at $sha does not look right ($lines mappings)" >&2
    exit 1
fi
cp "$tmp/gamecontrollerdb.txt" "$tmp/LICENSE" "$dir/"
printf '%s\n' "$sha" >"$dir/COMMIT"
# THIRD_PARTY.md row: "| [SDL_GameControllerDB](...) | commit `<sha>` | ..."
sed -i.bak "s/^\(| \[SDL_GameControllerDB\][^|]*| commit \`\)[0-9a-f]\{40\}/\1$sha/" THIRD_PARTY.md
rm -f THIRD_PARTY.md.bak
echo "update-gamecontrollerdb: $dir at $sha ($lines mapping lines); review 'git diff' and run the tests"
