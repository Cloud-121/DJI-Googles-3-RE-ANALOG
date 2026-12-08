#!/bin/bash
# Build the fix9 and fix10 goggles daemons from the files in this folder (aarch64, freestanding; needs clang + lld).
# Usage: sim/build10.sh [outdir]      -> outdir/d9 (standard) and outdir/d10 (experimental)
# These are the same flags as OpenDJI's sdr/build.sh. The binaries differ from a build of the patched OpenDJI tree
# only in the source file names inside the (unstripped) symbol table; stripped, they are byte-identical.
set -e
S=$(cd "$(dirname "$0")" && pwd); D=${1:-build10}; mkdir -p "$D"
F="-fuse-ld=lld --target=aarch64-linux-gnu -mcpu=cortex-a53 -O3 -Wall -Wextra -fno-stack-protector -ffreestanding -fno-builtin -nostdlib -static -Wl,--build-id=none -Wl,-z,noseparate-code -Wl,-z,max-page-size=4096"
clang $F -I"$S" -o "$D/d9"  "$S/s2_sdr_daemon_fix9.c"  "$S/fm_cvbs_demod_fix9.c"
clang $F -I"$S" -o "$D/d10" "$S/s2_sdr_daemon_fix10.c" "$S/fm_cvbs_demod_fix9.c"
sha256sum "$D/d9" "$D/d10"
