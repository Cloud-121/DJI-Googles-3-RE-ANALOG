/* SPDX-License-Identifier: GPL-3.0-or-later
 * FM colour bars from the ESP32-S3 loop transmitter, with a UART shell.
 * Radio calls follow cyber-murmel/esp-sdr-zephyr samples/tx_tone. Bench use only. */
#include <stdlib.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <esp_sdr/esp_sdr.h>
#include <esp_sdr/esp_sdr_tx.h>
#include "bars_gen.h"

#define DAC_RATE ESP_SDR_RATE_80MSPS

static struct bars_cfg cfg;
static struct bars_info info;
static int gain_step; /* 0 = weakest */
static bool running, radio_ok;
static uint32_t pack_word(int16_t i, int16_t q)
{
	return esp_sdr_tx_word(i, q);
}

/* Block sequencer (interlaced field, true vertical interval). Every block is a seamless loop made by
 * bars_gen (BARS = 2 lines, LB = 1 blank line, E/B/H = half line), so any concatenation is phase
 * continuous. The DAC replays the first `count` words of a bank on each restart; the CPU writes only
 * the bank that is not playing. One field (line units: BARS 2, LB 1, E/B/H 0.5):
 *   120 x BARS (bank 0)            240.0
 *   LB + H     (bank 1, one pass)    1.5   (interlace off: LB only = 1.0)
 *   6 x E      (bank 0 head)         3.0
 *   6 x B      (bank 1 head)         3.0
 *   6 x E      (bank 0 head)         3.0
 *   12 x LB    (bank 1 head)        12.0
 *                              total 262.5 (interlace off 262.0); two fields = 525 lines.
 * Bank juggling (idle bank written while the other plays):
 *   during LB+H : E image -> bank 0 head (bars head was saved at start)
 *   during E #1 : B image (stored in bank 1 tail) -> bank 1 head
 *   during B    : nothing to do
 *   during E #2 : LB (heap) + H (bank 1 tail) -> bank 1 head
 *   during LB x12: saved bars head -> bank 0 head
 * Bank 1 tail (word offset TAIL_OFS) permanently holds B then H and is never played. */
#define FIELD_BARS_PASSES 120
#define TAIL_OFS 8192
#define E_MAX 2600  /* static buffer sizes in words; do_start checks the planned blocks fit */
#define LB_MAX 5200
static volatile bool field_run;
static int fields_mode = 1; /* 0 = plain 2-line loop, 1 = block sequencer, 2 = V-sync bank only (test) */
static struct {
	size_t bars, lb, e, b, h; /* words per block */
} blk;
static uint32_t img_e[E_MAX], img_lb[LB_MAX], img_bh[E_MAX]; /* E, LB, saved bars head */
static uint32_t *bank0, *bank1;
/* timing record (CPU cycles): worst fill time and least slack per fill phase, overruns */
static volatile uint32_t fill_max[4], slack_min[4] = {~0U, ~0U, ~0U, ~0U}, overruns;
static K_SEM_DEFINE(field_go, 0, 1);

static void wait_until(uint64_t deadline)
{
	uint64_t now = k_cycle_get_64();
	uint64_t hz = sys_clock_hw_cycles_per_sec();

	if (deadline > now + hz / 2000U) { /* more than 500 us away: sleep most of it */
		k_usleep((int32_t)((deadline - now) * 1000000U / hz) - 400);
	}
	while (k_cycle_get_64() < deadline) {
	}
}

/* Restart `bank` at cycle time t (exact spin with interrupts off for the last 200 cycles). */
static void restart_at(double t, int bank, size_t count)
{
	unsigned int key;

	wait_until((uint64_t)t - 200);
	key = irq_lock();
	while (k_cycle_get_64() < (uint64_t)t) {
	}
	if (field_run) {
		esp_sdr_tx_loop_start(bank, count);
	}
	irq_unlock(key);
}

