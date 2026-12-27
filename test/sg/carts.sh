#!/bin/sh
# test/sg/carts.sh -- the test cartridges (test/carts) against MAME's
# SG-1000 and SC-3000 with compare.sh, 600 frames each: every kind of
# cartridge the contents tell apart, the four video modes, INT, Pause, the
# controllers, the keyboard and the sound chip's writes. No game is needed.
here=$(cd "$(dirname "$0")" && pwd)
SG_OUT=${SG_OUT:-${TMPDIR:-/tmp}/sg-compare}; export SG_OUT
"$here/../carts/make.sh" "$SG_OUT/carts" || exit 1
grep -v sk1100 "$here/test.txt" > "$SG_OUT/carts/sg.txt"
bad=0
for c in plain.sg castle.sg ram-a.sg ram-b.sg plain.sc castle.sc basic3.sc music.sc; do
    n=cart-$(printf %s "$c" | tr . -)
    case $c in *.sc) o=-sc; s=$here/test.txt ;; *) o=; s=$SG_OUT/carts/sg.txt ;; esac
    if "$here/compare.sh" "$n" "$SG_OUT/carts/$c" $o -frames 600 -script "$s" > "$SG_OUT/$n.log" 2>&1; then
        echo "$c: identical ($(sed -n 's/^model: \([^,]*\),.*/\1/p' "$SG_OUT/$n.log"))"
    else
        echo "$c: DIFFERS"; grep -v 'identical$\|^model' "$SG_OUT/$n.log" | head -6; bad=1
    fi
done
exit $bad
