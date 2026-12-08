#!/bin/bash
# usage: cd sim && ./harm_run.sh  -> builds harm_sim (esp_il_sim + re-quantise/impair/square), runs all cases x audio, writes out/harm/summary.txt
set -e
gcc -O2 -I../transmitter/app/src -o harm_sim harm_sim.c fm_cvbs_demod.c -lm
mkdir -p out/harm
CASES=(
"ideal ideal=1"
"q100 qamp=100"
"q300 qamp=300"
"q1000 qamp=1000"
"q100_imb1 qamp=100 imb=1"
"q100_imb3 qamp=100 imb=3"
"q100_leak30 qamp=100 leak_dbc=-30"
"q100_cub qamp=100 cubic=0.05"
"q100_all qamp=100 imb=2 leak_dbc=-30 cubic=0.05"
"ideal_leak30 ideal=1 leak_dbc=-30"
"ideal_imb3 ideal=1 imb=3"
"ideal_cub ideal=1 cubic=0.05"
"ideal_all ideal=1 imb=2 leak_dbc=-30 cubic=0.05"
"fixA_dither qamp=100 dither=1"
"fixB_phopt qamp=100 phopt=1"
"fixC_leak30_phopt qamp=100 phopt=1 leak_dbc=-30"
)
AUD=("off audio=0" "m25 audio_dbc_gen=-25" "m30 audio_dbc_gen=-30" "m35 audio_dbc_gen=-35")
jobs=()
for c in "${CASES[@]}"; do for a in "${AUD[@]}"; do set -- $c; cn=$1; shift; ca="$*"; set -- $a; an=$1; shift; aa="$*"
 jobs+=("./harm_sim fields=10 bw=8 snr=35 $ca $aa out=out/harm/${cn}__$an dump=out/harm/${cn}__$an.bin >/dev/null 2>&1 && python3 harm_check.py ${cn}__$an > out/harm/${cn}__$an.txt"); done; done
printf '%s\n' "${jobs[@]}" | xargs -P 6 -I{} bash -c '{}'
cat out/harm/*__*.txt | sort -t_ -k1,1 -s > out/harm/summary.txt