/* Record how long fill phase `ph` took and how much of the playing block was left. */
static void note_fill(int ph, uint64_t t0, double deadline)
{
	uint64_t t1 = k_cycle_get_64();
	uint32_t used = (uint32_t)(t1 - t0);

	if (used > fill_max[ph]) {
		fill_max[ph] = used;
	}
	if (t1 >= (uint64_t)deadline) {
		overruns++;
		slack_min[ph] = 0;
	} else if ((uint32_t)((uint64_t)deadline - t1) < slack_min[ph]) {
		slack_min[ph] = (uint32_t)((uint64_t)deadline - t1);
	}
}

static void field_thread(void *a, void *b, void *c)
{
	ARG_UNUSED(a); ARG_UNUSED(b); ARG_UNUSED(c);
	for (;;) {
		k_sem_take(&field_go, K_FOREVER);
		double cps = (double)sys_clock_hw_cycles_per_sec() / 80e6; /* CPU cycles per DAC word */
		double t = (double)k_cycle_get_64();
		size_t lbh = blk.lb + (cfg.interlace ? blk.h : 0);
		uint64_t t0;

		while (field_run) {
			/* 120 x BARS */
			t += FIELD_BARS_PASSES * blk.bars * cps;
			restart_at(t, 1, lbh);
			/* LB (+H) plays from bank 1; bank 0 is idle: E over the bars head */
			t0 = k_cycle_get_64();
			t += lbh * cps;
			memcpy(bank0, img_e, blk.e * 4);
			note_fill(0, t0, t);
			restart_at(t, 0, blk.e);
			/* E x6 plays; bank 1 idle: B image from the tail to the head */
			t0 = k_cycle_get_64();
			t += 6 * blk.e * cps;
			memcpy(bank1, bank1 + TAIL_OFS, blk.b * 4);
			note_fill(1, t0, t);
			restart_at(t, 1, blk.b);
			/* B x6 plays */
			t += 6 * blk.b * cps;
			restart_at(t, 0, blk.e);
			/* E x6 plays; bank 1 idle: LB (+H) back into the head */
			t0 = k_cycle_get_64();
			t += 6 * blk.e * cps;
			memcpy(bank1, img_lb, blk.lb * 4);
			if (cfg.interlace) {
				memcpy(bank1 + blk.lb, bank1 + TAIL_OFS + blk.b, blk.h * 4);
			}
			note_fill(2, t0, t);
			restart_at(t, 1, blk.lb);
			/* LB x12 plays; bank 0 idle: restore the bars head */
			t0 = k_cycle_get_64();
			t += 12 * blk.lb * cps;
			memcpy(bank0, img_bh, blk.e * 4);
			note_fill(3, t0, t);
			restart_at(t, 0, blk.bars);
		}
	}
}
K_THREAD_DEFINE(field_tid, 2048, field_thread, NULL, NULL, NULL, K_PRIO_PREEMPT(1), 0, 0);

static int do_stop(const struct shell *sh)
{
	if (running) {
		field_run = false;
		k_msleep(45); /* let the field thread leave its field (<= 17 ms) */
		esp_sdr_tx_loop_end();
		running = false;
		shell_print(sh, "off");
	}
	return 0;
}

