#!/bin/sh
# test/sg/all.sh FOLDER [frames] -- test/sg/compare.sh on every .sg and .sc
# file in a folder of your own, two at a time, 3,600 frames each (a minute),
# with test/sg/play.txt's inputs: a line for each game, and the totals.
# Output in $SG_OUT (compare.sh), the lines in $SG_OUT/all.txt.
here=$(cd "$(dirname "$0")" && pwd)
[ -d "$1" ] || { echo "usage: all.sh FOLDER [frames]" >&2; exit 2; }
dir=$1; frames=${2:-3600}
SG_OUT=${SG_OUT:-${TMPDIR:-/tmp}/sg-compare}; export SG_OUT frames here
mkdir -p "$SG_OUT"
one() {
    g=$1; n=$(basename "$g"); n=${n%.*}
    id=$(printf '%s' "$n" | tr -c 'A-Za-z0-9\n' '_')
    sc=; case $g in *.[sS][cC]) sc=-sc ;; esac
    if "$here/compare.sh" "$id" "$g" $sc -frames "$frames" -script "$here/play.txt" > "$SG_OUT/$id.log" 2>&1; then r=identical
    elif [ -s "$SG_OUT/$id/compare.txt" ]; then
        r="DIFFERS: $(grep -v 'identical$\|the same writes\|at the same time$\|^frames' "$SG_OUT/$id/compare.txt" | head -1 | tr -s ' ')"
        case $(grep -c "[0-9]*/[0-9]* " "$SG_OUT/$id/compare.txt") in 0) r="DIFFERS" ;; esac
    else r="FAILED: $(tail -1 "$SG_OUT/$id.log")"; fi
    printf '%s\t%s\t%s\n' "$n" "$r" "$(cat "$SG_OUT/$id/stats.txt" 2>/dev/null)"
}
# (the first alone, so the model is built once)
find "$dir" -type f \( -iname '*.sg' -o -iname '*.sc' \) | sort > "$SG_OUT/games.txt"
: > "$SG_OUT/all.txt"
half() { awk -v k="$1" 'NR % 2 == k' "$SG_OUT/games.txt" | while IFS= read -r g; do one "$g" < /dev/null >> "$SG_OUT/all.txt"; done; }
"$here/compare.sh" warmup "$(head -1 "$SG_OUT/games.txt")" -frames 30 > /dev/null 2>&1
half 0 & half 1; wait
sort -o "$SG_OUT/all.txt" "$SG_OUT/all.txt"
cut -f1,2 "$SG_OUT/all.txt"
echo "$(cut -f2 "$SG_OUT/all.txt" | grep -c '^identical') of $(wc -l < "$SG_OUT/all.txt" | tr -d ' ') identical"
