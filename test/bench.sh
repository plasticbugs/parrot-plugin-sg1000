#!/bin/sh
# test/bench.sh CART [armcount.py options] -- the cart's time for each list
# of a game: test/bench.c built for the M33 and counted by the kit's
# tools/armcount (its venv in ARM_PY, default ~/armcount-venv). The game
# runs with test/sg/play.txt's inputs (SCRIPT=FILE for others). TURNS=1
# turns the sprite turns on. Options go to armcount.py, such as
# --lists 3600 --from 2 --profile.
#
#   test/bench.sh ~/games/game.sg --lists 3600 --from 2
#
# BENCH_HOST=1 builds it for this computer instead and runs it there (as
# fast as it goes: a check that it runs, not the cart's time).
set -e
here=$(cd "$(dirname "$0")" && pwd)
kit=$(cd "$here/.." && pwd)
cart=${1:?usage: test/bench.sh CART [armcount.py options]}
shift
[ -f "$cart" ] || { echo "bench.sh: no $cart" >&2; exit 2; }
out=${BENCH_OUT:-${TMPDIR:-/tmp}/sg-bench}
mkdir -p "$out"
python3 -I - "$cart" "${SCRIPT:-$here/sg/play.txt}" "$out/data.bin" "${TURNS:-0}" <<'PY' || exit 1
import struct, sys
cart, script, out, turns = sys.argv[1:5]
c = open(cart, "rb").read()
if len(c) % 0x4000 == 512: c = c[512:]
if len(c) > 0xC000: sys.exit("bench.sh: bigger than 48K")
s = b"".join(l for l in open(script, "rb") if not l.startswith(b"#"))[:0x4000]
flags = cart.lower().endswith(".sc") | (turns == "1") << 1
open(out, "wb").write(b"SGB1" + struct.pack("<III", len(c), len(s), flags) + c + s)
PY
srcs="$kit/src/lists.c $kit/lib/tms9918/tms.c $kit/lib/tms9918/mirror.c $kit/lib/ay2sn/ay2sn.c"
if [ -n "${BENCH_HOST:-}" ]; then
    # shellcheck disable=SC2086
    "$kit/tools/armcount/host.sh" "$out/bench" "$here/bench.c" --hot "$kit/src/sg.c" $srcs -- -I"$kit/src" -DZ80_NO_TRACE
    BENCH_DATA=$out/data.bin "$out/bench"
    exit
fi
# shellcheck disable=SC2086
"$kit/tools/armcount/build.sh" "$out/bench.elf" "$here/bench.c" --hot "$kit/src/sg.c" $srcs -- -I"$kit/src" -DZ80_NO_TRACE
"${ARM_PY:-$HOME/armcount-venv/bin/python3}" "$kit/tools/armcount/armcount.py" "$out/bench.elf" \
    --load bench_data="$out/data.bin" "$@"
