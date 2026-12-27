#!/bin/sh
# test/sg/compare.sh NAME CART [options] -- the plugin's machine (src/sg.c,
# built for the Mac as test/sg/model.c) against MAME's SG-1000, frame by
# frame, with the kit's tools/mame-compare: the Z80's registers, all its
# memory, the video chip's RAM and registers, the sound chip's registers
# and every write to it with its time, and the pictures.
#
#   -sc            an SC-3000, with its keyboard (MAME's sc3000)
#   -frames N      frames (default 1800, 30 seconds)
#   -script FILE   input events, "frame port hex" lines (test/sg/play.txt)
#   -pixevery N    every Nth frame's picture (default 30)
#   -trace F T     instruction traces of frames F+1 to T too, MAME's and the
#                  model's, and where they first differ
#   -wav           the sound: MAME's machine to mame.wav, and the plugin's
#                  lists (the model's, lists.bin) played to the SDK's real
#                  kernel on MAME's console to plugin.wav
#                  (tools/mame-replay.sh), then both measured and compared
#                  a frame at a time (tools/wavlevel.py, soundcmp.py)
#   -turns         the mirror's sprite turns on
#   -keep          keep the dumps (300 MB a minute each)
#
# An SG-1000 has no BIOS: only the cartridge is needed. (-wav needs the
# ColecoVision's, for the console: MAME_ROMPATH.) Never put a game in the
# repository. Output in $SG_OUT/NAME, or $TMPDIR/sg-compare/NAME. MAME runs
# headless, as the kit's tools run it.
set -e
here=$(cd "$(dirname "$0")" && pwd)
kit=$(cd "$here/../.." && pwd)
die() { echo "compare.sh: $*" >&2; exit 2; }
[ $# -ge 2 ] || die "usage: compare.sh NAME CART [-sc] [-frames N] [-script FILE] [-pixevery N] [-trace F T] [-wav] [-turns] [-keep]"
name=$1; cart=$2; shift 2
[ -f "$cart" ] || die "no cartridge $cart"
sc=; keep=; frames=1800; script=; pixevery=30; tfrom=; tto=; wav=; turns=
while [ $# -gt 0 ]; do
    case $1 in
    -sc) sc=1; shift ;;
    -frames) frames=$2; shift 2 ;;
    -script) [ -f "$2" ] || die "no script $2"; script=$(cd "$(dirname "$2")" && pwd)/$(basename "$2"); shift 2 ;;
    -pixevery) pixevery=$2; shift 2 ;;
    -trace) tfrom=$2; tto=$3; shift 3 ;;
    -wav) wav=1; shift ;;
    -turns) turns=1; shift ;;
    -keep) keep=1; shift ;;
    *) die "what is $1?" ;;
    esac
done
command -v mame >/dev/null 2>&1 || die "mame isn't installed"

base=${SG_OUT:-${TMPDIR:-/tmp}/sg-compare}
out=$base/$name
rm -rf "$out"; mkdir -p "$out"
work=$base/.work
mkdir -p "$work"

# the model, built when its sources are newer
model=$work/model
srcs="$kit/src/sg.c $kit/src/sg.h $kit/lib/tms9918/tms.c $kit/lib/tms9918/mirror.c $kit/lib/ay2sn/ay2sn.c
      $kit/lib/z80/z80.c $kit/test/host/tms9918.c $here/model.c"
build=0
[ -x "$model" ] || build=1
for s in $srcs; do [ "$s" -nt "$model" ] && build=1; done
if [ $build = 1 ]; then
    # shellcheck disable=SC2086
    cc -std=c11 -O2 -g -Wall -Wextra -Wno-missing-field-initializers -DSG_TRACE \
        -I"$kit/src" -I"$kit/lib" -I"$kit/tools/mame-compare" -I"$kit/test/host" -I"$here" \
        "$kit/src/sg.c" "$kit/lib/tms9918/tms.c" "$kit/lib/tms9918/mirror.c" "$kit/lib/ay2sn/ay2sn.c" \
        "$kit/test/host/tms9918.c" "$here/model.c" -o "$model.$$"
    mv "$model.$$" "$model"
fi

cp "$cart" "$out/cart.sg"
desc=$here/sg1000.desc
[ -z "$sc" ] || desc=$here/sc3000.desc

