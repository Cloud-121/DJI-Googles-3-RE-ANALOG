# Sparrow2 radio images on a test unit, fw 01.00.1600 (pulled 2026-12-07 18:00 over root ADB, read-only)

Hashes: `captures/sparrow2_1600/SHA256SUMS`.
- `ap.img` 58b07400... and `l1c.img` 05563b6c... match EXACTLY OpenDJI PR #6's
  `KNOWN_PROFILE_DIGESTS[("e3t_zv902","za530_pro")]` "build 38460 (fw 01.00.1600)" (s2_ap_bringup.py in PR #6 diff,
  (PR 6 diff, s2_ap_bringup.py)). So this radio firmware is the exact build OpenDJI's contributors checked.
- PR #6 also shows 1400 == 1600 in plaintext (only the per-build re-encryption key differs), so the 1400-verified
  addresses carry over. PR #5 (MacieGx) claims live analog decode on 1600 with zero porting (R3 5732 MHz VTX).
- Open: LK tbb offset 0x6110bcc9 in 1600's bootarea.img is "pending hardware test" in PR #6 (PR #5 claims it worked).
- Run-path audit in progress -> `notes/run-on-1600.md`.
