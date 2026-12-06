# DJI Goggles 3 (e3t_zv902) Analog FPV Research — Share Bundle

Standalone analog FPV on DJI Goggles 3 with no external module. This bundle contains all reverse-engineering findings, scripts, and device artifacts.

## Start here
- `KNOWLEDGE_BASE.md` — comprehensive write-up of everything learned.
- `FINDINGS.md` — detailed findings ledger (IM*H, SDRH, device access, E3T RE).
- `NOTES.md` — original hardware/software research notes.

## Contents
- `scripts/` — Python tools:
  - `sdrh_craft.py` — SDRH parser + crafter (10/10 byte-exact round-trip).
  - `sdrh_dump.py` — SDRH field dump + checksum hunt.
  - `imah_probe.py` — IM*H parser + TBIE/UFIE key probe (plain_cksum oracle).
- `extracted/` — `prak_rsa3072_pub.bin` (PRAK RSA-3072 public key), `bootarea_imah.img` (embedded bootloader IM*H).
- `device_scripts/` — provisioning scripts, `s2_fastboot.json`, `modem_info.sh`.
- `device_bins/` — `brload`, `fastboot`, `sdr_shell` (pulled from device; DJI proprietary).
- `sdrh_samples/` — nvram backups + per-profile cp_nvram (wa520, za530_pro).
- `backups/pre_codepatch/` — device nvram backup before code-patch experiment.

## Key results
- IM*H format + memory map solved; PRAK RSA-3072 pubkey extracted.
- SDRH unsigned RAM-patch format + integrity fully solved (crafter byte-exact).
- Root ADB access; S2 DUML command map documented.
- TBIE key is an unpublished hardware secret (hard wall for full firmware replacement).
- SDRH code-region writes appear blocked by S2 bootloader (allowlist/MPU); data-region writes work.
- Visor proves a data-only path exists to latent SDR capability — TBIE not required for the goal.

## Requirements to use scripts
- Python 3 with pycryptodome (`pip install pycryptodome`).

## License
Research/educational use. DJI binaries and firmware are proprietary and not redistributed under an open license.