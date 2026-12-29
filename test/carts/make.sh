#!/bin/sh
# test/carts/make.sh OUTDIR -- the test cartridges, from sgtest.asm. Without
# sjasmplus they come from built.zip, which has the same files built already.
# With it, they are built and must be the same as those. After a change to
# sgtest.asm: BUILT=skip test/carts/make.sh DIR, and put DIR's files in built.zip.
set -e
here=$(cd "$(dirname "$0")" && { pwd -W 2>/dev/null || pwd; })      # (-W: Git Bash, a path Windows programs can read)
out=$1
mkdir -p "$out"
if ! command -v sjasmplus >/dev/null 2>&1; then
    python3 -m zipfile -e "$here/built.zip" "$out"
    exit 0
fi
one() { sjasmplus --nologo --msg=war -DKIND="$2" -DSC="$3" --raw="$out/$1" "$here/sgtest.asm"; }
one plain.sg 0 0; one castle.sg 1 0; one ram-a.sg 2 0; one ram-b.sg 3 0
one plain.sc 0 1; one castle.sc 1 1; one basic3.sc 4 1; one music.sc 5 1
[ "${BUILT:-}" = skip ] && exit 0
python3 - "$here/built.zip" "$out" <<'P'
import os, sys, zipfile
z = zipfile.ZipFile(sys.argv[1])
bad = [n for n in z.namelist() if z.read(n) != open(os.path.join(sys.argv[2], n), "rb").read()]
sys.exit("built.zip isn't up to date: " + " ".join(bad) if bad else 0)
P