# MAME's side. It takes some 8K cartridges for a kind its SG-1000 doesn't
# have (by their size) and stops: those it gets as 32K, filled as MAME
# fills them itself, 8K of zeros after the game and the 16K twice. The
# comparison of 0000-BFFF still checks them against the file's own.
if [ "$(wc -c < "$out/cart.sg" | tr -d ' ')" = 8192 ]; then
    python3 -I -c 'import sys; d = open(sys.argv[1], "rb").read() + bytes(8192); open(sys.argv[2], "wb").write(d + d)' \
        "$out/cart.sg" "$out/mame.sg"
else cp "$out/cart.sg" "$out/mame.sg"; fi
"$kit/tools/mame-compare/mame-dump.sh" "$desc" "$out" -roms none -media cart "$out/mame.sg" -frames "$frames" \
    -pixevery "$pixevery" ${script:+-script "$script"} ${wav:+-wav "$out/mame.wav"} >/dev/null
# the model's
"$model" "$out/cart.sg" ${sc:+-sc} -frames "$frames" -dump "$out/model.dump" -pix "$out/model.pix" -taps "$out/model.taps" \
    -pixevery "$pixevery" ${script:+-script "$script"} -lists "$out/lists.bin" -stats "$out/stats.txt" \
    -cpix "$out/console.pix" ${turns:+-turns} > "$out/model.txt"
cat "$out/model.txt"
[ -f "$out/mame.taps" ] || : > "$out/mame.taps"
status=0
python3 -I "$kit/tools/mame-compare/compare.py" "$desc" "$out/mame.dump" "$out/model.dump" \
    "$out/mame.pix" "$out/model.pix" --taps "$out/mame.taps" "$out/model.taps" --slack-us 1 > "$out/compare.txt" 2>&1 || status=$?
cat "$out/compare.txt"
if [ $status != 0 ]; then
    python3 -I "$kit/tools/png256.py" diff "$out/mame.pix" "$out/model.pix" --out "$out/first.png" > "$out/pixdiff.txt" 2>&1 || true
    head -5 "$out/pixdiff.txt"
fi

# the sound
if [ -n "$wav" ]; then
    if MAME_WAV="$out/plugin.wav" "$kit/tools/mame-replay.sh" "$out/lists.bin" "$out/replay" $((frames / 60 + 20)) \
        > "$out/replay.log" 2>&1; then
        python3 -I "$kit/tools/wavlevel.py" "$out/mame.wav" "$out/plugin.wav" | tee "$out/wavlevel.txt"
        python3 -I "$here/soundcmp.py" "$out/mame.wav" "$out/plugin.wav" | tee "$out/soundcmp.txt"
    else
        echo "sound: the replay failed ($out/replay.log)"; status=1
    fi
fi

# the traces
if [ -n "$tfrom" ]; then
    "$kit/tools/mame-compare/mame-trace.sh" "$desc" "$out/trace" -roms none -media cart "$out/mame.sg" \
        -from "$tfrom" -frames "$tto" ${script:+-script "$script"} >/dev/null
    "$model" "$out/cart.sg" ${sc:+-sc} -frames "$tto" ${script:+-script "$script"} -trace "$out/trace/model.txt" \
        -tfrom $((tfrom + 1)) -tto $((tto + 1)) -quiet
    # the registers and the PC, without MAME's interrupt lines and the frame marks
    grep -v '^--' "$out/trace/trace-z80.txt" | grep ':' | grep -v '^(' | cut -d: -f1 | sed 's/ *$//' > "$out/trace/mame.cut"
    grep -v '^--' "$out/trace/model.txt" | cut -d: -f1 > "$out/trace/model.cut"
    m=$(wc -l < "$out/trace/mame.cut" | tr -d ' ')
    d=$(cmp "$out/trace/mame.cut" "$out/trace/model.cut" 2>/dev/null | sed -n 's/.* line \([0-9]*\).*/\1/p')
    if [ -z "$d" ] && cmp -s "$out/trace/mame.cut" "$out/trace/model.cut"; then
        echo "trace: frames $((tfrom + 1))-$tto, $m instructions, the same"
    else
        echo "trace: frames $((tfrom + 1))-$tto, $m instructions in MAME's; first difference at instruction ${d:-(the end)}:"
        n=${d:-$m}
        a=$((n > 3 ? n - 3 : 1))
        sed -n "$a,$((n + 2))p" "$out/trace/mame.cut" > "$out/trace/mame.near"
        sed -n "$a,$((n + 2))p" "$out/trace/model.cut" > "$out/trace/model.near"
        diff "$out/trace/mame.near" "$out/trace/model.near" | sed 's/^/  /' || true
        status=1
    fi
fi
[ -n "$keep" ] || rm -f "$out/mame.dump" "$out/model.dump"
exit $status
