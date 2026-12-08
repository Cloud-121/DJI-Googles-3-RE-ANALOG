#!/bin/bash
# usage: cases_fix2.sh BIN   -- decoder-fix2 pass/fail cases (run in sim/). Exit 1 on any FAIL.
B=${1:-./sim_fix}; rc=0
chk(){ if [ "$2" = ok ]; then echo "PASS $1"; else echo "FAIL $1 ($3)"; rc=1; fi; }
# 1. ESP signal (262 lines, EQ+broad VI): colour locked, hsync locked, 8 fields
r=$($B burst=40 dev=6 bw=5 snr=35 pat=0:128,4:3 fields=8 out=out/fix2_esp | grep RESULT)
echo "$r" | grep -q "CLR" && echo "$r" | grep -q "hsync_locked=1" && echo "$r" | grep -q "fields_done=8" && chk esp ok || chk esp bad "$r"
# 2. interlaced serrated input: both fields land in the same rows, first/last marker rows exactly 0 and 239, no black rows, 7 stable fields
o=$(ROWS=1 $B il=1 harm=1 dev=6 bw=6.5 snr=35 fields=10 out=out/fix2_il | grep '^field' | tail -6)
[ "$(echo "$o" | grep -c 'first=0 last=239, black rows=0')" = 6 ] && chk interlaced ok || chk interlaced bad "$o"
# 3. 6.5 MHz audio at -25 dBc (bw 6.5 and 8): colour locked, luma stddev in bars < 3 grey levels
for bw in 6.5 8; do
 $B il=1 harm=1 dev=6 bw=$bw snr=35 fields=10 audio_dbc=-25 out=out/fix2_aud_bw$bw | grep -q "CLR" || { chk audio_bw$bw bad "no colour"; continue; }
 s=$(python3 audio_check.py out/fix2_aud_bw$bw.ppm | grep -o 's[0-9.]*' | tr -d s | sort -n | tail -1)
 python3 -c "import sys;sys.exit(0 if float('$s')<3 else 1)" && chk audio_bw$bw ok || chk audio_bw$bw bad "stddev $s"
done
exit $rc
