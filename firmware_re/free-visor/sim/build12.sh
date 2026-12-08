#!/bin/bash
# Build the fix12 goggles daemon from the files in this folder (aarch64, freestanding; needs clang + lld).
# Usage: sim/build12.sh [outdir]      -> outdir/d12 (plus the earlier ones it rebuilds as a toolchain check)
# Same flags as OpenDJI's sdr/build.sh. Stripped, these binaries are byte-identical to a build of the patched OpenDJI tree
# (see decoder/README.md); unstripped they differ only in source file names inside the symbol table.
set -e
S=$(cd "$(dirname "$0")" && pwd); D=${1:-build12}; mkdir -p "$D"
F="-fuse-ld=lld --target=aarch64-linux-gnu -mcpu=cortex-a53 -O3 -Wall -Wextra -fno-stack-protector -ffreestanding -fno-builtin -nostdlib -static -Wl,--build-id=none -Wl,-z,noseparate-code -Wl,-z,max-page-size=4096"
clang $F -I"$S" -o "$D/d11" "$S/s2_sdr_daemon_fix11.c" "$S/fm_cvbs_demod_fix9.c"
clang $F -I"$S" -o "$D/d12" "$S/s2_sdr_daemon_fix12.c" "$S/fm_cvbs_demod_fix9.c"
sha256sum "$D"/d*
