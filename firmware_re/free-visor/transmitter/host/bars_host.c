/* Host driver: builds the same buffer as the firmware (app/src/bars_gen.c) and writes
 * int16 I,Q pairs to a file. Usage: bars_host OUT.bin [harm target_mhz dev_pp offset amp mode]
 * Prints the plan as key=value lines. */
#include <stdio.h>
#include <stdlib.h>
#include "../app/src/bars_gen.h"

int main(int argc, char **argv)
{
	static int16_t i[16380], q[16380];
	struct bars_cfg c;
	struct bars_info in;
	FILE *f;

	bars_cfg_default(&c);
	if (argc < 2) { return 2; }
	if (argc > 2) c.harmonic = atoi(argv[2]);
	if (argc > 3) c.target_mhz = atof(argv[3]);
	if (argc > 4) c.dev_pp_mhz = atof(argv[4]);
	if (argc > 5) c.offset_mhz = atof(argv[5]);
	if (argc > 6) c.amp = atoi(argv[6]);
	if (argc > 7) c.mode = atoi(argv[7]);
	if (bars_fill(&c, i, q, 16380, &in)) { fprintf(stderr, "plan failed\n"); return 1; }
	f = fopen(argv[1], "wb");
	for (size_t k = 0; k < in.n; k++) {
		int16_t w[2] = {i[k], q[k]};
		fwrite(w, 2, 2, f);
	}
	fclose(f);
	printf("n=%zu\nfs=%.1f\nfsc=%.6f\nline_s=%.9e\nlo=%d\noffset_hz=%.3f\noffset_wanted_hz=%.3f\n"
	       "rf_mhz=%.6f\ntarget_actual=%.6f\nfm_cycles=%.1f\ndev_bb=%.1f\nharm=%d\n",
	       in.n, c.fs, in.fsc_used_hz, in.line_s, in.lo_mhz, in.offset_hz, in.offset_wanted_hz,
	       in.rf_mhz, in.target_actual_mhz, in.fm_cycles, in.dev_pp_bb_hz, c.harmonic);
	return 0;
}
