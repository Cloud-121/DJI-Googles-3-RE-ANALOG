# SPDX-License-Identifier: MIT
# Standalone C11 + ARM NEON Analog FPV (FM + NTSC/PAL) SDR Transceiver & Benchmark

CC ?= gcc
CFLAGS_COMMON := -std=gnu11 -O3 -Wall -Wextra -Wno-unused-parameter -Iinclude -ffast-math -fno-math-errno
LDFLAGS_COMMON := -lm -lpthread

UNAME_M := $(shell uname -m)
ifeq ($(UNAME_M),aarch64)
  CFLAGS_HOST := $(CFLAGS_COMMON) -march=armv8.2-a+fp16+dotprod
else
  CFLAGS_HOST := $(CFLAGS_COMMON) -march=native
endif

SDL_CFLAGS := $(shell pkg-config --cflags sdl2 2>/dev/null || sdl2-config --cflags 2>/dev/null)
SDL_LIBS   := $(shell pkg-config --libs sdl2 2>/dev/null || sdl2-config --libs 2>/dev/null)

# Android NDK cross-compiler for DJI Goggles 3 (4x Cortex-A55 @ 1.2 GHz, Android API 28)
NDK_ROOT ?= $(firstword $(wildcard $(HOME)/Android/Sdk/ndk/29.* $(HOME)/Android/Sdk/ndk/28.* $(HOME)/Android/Sdk/ndk/*))
NDK_CLANG := $(NDK_ROOT)/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android28-clang
CFLAGS_G3 := $(CFLAGS_COMMON) -mcpu=cortex-a55 -mtune=cortex-a55 -DANDROID_G3=1

BUILD_DIR := build
LIB_SRCS := \
	src/sa_dsp.c \
	src/sa_demod.c \
	src/sa_tx.c \
	src/sa_color.c

HOST_BINS := \
	$(BUILD_DIR)/sdr_analog_tx \
	$(BUILD_DIR)/sdr_analog_rx \
	$(BUILD_DIR)/sdr_analog_bench \
	$(BUILD_DIR)/sdr_analog_test

ifneq ($(strip $(SDL_LIBS)),)
  HOST_BINS += $(BUILD_DIR)/sdr_analog_view
endif

G3_BINS := \
	$(BUILD_DIR)/g3/sdr_analog_bench \
	$(BUILD_DIR)/g3/sdr_analog_test \
	$(BUILD_DIR)/g3/sdr_analog_rx \
	$(BUILD_DIR)/g3/sdr_analog_tx

.PHONY: all host g3 test bench g3-bench clean

all: host

host: $(HOST_BINS)

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

$(BUILD_DIR)/g3:
	mkdir -p $(BUILD_DIR)/g3

$(BUILD_DIR)/sdr_analog_tx: $(LIB_SRCS) tools/sdr_analog_tx.c include/sdr_analog.h | $(BUILD_DIR)
	$(CC) $(CFLAGS_HOST) -o $@ $(LIB_SRCS) tools/sdr_analog_tx.c $(LDFLAGS_COMMON)

$(BUILD_DIR)/sdr_analog_rx: $(LIB_SRCS) tools/sdr_analog_rx.c include/sdr_analog.h | $(BUILD_DIR)
	$(CC) $(CFLAGS_HOST) -o $@ $(LIB_SRCS) tools/sdr_analog_rx.c $(LDFLAGS_COMMON)

$(BUILD_DIR)/sdr_analog_bench: $(LIB_SRCS) tools/sdr_analog_bench.c include/sdr_analog.h | $(BUILD_DIR)
	$(CC) $(CFLAGS_HOST) -o $@ $(LIB_SRCS) tools/sdr_analog_bench.c $(LDFLAGS_COMMON)

$(BUILD_DIR)/sdr_analog_test: $(LIB_SRCS) tests/test_pipeline.c include/sdr_analog.h | $(BUILD_DIR)
	$(CC) $(CFLAGS_HOST) -o $@ $(LIB_SRCS) tests/test_pipeline.c $(LDFLAGS_COMMON)

$(BUILD_DIR)/sdr_analog_view: $(LIB_SRCS) tools/sdr_analog_view.c include/sdr_analog.h | $(BUILD_DIR)
	$(CC) $(CFLAGS_HOST) $(SDL_CFLAGS) -o $@ $(LIB_SRCS) tools/sdr_analog_view.c $(SDL_LIBS) $(LDFLAGS_COMMON)

# Cross-compile ARMv8.2-A NEON binaries for DJI Goggles 3 (e3t_zv902)
g3: $(G3_BINS)

$(BUILD_DIR)/g3/sdr_analog_bench: $(LIB_SRCS) tools/sdr_analog_bench.c include/sdr_analog.h | $(BUILD_DIR)/g3
	$(NDK_CLANG) $(CFLAGS_G3) -o $@ $(LIB_SRCS) tools/sdr_analog_bench.c -lm -ldl

$(BUILD_DIR)/g3/sdr_analog_test: $(LIB_SRCS) tests/test_pipeline.c include/sdr_analog.h | $(BUILD_DIR)/g3
	$(NDK_CLANG) $(CFLAGS_G3) -o $@ $(LIB_SRCS) tests/test_pipeline.c -lm -ldl

$(BUILD_DIR)/g3/sdr_analog_rx: $(LIB_SRCS) tools/sdr_analog_rx.c include/sdr_analog.h | $(BUILD_DIR)/g3
	$(NDK_CLANG) $(CFLAGS_G3) -o $@ $(LIB_SRCS) tools/sdr_analog_rx.c -lm -ldl

$(BUILD_DIR)/g3/sdr_analog_tx: $(LIB_SRCS) tools/sdr_analog_tx.c include/sdr_analog.h | $(BUILD_DIR)/g3
	$(NDK_CLANG) $(CFLAGS_G3) -o $@ $(LIB_SRCS) tools/sdr_analog_tx.c -lm -ldl

test: $(BUILD_DIR)/sdr_analog_test
	./$(BUILD_DIR)/sdr_analog_test

bench: $(BUILD_DIR)/sdr_analog_bench
	./$(BUILD_DIR)/sdr_analog_bench

g3-bench: g3
	adb push $(BUILD_DIR)/g3/sdr_analog_test $(BUILD_DIR)/g3/sdr_analog_bench /data/local/tmp/
	adb shell 'chmod 755 /data/local/tmp/sdr_analog_test /data/local/tmp/sdr_analog_bench && /data/local/tmp/sdr_analog_test && /data/local/tmp/sdr_analog_bench'

clean:
	rm -rf $(BUILD_DIR)
