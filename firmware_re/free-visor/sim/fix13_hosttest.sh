#!/bin/bash
# host (x86) test build of fix13: same source with -DHOSTTEST; optional thread sanitizer: sim/fix13_hosttest.sh tsan
# Usage: sim/fix13_hosttest.sh [tsan] ; WORK=dir (default ./host13). Run $WORK/ht afterwards (see notes/decoder-fixes-11-to-14.md).
set -e
S=$(cd "$(dirname "$0")" && pwd); D=${WORK:-$PWD/host13}; mkdir -p "$D/out"
X=""; [ "$1" = tsan ] && X="-fsanitize=thread"
clang -O1 -g $X -DHOSTTEST -DODJI_DIR="\"$D/out\"" -I"$S" -w -o "$D/ht${1:+_$1}" "$S/fix13_hosttest.c" "$S/fm_cvbs_demod_fix9.c" -lm -lpthread
echo built "$D/ht${1:+_$1}"
