#!/bin/bash
# drive.sh : inject video into every real bars dump sequence, replay with fix3 and fix4
S=${S:-scratch/replay}; D=${D:-iq_run9}
mkdir -p $S/inj
declare -A VAR=( [real]="" [flat]="--flat" [nocfo]="--nocfo" [flatnocfo]="--flat --nocfo" )
for seq in row3_bars_noaudio row4_bars_audio row5_bars_t5584 row5_bars_t5586; do
 for v in real flat nocfo flatnocfo; do
  files=""
  for i in 0 1 2 3 4 5; do python3 -I $S/inject.py $D/${seq}_$((i%3)).bin $S/syn/il1_clean.iq $S/inj/${seq}_${v}_$i.bin $((i*300000+777)) ${VAR[$v]}; files="$files $S/inj/${seq}_${v}_$i.bin"; done
  for fx in 3 4; do timeout 120 $S/replay_fix$fx $S/inj/${seq}_${v}_fix$fx $files > $S/inj/${seq}_${v}_fix$fx.log; done
 done
done
for i in 0 1 2 3 4 5; do python3 -I $S/inject.py $S/ideal.bin $S/syn/il1_clean.iq $S/inj/ideal_$i.bin $((i*300000+777)); done
for fx in 3 4; do timeout 120 $S/replay_fix$fx $S/inj/ideal_fix$fx $S/inj/ideal_[0-5].bin > $S/inj/ideal_fix$fx.log; done
