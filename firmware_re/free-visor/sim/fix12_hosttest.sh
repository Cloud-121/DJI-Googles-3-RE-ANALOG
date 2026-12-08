#!/bin/bash
# host (x86) test build of fix12: same source with -DHOSTTEST; optional thread sanitizer: sim/fix12_hosttest.sh tsan
# Usage: sim/fix12_hosttest.sh [tsan] ; WORK=dir (default ./host12). Run $WORK/ht afterwards (see notes/decoder-fixes-11-to-14.md).
set -e
S=$(cd "$(dirname "$0")" && pwd); D=${WORK:-$PWD/host12}; mkdir -p "$D/out"
X=""; [ "$1" = tsan ] && X="-fsanitize=thread"
clang -O1 -g $X -DHOSTTEST -DODJI_DIR="\"$D/out\"" -I"$S" -w -o "$D/ht${1:+_$1}" "$S/fix12_hosttest.c" "$S/fm_cvbs_demod_fix9.c" -lm -lpthread
echo built "$D/ht${1:+_$1}"
