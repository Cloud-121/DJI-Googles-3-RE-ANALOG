#!/system/bin/sh
# analog_bypass_probe.sh
# Probe the E3T "analog_bypass" GPIO pair on DJI Goggles 3 (e3t_zv902) using ONLY
# root on the goggles. Safe-by-default: it READS state unless you pass "toggle".
#
#   gpio "analog_bypass"        -> output, currently lo   (the thing we poke)
#   gpio "analog_bypass_status" -> input,  currently lo   (hardware feedback readback)
#
# Usage (on device, as root):
#   sh analog_bypass_probe.sh                     # observe only: snapshot + live values
#   sh analog_bypass_probe.sh observe --permissive
#   sh analog_bypass_probe.sh toggle  --permissive   # also briefly flips it, then restores
#
# Everything is written to a timestamped dir under /data/local/tmp and summarised at the end.
# Nothing is left changed: an exported GPIO is restored + unexported. SELinux permissive
# (if used) clears itself on the next reboot. Reads come from debugfs, which reports the live
# value even for driver-claimed lines, so READING never needs to take control of the pin.

set -u

MODE="observe"
[ $# -ge 1 ] && [ "${1#-}" = "$1" ] && MODE="$1"
PERMISSIVE=0
for a in "$@"; do [ "$a" = "--permissive" ] && PERMISSIVE=1; done

BYPASS_LABEL="analog_bypass"
STATUS_LABEL="analog_bypass_status"
BYPASS_GPIO=4          # default global sysfs numbers; auto-corrected from debugfs below
STATUS_GPIO=13
GPIODBG=/sys/kernel/debug/gpio
RUN=/data/local/tmp/abp_$(date +%Y%m%d_%H%M%S)
mkdir -p "$RUN"

log(){ echo "$*"; }

# debugfs often needs an explicit mount on these builds
mount -t debugfs none /sys/kernel/debug 2>/dev/null

# optional SELinux permissive (RAM write to selinux_state; documented, clears on reboot)
if [ "$PERMISSIVE" = 1 ]; then
  if printf '\000' | dd of=/dev/mem bs=1 seek=$((0x17b6649)) count=1 2>/dev/null; then
    log "[*] SELinux set permissive (resets on reboot)"
  else
    log "[!] could not write selinux_state - continuing, some reads may be blocked"
  fi
fi

# live value for a gpio number, read straight from debugfs (works on driver-held lines).
# debugfs line looks like:  " gpio-4   (analog_bypass   |sysfs   ) out lo"
live_val(){ grep -E "gpio-$1[^0-9]" "$GPIODBG" 2>/dev/null | head -1 | awk '{print $NF}'; }
dbg_line(){ grep -E "gpio-$1[^0-9]" "$GPIODBG" 2>/dev/null | head -1; }

discover(){
  if [ ! -r "$GPIODBG" ]; then
    log "[!] $GPIODBG unreadable - run with --permissive. Using defaults $BYPASS_GPIO/$STATUS_GPIO."
    return
  fi
  nb=$(grep -E "$BYPASS_LABEL([^_]|\|)" "$GPIODBG" 2>/dev/null | grep -v "$STATUS_LABEL" | head -1 | sed -n 's/.*gpio-\([0-9][0-9]*\).*/\1/p')
  ns=$(grep -E "$STATUS_LABEL" "$GPIODBG" 2>/dev/null | head -1 | sed -n 's/.*gpio-\([0-9][0-9]*\).*/\1/p')
  [ -n "${nb:-}" ] && BYPASS_GPIO="$nb"
  [ -n "${ns:-}" ] && STATUS_GPIO="$ns"
}

snap(){
  tag="$1"; d="$RUN/$tag"; mkdir -p "$d"
  [ -r "$GPIODBG" ] && cp "$GPIODBG" "$d/gpio.txt" 2>/dev/null
  {
    echo "bypass(gpio-$BYPASS_GPIO): $(live_val "$BYPASS_GPIO")"
    echo "status(gpio-$STATUS_GPIO): $(live_val "$STATUS_GPIO")"
  } > "$d/analog_lines.txt"
  # DJI display proc tree - plane / VOP / source state lives here on this platform
  if [ -d /proc/display ]; then
    for f in /proc/display/*; do
      [ -r "$f" ] && { echo "== $f =="; cat "$f" 2>/dev/null; }
    done > "$d/proc_display.txt" 2>/dev/null
  fi
  ls -l /sys/class/drm 2>/dev/null > "$d/drm.txt"
  dmesg 2>/dev/null | tail -n 250 > "$d/dmesg_tail.txt"
  dmesg 2>/dev/null | grep -iE "iris|display|vop| analog|bypass|hdmi|mipi" | tail -n 80 > "$d/dmesg_disp.txt"
  log "[*] snapshot '$tag' -> $d"
}

mark(){ echo "ABP_MARK $*" > /dev/kmsg 2>/dev/null || true; }

discover
log "[*] lines: analog_bypass=gpio-$BYPASS_GPIO  analog_bypass_status=gpio-$STATUS_GPIO"
log "[*] current: bypass=$(live_val "$BYPASS_GPIO")  status=$(live_val "$STATUS_GPIO")"
log "[*] debugfs:"; dbg_line "$BYPASS_GPIO"; dbg_line "$STATUS_GPIO"

mark "BEFORE"
snap before

if [ "$MODE" = "toggle" ]; then
  log ""
  log "[!] TOGGLE MODE - have eyes on the panel output (screencast or looking in, NOT worn)."
  cur=$(live_val "$BYPASS_GPIO")
  EXPORTED=0; CTRL=0
  if [ -e "/sys/class/gpio/gpio$BYPASS_GPIO/value" ]; then
    CTRL=1
  elif echo "$BYPASS_GPIO" > /sys/class/gpio/export 2>"$RUN/export_err.txt"; then
    EXPORTED=1; CTRL=1
  fi
  if [ "$CTRL" = 0 ]; then
    log "[!] gpio-$BYPASS_GPIO is driver-held - cannot drive it from sysfs (see $RUN/export_err.txt)."
    log "    Fallback: run 'observe' under two display conditions (live video vs home UI, or"
    log "    an analog source present vs absent) and see whether status(gpio-$STATUS_GPIO) tracks it."
  else
    GDIR="/sys/class/gpio/gpio$BYPASS_GPIO"
    orig_dir=$(cat "$GDIR/direction" 2>/dev/null)
    orig_val=$(cat "$GDIR/value" 2>/dev/null)
    log "[*] sysfs control OK (orig dir=$orig_dir val=$orig_val)"
    echo out > "$GDIR/direction" 2>/dev/null
    newv=1; [ "$cur" = "hi" ] && newv=0
    mark "TOGGLE to $newv"
    echo "$newv" > "$GDIR/value" 2>/dev/null
    log "[*] drove gpio-$BYPASS_GPIO = $newv - holding 2s, watch the display now..."
    sleep 2
    snap during
    log "[*] status during: $(live_val "$STATUS_GPIO")"
    [ -n "${orig_val:-}" ] && echo "$orig_val" > "$GDIR/value" 2>/dev/null
    [ "${orig_dir:-}" = "in" ] && echo in > "$GDIR/direction" 2>/dev/null
    [ "$EXPORTED" = 1 ] && echo "$BYPASS_GPIO" > /sys/class/gpio/unexport 2>/dev/null
    log "[*] restored (dir=${orig_dir:-?} val=${orig_val:-?}); unexported=$EXPORTED"
  fi
fi

mark "AFTER"
snap after

log ""
log "===== SUMMARY ====="
b_stat=$(sed -n 's/^status.*: //p' "$RUN/before/analog_lines.txt")
a_stat=$(sed -n 's/^status.*: //p' "$RUN/after/analog_lines.txt")
log "status(gpio-$STATUS_GPIO): before=$b_stat  after=$a_stat"
if [ -f "$RUN/during/analog_lines.txt" ]; then
  d_stat=$(sed -n 's/^status.*: //p' "$RUN/during/analog_lines.txt")
  log "status(gpio-$STATUS_GPIO) during toggle: $d_stat"
fi
if [ -f "$RUN/before/proc_display.txt" ] && [ -f "$RUN/after/proc_display.txt" ]; then
  log "-- /proc/display diff (before vs after) --"
  diff "$RUN/before/proc_display.txt" "$RUN/after/proc_display.txt" 2>/dev/null | head -40
fi
if [ -f "$RUN/during/proc_display.txt" ]; then
  log "-- /proc/display diff (before vs DURING toggle) --"
  diff "$RUN/before/proc_display.txt" "$RUN/during/proc_display.txt" 2>/dev/null | head -40
fi
log "-- new dmesg lines after the run --"
diff "$RUN/before/dmesg_tail.txt" "$RUN/after/dmesg_tail.txt" 2>/dev/null | grep '^>' | head -30
log ""
log "Full capture: $RUN"
log "Pull it with:  adb pull $RUN"
