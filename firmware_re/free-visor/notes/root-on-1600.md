# Root + ADB on firmware 01.00.1600 — what we know before touching the goggles (2026-12-07)



## The mechanism is unchanged from 0700
- `adbd` already runs as root on the goggles. "Rooting" is only switching ADB ON.
- It is a **per-boot** DUML toggle, command id **100 (0x64)** — the same one we used on 0700.
  No new command id, no new USB interface, no firmware-version gate in toolya's code.
- Host tool: toolya (https://github.com/grom-labs/toolya) (`cargo build --release`, then `./target/release/toolya adb --yes --no-telemetry`).

## tinkerglass already supports 1600 upstream — verified here, not taken on trust
`contract/firmware.json` at tinkerglass commit `be72e95`:
- `"latest": "01.00.1600"`
- `firmware."01.00.1600"` -> `"status": "supported"`, `"build": "10.00.67.17"`, `"boot_start": true`
- `adb_cmd_id: 100`, with a scan list of nearby ids as fallback
- It is the ONLY entry marked `supported`; others are `untested` (ADB root reported elsewhere, build unknown).
So unlike 0700 — where we hand-made a local contract entry (commit `dbd991b` in a local tinkerglass checkout) — 1600 needs
nothing hand-made. Expect the test unit to report build `10.00.67.17`; CHECK IT, and if it differs, say so before using the entry.

## Evidence quality (be honest about this)
- tinkerglass maintainers show it: README + `docs/images/settings-on-goggles.png`, commit `fed6607`. Maintainer-shown, not third-party.
- toolya PRs #3 and #4 (author `zuim`) only self-claim "Tested on fw 01.00.1600" — no logs, no comments. **Claimed only.**
- No outside forum or Discord post with actual logs was found. That search was not exhaustive.
- So: very likely fine, documented by two independent codebases, but nobody outside the projects has shown it.
  Tracked as open doubt D20.

## Traps, carried over from 0700 unchanged
- No recovery partition on this device.
- dm-verity: never write `/system`.
- Persistent **mod boot** (not ADB) is keyed per firmware build, so any future OTA past 1600 silently drops it until a new
  contract row exists. ADB itself is per-boot anyway, so that part is unaffected.
- No account-ban requirement and no factory-reset requirement found anywhere.
