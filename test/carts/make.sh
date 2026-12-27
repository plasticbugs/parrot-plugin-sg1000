#!/bin/sh
# test/carts/make.sh OUTDIR -- the test cartridges, from sgtest.asm (sjasmplus)
set -e
here=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$1"
one() { sjasmplus --nologo --msg=war -DKIND="$2" -DSC="$3" --raw="$out/$1" "$here/sgtest.asm"; }
out=$1
one plain.sg 0 0; one castle.sg 1 0; one ram-a.sg 2 0; one ram-b.sg 3 0
one plain.sc 0 1; one castle.sc 1 1; one basic3.sc 4 1; one music.sc 5 1
