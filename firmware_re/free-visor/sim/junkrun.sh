#!/bin/bash
# usage junkrun.sh BIN ; junk = rows_differing>100 (il=2 vs steady ref) or clr=0 after first 3 fields
# run from sim/ (patched OpenDJI demod next to sim.c)
# make the reference first: ./sim_fix il=2 harm=1 dev=6 bw=6.5 snr=35 fields=10 out=out/ref_p   (sim_fix = sim.c + patched fm_cvbs_demod.c)
for il in 1 2; do for g in 5 20 40 60; do
 ROWS=1 REF=out/ref_p.ppm timeout 120 $1 il=$il harm=1 dev=6 bw=6.5 snr=35 fields=70 cap=245760 capgap_ms=$g out=out/g_t 2>&1 | grep REFDIFF | awk -v il=$il -v g=$g '{split($4,a,"=");split($5,c,"=");n++; if(n>3&&(c[2]==0||(il==2&&a[2]>100)))b++} END{print "il="il" gap="g": fields="n" junk="b+0}'
done; done