/* Fill all block images; bank 0 already holds the bars loop. Returns true when the sequencer can run. */
static bool seq_setup(const struct shell *sh)
{
	struct bars_cfg bc = cfg;
	struct bars_info bi;
	size_t words;
	size_t tail_words;
	static const int modes[4] = {BARS_MODE_E, BARS_MODE_B, BARS_MODE_H, BARS_MODE_LB};
	size_t nn[4];
	uint32_t *tailp;

	bank0 = esp_sdr_tx_loop_buf(0, &words);
	bank1 = esp_sdr_tx_loop_buf(1, &words);
	if (!bank0 || !bank1 || words <= TAIL_OFS) {
		return false;
	}
	tail_words = words - TAIL_OFS;
	tailp = bank1 + TAIL_OFS;
	blk.bars = info.n;
	for (int k = 0; k < 4; k++) { /* sizes first */
		bc.mode = modes[k];
		if (bars_plan(&bc, ESP_SDR_SAMPLES_MAX, &bi)) {
			return false;
		}
		nn[k] = bi.n;
	}
	blk.e = nn[0]; blk.b = nn[1]; blk.h = nn[2]; blk.lb = nn[3];
	if (blk.e > E_MAX || blk.lb > LB_MAX || blk.b + blk.h > tail_words ||
	    blk.lb + blk.h > TAIL_OFS || blk.bars < blk.e) {
		shell_error(sh, "block sizes do not fit (e %u b %u h %u lb %u)", (unsigned int)blk.e,
			    (unsigned int)blk.b, (unsigned int)blk.h, (unsigned int)blk.lb);
		return false;
	}
	bc.mode = BARS_MODE_E;  if (bars_fill_words(&bc, img_e, pack_word, E_MAX, &bi)) return false;
	bc.mode = BARS_MODE_LB; if (bars_fill_words(&bc, img_lb, pack_word, LB_MAX, &bi)) return false;
	bc.mode = BARS_MODE_B;  if (bars_fill_words(&bc, tailp, pack_word, tail_words, &bi)) return false;
	bc.mode = BARS_MODE_H;  if (bars_fill_words(&bc, tailp + blk.b, pack_word, tail_words - blk.b, &bi)) return false;
	memcpy(img_bh, bank0, blk.e * 4);               /* bars head, restored after the VI */
	memcpy(bank1, img_lb, blk.lb * 4);              /* bank 1 starts as [LB][H] */
	memcpy(bank1 + blk.lb, tailp + blk.b, blk.h * 4);
	for (int k = 0; k < 4; k++) {
		fill_max[k] = 0;
		slack_min[k] = ~0U;
	}
	overruns = 0;
	return true;
}

static int do_start(const struct shell *sh, int mode)
{
	size_t words;
	uint32_t *bank;
	int ret;

	if (!radio_ok) {
		shell_error(sh, "radio not initialised");
		return -ENODEV;
	}
	do_stop(sh);
	cfg.mode = mode;
	ret = bars_plan(&cfg, ESP_SDR_SAMPLES_MAX, &info);
	if (ret) {
		shell_error(sh, "bad parameters (harmonic 1..3, line length)");
		return ret;
	}
	ret = esp_sdr_set_freq(info.lo_mhz);
	if (ret) {
		shell_error(sh, "LO %d MHz refused: %d (S3 locks about 1828..2781 MHz)", info.lo_mhz, ret);
		return ret;
	}
	esp_sdr_tx_set_gain(gain_step);
	ret = esp_sdr_tx_loop_begin(DAC_RATE);
	if (ret) {
		shell_error(sh, "loop_begin %d", ret);
		return ret;
	}
	bank = esp_sdr_tx_loop_buf(0, &words);
	if (!bank || words < info.n) {
		esp_sdr_tx_loop_end();
		shell_error(sh, "bank too small");
		return -ENOMEM;
	}
	ret = bars_fill_words(&cfg, bank, pack_word, words, &info);
	if (ret) {
		esp_sdr_tx_loop_end();
		shell_error(sh, "bad parameters");
		return ret;
	}
	bool fields = false;
	int first = 0;

	if (mode == BARS_MODE_BARS && ESP_SDR_BANKS > 1 && fields_mode == 2) {
		struct bars_cfg vc = cfg;
		struct bars_info vi;
		uint32_t *b1 = esp_sdr_tx_loop_buf(1, &words);

		vc.mode = BARS_MODE_VI;
		if (b1 && bars_fill_words(&vc, b1, pack_word, words, &vi) == 0 && vi.n == info.n) {
			first = 1; /* test: play only the VI bank */
		}
	} else if (mode == BARS_MODE_BARS && ESP_SDR_BANKS > 1 && fields_mode == 1) {
		fields = seq_setup(sh);
	}
	ret = esp_sdr_tx_loop_start(first, info.n);
	if (ret) {
		esp_sdr_tx_loop_end();
		shell_error(sh, "loop_start %d", ret);
		return ret;
	}
	running = true;
	if (fields) {
		field_run = true;
		k_sem_give(&field_go);
		shell_print(sh, "block sequencer on: %d x BARS + VI, %s, audio %s", FIELD_BARS_PASSES,
			    cfg.interlace ? "525 lines/frame (262.5 per field)" : "262 lines per field",
			    cfg.audio_on ? "6.5 MHz on" : "off");
	}
	shell_print(sh, "ON AIR (%s): LO %d MHz + offset %.4f MHz = %.4f MHz; x%d -> %.3f MHz; "
		    "n=%u, gain step %d, fsc %.1f Hz", mode ? "carrier" : "bars", info.lo_mhz,
		    info.offset_hz * 1e-6, info.rf_mhz, cfg.harmonic, info.target_actual_mhz,
		    (unsigned int)info.n, gain_step, info.fsc_used_hz);
	return 0;
}

