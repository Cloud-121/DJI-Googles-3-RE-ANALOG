#!/bin/sh
# same recipe as the daemon (notes/frame-rate.md:21): clang + lld, aarch64, static, freestanding
cd "$(dirname "$0")" && clang -fuse-ld=lld --target=aarch64-linux-gnu -mcpu=cortex-a53 -O3 -Wall -Wextra -fno-stack-protector -ffreestanding -fno-builtin -nostdlib -static -Wl,--build-id=none -Wl,-z,noseparate-code -Wl,-z,max-page-size=4096 -o odji_canvas_tx odji_canvas_tx.c
