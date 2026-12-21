#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.
#
# Feel values live in data/tunables.json, never in code (architecture §3.15, tasks.md rule 5).
# This check greps the feel modules' sources for numeric literals. Allowed without comment:
# 0 and 1 (any spelling: 0.0, 1.0f, 1u ...). Anything else must be listed, with a reason, in
# tools/feel-literals.allow:
#
#   <path relative to the root>  <literal as written>  <reason, at least one word>
#
# Comments, string/char literals and preprocessor lines are ignored.
#
# Usage: tools/check-feel-literals.sh [ROOT]     (ROOT defaults to the repository)
# Exit:  0 clean, 1 literals found or a bad allowlist entry.
set -eu
ROOT="${1:-$(cd "$(dirname "$0")/.." && pwd)}"
cd "$ROOT"

# Feel modules (architecture §3 module list): files or directories under src/. Add new feel
# modules here. overlay/focusframe.cc joins once it reads its colour/nudge from the registry.
FEEL_PATHS="
src/device/device.cc
src/input
src/context
src/world
src/widgets/wheel.cc
src/focus/runtime.cc
src/focus/fallback.cc
src/pointer
"

files=""
for p in $FEEL_PATHS; do
    if [ -d "$p" ]; then
        files="$files $(find "$p" \( -name '*.cc' -o -name '*.h' \) | sort | tr '\n' ' ')"
    elif [ -f "$p" ]; then
        files="$files $p"
    fi
done

ALLOW="tools/feel-literals.allow"
[ -f "$ALLOW" ] || ALLOW=/dev/null

# shellcheck disable=SC2086
exec perl -e '
use strict; use warnings;
my $allow = shift @ARGV;
my (%ok, $bad);
open(my $a, "<", $allow) or die "$allow: $!\n";
while (my $l = <$a>) {
    next if $l =~ /^\s*(#|$)/;
    my ($path, $lit, $why) = split(" ", $l, 3);
    if (!defined $why || $why !~ /\w/) {
        print STDERR "$allow:$.: entry needs <path> <literal> <reason>\n"; $bad = 1; next;
    }
    $ok{"$path\0$lit"} = 1;
}
my $n = 0;
for my $f (@ARGV) {
    open(my $h, "<", $f) or die "$f: $!\n";
    my $src = do { local $/; <$h> };
    # Blank out comments, strings and char literals, keeping newlines for line numbers.
    $src =~ s{(/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\\n])*"|\x27(?:\\.|[^\x27\\\n])*\x27)}
             { (my $s = $1) =~ s/[^\n]/ /g; $s }gse;
    my $ln = 0;
    for my $line (split /\n/, $src, -1) {
        $ln++;
        next if $line =~ /^\s*#/;
        while ($line =~ /(?<![\w.])((?:0[xX][0-9a-fA-F]+|\d+\.?\d*(?:[eE][-+]?\d+)?|\.\d+(?:[eE][-+]?\d+)?)[fFuUlL]*)(?![\w.])/g) {
            my $lit = $1;
            (my $num = $lit) =~ s/[fFuUlL]+$// unless $lit =~ /^0[xX]/;
            next if $lit !~ /^0[xX]/ && ($num == 0 || $num == 1);
            next if $ok{"$f\0$lit"};
            print "$f:$ln: numeric literal \x27$lit\x27 in a feel module; read it from the tunables registry (data/tunables.json) or list it in tools/feel-literals.allow with a reason\n";
            $n++;
        }
    }
}
print "check-feel-literals: $n literal(s) found\n" if $n;
exit(($n || $bad) ? 1 : 0);
' "$ALLOW" $files
