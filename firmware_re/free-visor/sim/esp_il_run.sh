#!/bin/bash
# usage: cd sim && ./esp_il_run.sh   -- rebuilds esp_il_sim from the REAL transmitter/app/src/bars_gen.c, runs the frame sim,
# measurements (esp_il_check.py -> out/esp_il_report.txt), plots and decoder cases (out/esp_il_dec_*.png/.ppm).
set -e
gcc -O2 -I../transmitter/app/src -o esp_il_sim esp_il_sim.c fm_cvbs_demod.c -lm
./esp_il_sim fields=10 bw=8 snr=35 out=out/esp_il_aud dump=out/esp_il_aud.bb.bin dump80=out/esp_il_aud.iq80.bin >/dev/null
./esp_il_sim fields=10 bw=8 snr=60 audio=0 out=out/esp_il_noaud dump=out/esp_il_noaud.bb.bin dump80=out/esp_il_noaud.iq80.bin >/dev/null
python3 esp_il_check.py out/esp_il; python3 esp_il_plot.py out/esp_il 2>/dev/null
for c in "aud_bw6.5 bw=6.5 snr=35" "aud_bw8 bw=8 snr=35" "aud_bw6.5_snr15 bw=6.5 snr=15" "noaud_bw8 bw=8 snr=35 audio=0" "prog262_bw8 bw=8 snr=35 interlace=0"; do
 set -- $c; t=$1; shift; echo -n "$t: "; ./esp_il_sim fields=10 "$@" out=out/esp_il_dec_$t 2>/dev/null | grep -o 'fields_done.*clr_frac=[0-9.]*\|CLR\|BW' | tr '\n' ' '
 python3 audio_check.py out/esp_il_dec_$t.ppm; done | tee out/esp_il_decode.txt
python3 topng.py out/esp_il_dec_*.ppm