static int cur_mode = BARS_MODE_BARS;

static void restart_if_running(const struct shell *sh)
{
	if (running) {
		do_start(sh, cur_mode);
	}
}

static int cmd_start(const struct shell *sh, size_t argc, char **argv)
{
	cur_mode = BARS_MODE_BARS;
	return do_start(sh, cur_mode);
}

static int cmd_carrier(const struct shell *sh, size_t argc, char **argv)
{
	cur_mode = BARS_MODE_CARRIER;
	return do_start(sh, cur_mode);
}

static int cmd_stop(const struct shell *sh, size_t argc, char **argv)
{
	do_stop(sh);
	return 0;
}

static void set_preset(int harm, double target, double offset)
{
	cfg.harmonic = harm;
	cfg.target_mhz = target;
	cfg.offset_mhz = offset;
}

static int cmd_h1(const struct shell *sh, size_t argc, char **argv)
{
	double t = argc > 1 ? strtod(argv[1], NULL) : 2440.0;

	if (t < 2400.0 || t > 2483.0) {
		shell_error(sh, "h1 is for 2400..2483 MHz");
		return -EINVAL;
	}
	set_preset(1, t, 16.0);
	return cmd_start(sh, 0, NULL);
}

static int cmd_h2(const struct shell *sh, size_t argc, char **argv)
{
	set_preset(2, argc > 1 ? strtod(argv[1], NULL) : 5584.0, 16.0);
	return cmd_start(sh, 0, NULL);
}

static int cmd_h3(const struct shell *sh, size_t argc, char **argv)
{
	set_preset(3, argc > 1 ? strtod(argv[1], NULL) : 5800.0, 16.0);
	return cmd_start(sh, 0, NULL);
}

static int cmd_target(const struct shell *sh, size_t argc, char **argv)
{
	cfg.target_mhz = strtod(argv[1], NULL);
	restart_if_running(sh);
	return 0;
}

static int cmd_harm(const struct shell *sh, size_t argc, char **argv)
{
	int h = atoi(argv[1]);

	if (h < 1 || h > 3) {
		return -EINVAL;
	}
	cfg.harmonic = h;
	restart_if_running(sh);
	return 0;
}

static int cmd_dev(const struct shell *sh, size_t argc, char **argv)
{
	cfg.dev_pp_mhz = strtod(argv[1], NULL);
	restart_if_running(sh);
	return 0;
}

static int cmd_gain(const struct shell *sh, size_t argc, char **argv)
{
	int g = atoi(argv[1]), max = esp_sdr_tx_gain_max();

	if (g < 0 || g > max) {
		shell_error(sh, "gain step 0..%d", max);
		return -EINVAL;
	}
	gain_step = g;
	restart_if_running(sh);
	return 0;
}

