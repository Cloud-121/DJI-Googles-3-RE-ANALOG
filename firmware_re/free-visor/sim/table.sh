#!/bin/bash
# usage: table.sh BIN tag
B=$1; T=$2
for snr in 35 15; do for bw in 5 6.5; do for dev in 4 6 8 10; do
 echo -n "snr=$snr bw=$bw dev=$dev burst=40 : "; $B burst=40 dev=$dev bw=$bw snr=$snr out=out/fix_${T}_s${snr}_b${bw}_d${dev} | grep RESULT | sed 's/.*clr_frac/clr_frac/;s/hsync_locked.*mean_burst/mean_burst/;s/ last.*//' ; done; done; done
for snr in 35 15; do echo -n "NEG burst=0 snr=$snr: "; $B burst=0 dev=8 bw=5 snr=$snr out=out/fix_${T}_nob_s$snr | grep RESULT | sed 's/.*fields_done/fd/'; done
echo -n "NEG noise only: "; $B noise=1 burst=40 dev=8 bw=5 snr=35 out=out/fix_${T}_noise | grep RESULT | sed 's/.*fields_done/fd/'
