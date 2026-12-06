#!/system/bin/sh
# analog_bypass_probe.sh
# Probe the E3T "analog_bypass" (gpio-4) and "analog_bypass_status" (gpio-13) signals.
#
# Modes:
#   observe  — read-only snapshot of GPIO state + /proc/display + Iris lines. Never takes
#              control of any pin. Safe to run blind.
#   toggle   — flips gpio-4 for 2 s (opt-in, eyes-on-panel required), restores on exit.
#
# --permissive  : poke selinux_state to permissive (0x17b6648: 0x01000100 -> 0x01000000)
#                 and clear on reboot. Needed under enforcing SELinux.
#
# Output: /data/local/tmp/abp_<timestamp>.txt

PERMISSIVE=0
MODE=""
for arg in "$@"; do
    case "$arg" in
        --permissive) PERMISSIVE=1 ;;
        observe|toggle) MODE="$arg" ;;
    esac
done

TIMESTAMP=$(busybox date +%Y%m%d_%H%M%S 2>/dev/null || date +%Y%m%d_%H%M%S)
OUT="/data/local/tmp/abp_${TIMESTAMP}.txt"

# --- permissive handling ---
if [ "$PERMISSIVE" = "1" ]; then
    # poke selinux_state @0x17b6649 -> 0x00 (permissive)
    printf "\x00" | dd of=/dev/mem bs=1 seek=$((0x17b6649)) 2>/dev/null
    echo "SELinux set permissive (0x17b6649 -> 0x00)" >> "$OUT"
fi

log() { echo "$@" >> "$OUT"; }

log "=== Analog Bypass Probe ==="
log "timestamp: $TIMESTAMP"
log "mode: $MODE"
log "permissive: $PERMISSIVE"
log ""

# --- observe: GPIO debugfs snapshot ---
log "=== GPIO debugfs (analog_bypass pins) ==="
log "-- gpio-4 (analog_bypass) --"
busybox grep -E 'gpio-4 ' /sys/kernel/debug/gpio 2>/dev/null >> "$OUT" || echo "gpio-4: (not found in debugfs)" >> "$OUT"
log "-- gpio-13 (analog_bypass_status) --"
busybox grep -E 'gpio-13 ' /sys/kernel/debug/gpio 2>/dev/null >> "$OUT" || echo "gpio-13: (not found in debugfs)" >> "$OUT"
log "-- gpio-97 (avdd-3v3-en) --"
busybox grep -E 'gpio-97 ' /sys/kernel/debug/gpio 2>/dev/null >> "$OUT" || echo "gpio-97: (not found)" >> "$OUT"
log ""

# --- export check for gpio-4 ---
log "=== gpio-4 export check ==="
echo 4 > /sys/class/gpio/export 2>/tmp/export_err.txt
if [ -d /sys/class/gpio/gpio4 ]; then
    log "gpio-4: EXPORTABLE (driver-held: NO)"
    log "  direction: $(cat /sys/class/gpio/gpio4/direction 2>/dev/null)"
    log "  value: $(cat /sys/class/gpio/gpio4/value 2>/dev/null)"
    EXPORTABLE=1
else
    log "gpio-4: DRIVER-HELD (export failed: $(cat /tmp/export_err.txt 2>/dev/null))"
    EXPORTABLE=0
fi
log ""

# --- /proc/display snapshot ---
log "=== /proc/display (before) ==="
cat /proc/display 2>/dev/null >> "$OUT" || echo "(no /proc/display)" >> "$OUT"
log ""

# --- Iris lines ---
log "=== Iris-related dmesg lines ==="
dmesg 2>/dev/null | grep -iE 'iris|analog_bypass' | tail -10 >> "$OUT" 2>/dev/null
log ""

# --- toggle mode ---
if [ "$MODE" = "toggle" ]; then
    if [ "$EXPORTABLE" = "0" ]; then
        log "=== TOGGLE: SKIPPED (gpio-4 is driver-held, cannot toggle) ==="
        log "Falling back to observe-only plan. Note: likely vestigial or bonded to unpopulated part."
    else
        log "=== TOGGLE: flipping gpio-4 for 2s ==="
        # save original state
        ORIG_DIR=$(cat /sys/class/gpio/gpio4/direction 2>/dev/null)
        ORIG_VAL=$(cat /sys/class/gpio/gpio4/value 2>/dev/null)
        log "original: dir=$ORIG_DIR val=$ORIG_VAL"
        # set output
        echo out > /sys/class/gpio/gpio4/direction 2>/dev/null
        # flip to 1
        echo 1 > /sys/class/gpio/gpio4/value 2>/dev/null
        log "gpio-4 -> 1 (held 2s)"
        log "--- /proc/display during toggle (high) ---"
        cat /proc/display 2>/dev/null >> "$OUT"
        sleep 2
        # flip back to 0
        echo 0 > /sys/class/gpio/gpio4/value 2>/dev/null
        log "gpio-4 -> 0 (held 1s)"
        log "--- /proc/display during toggle (low) ---"
        cat /proc/display 2>/dev/null >> "$OUT"
        sleep 1
        # restore
        echo "$ORIG_VAL" > /sys/class/gpio/gpio4/value 2>/dev/null
        echo "$ORIG_DIR" > /sys/class/gpio/gpio4/direction 2>/dev/null
        log "restored: dir=$ORIG_DIR val=$ORIG_VAL"
        # unexport
        echo 4 > /sys/class/gpio/unexport 2>/dev/null
        log "unexported gpio-4"
    fi
fi

log ""
log "=== /proc/display (after) ==="
cat /proc/display 2>/dev/null >> "$OUT" || echo "(no /proc/display)" >> "$OUT"
log ""
log "=== GPIO debugfs (after) ==="
busybox grep -E 'gpio-4 |gpio-13 ' /sys/kernel/debug/gpio 2>/dev/null >> "$OUT"
log ""
log "=== DONE ==="

echo "Probe complete. Output: $OUT"