static int cmd_pol(const struct shell *sh, size_t argc, char **argv)
{
	cfg.polarity = (argv[1][0] == '-' || argv[1][0] == 'n') ? -1 : 1;
	restart_if_running(sh);
	return 0;
}

static int cmd_fields(const struct shell *sh, size_t argc, char **argv)
{
	fields_mode = atoi(argv[1]);
	restart_if_running(sh);
	return 0;
}

static int cmd_audio(const struct shell *sh, size_t argc, char **argv)
{
	cfg.audio_on = atoi(argv[1]) ? 1 : 0;
	if (argc > 2) {
		cfg.audio_dbc = CLAMP(strtod(argv[2], NULL), -60.0, -10.0); /* sideband/carrier at the target, dB */
	}
	restart_if_running(sh);
	return 0;
}

static int cmd_interlace(const struct shell *sh, size_t argc, char **argv)
{
	cfg.interlace = atoi(argv[1]) ? 1 : 0; /* 0: 262-line fields */
	restart_if_running(sh);
	return 0;
}

static int cmd_offset(const struct shell *sh, size_t argc, char **argv)
{
	cfg.offset_mhz = strtod(argv[1], NULL);
	restart_if_running(sh);
	return 0;
}

static int cmd_amp(const struct shell *sh, size_t argc, char **argv)
{
	int a = atoi(argv[1]);

	cfg.amp = CLAMP(a, 1, 500);
	restart_if_running(sh);
	return 0;
}

static const struct { const char *name; size_t off; } knobs[] = {
	{"line_us", offsetof(struct bars_cfg, line_us)},
	{"hsync_us", offsetof(struct bars_cfg, hsync_us)},
	{"burst_start_us", offsetof(struct bars_cfg, burst_start_us)},
	{"burst_len_us", offsetof(struct bars_cfg, burst_len_us)},
	{"active_start_us", offsetof(struct bars_cfg, active_start_us)},
	{"active_end_us", offsetof(struct bars_cfg, active_end_us)},
	{"edge_us", offsetof(struct bars_cfg, edge_us)},
	{"setup_ire", offsetof(struct bars_cfg, setup_ire)},
	{"white_ire", offsetof(struct bars_cfg, white_ire)},
	{"burst_ire", offsetof(struct bars_cfg, burst_ire)},
	{"bar_level", offsetof(struct bars_cfg, bar_level)},
	{"fsc_hz", offsetof(struct bars_cfg, fsc_hz)},
};

static int cmd_set(const struct shell *sh, size_t argc, char **argv)
{
	for (size_t k = 0; k < ARRAY_SIZE(knobs); k++) {
		if (strcmp(argv[1], knobs[k].name) == 0) {
			*(double *)((char *)&cfg + knobs[k].off) = strtod(argv[2], NULL);
			restart_if_running(sh);
			return 0;
		}
	}
	shell_error(sh, "unknown knob; see 'bars status'");
	return -EINVAL;
}

static int cmd_status(const struct shell *sh, size_t argc, char **argv)
{
	shell_print(sh, "%s; target %.3f MHz, harmonic %d, offset %.3f MHz, dev p-p %.3f MHz (at target), "
		    "polarity %s, amp %d, gain step %d (max %d)", running ? "ON AIR" : "off",
		    cfg.target_mhz, cfg.harmonic, cfg.offset_mhz, cfg.dev_pp_mhz,
		    cfg.polarity > 0 ? "+ (sync tip lowest)" : "- (inverted)", cfg.amp, gain_step,
		    esp_sdr_tx_gain_max());
	shell_print(sh, "  fields %d, interlace %d, audio %d (%.2f MHz, %.0f dBc)", fields_mode, cfg.interlace,
		    cfg.audio_on, cfg.audio_mhz, cfg.audio_dbc);
	if (running && fields_mode == 1) {
		double us = 1e6 / (double)sys_clock_hw_cycles_per_sec();

		shell_print(sh, "  words bars %u lb %u e/b/h %u/%u/%u; overruns %u", (unsigned int)blk.bars,
			    (unsigned int)blk.lb, (unsigned int)blk.e, (unsigned int)blk.b,
			    (unsigned int)blk.h, (unsigned int)overruns);
		for (int k = 0; k < 4; k++) {
			shell_print(sh, "  fill phase %d: worst %.1f us, least slack %.1f us", k,
				    fill_max[k] * us, slack_min[k] == ~0U ? -1.0 : slack_min[k] * us);
		}
	}
	for (size_t k = 0; k < ARRAY_SIZE(knobs); k++) {
		shell_print(sh, "  set %s = %.4f", knobs[k].name,
			    *(double *)((char *)&cfg + knobs[k].off));
	}
	return 0;
}

SHELL_STATIC_SUBCMD_SET_CREATE(bars_cmds,
	SHELL_CMD_ARG(start, NULL, "start bars with current settings", cmd_start, 1, 0),
	SHELL_CMD_ARG(stop, NULL, "stop transmitting", cmd_stop, 1, 0),
	SHELL_CMD_ARG(carrier, NULL, "plain tone at the same target", cmd_carrier, 1, 0),
	SHELL_CMD_ARG(h1, NULL, "[MHz] bars direct, 2400..2483 (default 2440)", cmd_h1, 1, 1),
	SHELL_CMD_ARG(h2, NULL, "[MHz] bars via 2nd harmonic (default 5584)", cmd_h2, 1, 1),
	SHELL_CMD_ARG(h3, NULL, "[MHz] bars via 3rd harmonic (default 5800)", cmd_h3, 1, 1),
	SHELL_CMD_ARG(target, NULL, "<MHz> on-air target", cmd_target, 2, 0),
	SHELL_CMD_ARG(harmonic, NULL, "<1|2|3>", cmd_harm, 2, 0),
	SHELL_CMD_ARG(dev, NULL, "<MHz> p-p deviation at the target", cmd_dev, 2, 0),
	SHELL_CMD_ARG(gain, NULL, "<step> 0 = weakest", cmd_gain, 2, 0),
	SHELL_CMD_ARG(polarity, NULL, "<+|-> + = sync tip lowest freq", cmd_pol, 2, 0),
	SHELL_CMD_ARG(fields, NULL, "<0|1|2> 0 plain loop, 1 block sequencer (default), 2 V-sync bank only", cmd_fields, 2, 0),
	SHELL_CMD_ARG(audio, NULL, "<0|1> [dBc] 6.5 MHz audio subcarrier, sideband level (default 1, -25)", cmd_audio, 2, 1),
	SHELL_CMD_ARG(interlace, NULL, "<0|1> 1 = 262.5-line fields/525 lines, 0 = 262 lines (default 1)", cmd_interlace, 2, 0),
	SHELL_CMD_ARG(offset, NULL, "<MHz> wanted baseband offset", cmd_offset, 2, 0),
	SHELL_CMD_ARG(amp, NULL, "<1..500> DAC amplitude", cmd_amp, 2, 0),
	SHELL_CMD_ARG(set, NULL, "<knob> <value> timing/level knobs", cmd_set, 3, 0),
	SHELL_CMD_ARG(status, NULL, "show settings", cmd_status, 1, 0),
	SHELL_SUBCMD_SET_END);
SHELL_CMD_REGISTER(bars, &bars_cmds, "FM colour bars (bench test)", NULL);

int main(void)
{
	bars_cfg_default(&cfg);
	radio_ok = esp_sdr_init() == 0;
	printk("fpv_bars_tx: radio %s. Nothing is transmitted until 'bars start|h1|h2|h3|carrier'.\n",
	       radio_ok ? "ready" : "INIT FAILED");
	return 0;
}
