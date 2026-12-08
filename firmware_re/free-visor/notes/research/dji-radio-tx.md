# Can a DJI O4 Air Unit Pro / Goggles 3 radio TRANSMIT arbitrary I/Q (analog FM colour-bar video, 5645-5945 MHz)?

Scope: read-only research, no device touched. Sources: upstream repos (read in full unless noted) and web (fpvwiki.co.uk, fccid.io; some read as tool-summarised snippets, marked). Prior notes: earlier private research (already covers ESP32/VTX/SDR-dongle routes; not repeated here).

## Answer, short

**Research project, not "works now."** OpenDJI (`LAP87/OpenDJI`, upstream) proves RECEIVE-side raw I/Q access on the Goggles' Sparrow2 ("S2") RF die is live, including tuning across the exact band the brief asks about. It does **not** show TX: the project's own code *names* a TX DFE register block that sits right next to the RX one it uses, and then explicitly blocks writes to it. Nobody in this ecosystem has reverse-engineered what writing those registers does, what DMA/sample format a TX path would want, or how to release/arm the TX core. That is the concrete gap — not a claim that TX is impossible, but that it is unexplored and deliberately fenced off.

## What is proven live (RX), read in full in `OpenDJI/findings/sdr/`

- `rxdfe-and-iq-streaming.md` (95 lines, read in full) + `sdr/s2_ap_hook.c` (892 lines, targeted read of lines 150-175, rest enumerated/grepped not fully read):
  - A volatile, unsigned Cortex-M7 blob is loaded into free AP ITCM `0x00051000` on the Sparrow2 die's AP core, confirmed live on retail Goggles N3 (`e3t_zv300`, fw 01.00.0900) and Goggles 3 (`e3t_zv902`, fw 01.00.1400). It opens an unused CherryUSB interface (`usb0bulk10`) and streams raw RXDFE I/Q to the host at up to **25.52 MB/s** live (`rxdfe-and-iq-streaming.md:6`).
  - Live 2x2 MIMO raw I/Q capture rates: 20 MHz filtered = 30.72 MSPS/antenna; 10 MHz filtered = 15.36 MSPS/antenna ("ideal for 8 MHz analog FPV video"); 20 MHz raw ADC = 61.44 MSPS/antenna (`rxdfe-and-iq-streaming.md:8-10`).
  - Tuning (`CMD_TUNE_5G`) covers an expanded Band 4 **5470.5-5969.5 MHz continuous, 0.5 MHz raster**, explicitly including Boscam E4-E8 **5645-5945 MHz** — exactly the band range in the brief (`rxdfe-and-iq-streaming.md:12`).
  - Sample format for RX: 8 bytes/pair, two little-endian int16 complex words (ANT2/ANT3) (same file, sample-format section, read in full).

- `sparrow2-architecture.md` (80 lines, read in full): Sparrow2 die enumerates on the goggles' internal USB 3.0 bus as `2ca3:1020` ("C5"), 11 vendor interfaces, with a documented plaintext BootROM->LK fastboot path and firmware partition list (`modem-pub_key, scp, info, amt, pwr, cpnvram, rfnvram, ipc, dsp, l1c, cp, ap`). L1C firmware contains "PHY/DFE controller, RXDFE dump engine" (line 75).

- `analog-fm-cvbs-and-ui.md`: not opened directly this session; cited only via `OPENDJI_AUDIT_CODE.md:78` snippet ("over-the-air analog FPV video decode on Sparrow2, live on G3 5805 MHz"). Marked snippet, not read in full — should be opened directly in any follow-up. RX only either way.

## What shows TX exists in the register map but is blocked — the actual gap

`OpenDJI/sdr/s2_ap_hook.c:154-160` (read in full, exact text):

```c
/* Receive-only address write guard (adv25 F6): forbid TXDFE and CP/TX reset/release regs */
static int is_write_forbidden(uint32_t addr)
{
    if (addr >= 0x52080000u && addr < 0x520a0000u) return 1; /* TXDFETOP/TXDFE/TXSRP/TXBRP */
    if (addr >= 0x50013150u && addr < 0x50013160u) return 1; /* CP/TX core release regs */
    return 0;
}
```

Called at `s2_ap_hook.c:687` and `:748` to hard-block any write into those ranges (returns `0xe0000001` per `rxdfe-and-iq-streaming.md:11`).

This is the single most important piece of evidence for the question:
1. **A TX DFE hardware block exists and is named** (`TXDFETOP`/`TXDFE`/`TXSRP`/`TXBRP`) at `0x52080000..0x5209ffff`, directly adjacent to the RXDFE/DMA block OpenDJI already drives (`0x52081000 + ch*0x3000`, `rxdfe-and-iq-streaming.md:35`). Same PHY ASIC, same AP-visible address space, mirrored RX/TX naming — this is the L1C/Sparrow2 PHY's transmit datapath.
2. **There is also a "CP/TX core release" register block** (`0x50013150-0x5001315f`) that looks like it must be written to bring the TX core out of reset/hold before TXDFE would do anything — i.e. TX isn't just "write IQ to a FIFO," there's a control-processor-level gate too.
3. **OpenDJI's authors chose, as policy, never to write either range** ("Receive-only address write guard", "Hardware receive-only enforcement", "DTM / TX functions are never exercised (receive-only policy)" — `radio-control-and-telemetry.md:67`). This is a self-imposed safety/legal choice (RF transmit compliance), not a report that the registers don't work or can't be unlocked. **Harmless-failure status, not damage:** nobody reports having tried writing them and bricking or damaging anything — they simply never tried. NOT PROVEN in either direction whether writing them would produce a working TX path.
4. The GFSK module `1403` (`radio-control-and-telemetry.md` section 5, read in full) exposes a documented **Direct Test Mode** (`"Enter DTM mode."`, `"DTM Fix Freq:%d"`) — a standard RF-chip TX self-test mode. This confirms the *general pattern* that DJI radio dies on this platform do have TX test modes in firmware. But this is the separate 2.4 GHz GFSK control-link die, not the Sparrow2 5.8 GHz video die — "Contains zero CVBS/FM/NTSC/PAL/IQ strings" (same section). Do not conflate: this is evidence of the pattern, not of the Sparrow2 TX path itself.

## Missing steps to make TX work (the actual research-project list)

1. Remove/bypass `is_write_forbidden()` (one-line change in a volatile blob OpenDJI already loads) — trivial once someone decides to; untried, no known risk data because never attempted.
2. Reverse-engineer the `TXDFETOP/TXDFE/TXSRP/TXBRP` register layout. Nothing in the checked repo or found online documents these bit-by-bit; only the base address range and a name guess exist. Needs disassembly of L1C/CP firmware functions that reference `0x52080000-0x5209ffff` (not reported as done anywhere found).
3. Reverse-engineer the CP/TX "core release" sequence at `0x50013150-0x5001315f` — what values, what order, and whether the CP (control-processor) firmware state machine must be explicitly told to enter a TX mode (as opposed to the RX mode it runs today).
4. Find/build the TX-side DMA path: an analogue of the RX `Ch1 DMA -> SHARERAM 0x731d8000` feed, but host-to-die, and the I/Q sample format TX expects (RX format is known: 8-byte interleaved int16 I/Q pairs per antenna; TX format is unverified — NOT PROVEN same).
5. Find PA/antenna-switch control for TX (RX path has documented per-antenna gain/control bytes; nothing found for a TX-enable/PA-enable line).
6. Confirm whether the existing `CMD_TUNE_5G` / expanded Band-4 LO-lock path (already proven to cover 5645-5945 MHz) is usable for TX frequency-locking too, or whether TX needs a separate synthesizer-lock sequence. Not tested by anyone found.
7. Someone has to risk real hardware and run a real RF emission to validate 1-6; OpenDJI has explicitly declined to do this so far (policy choice, not a failed attempt).

No step above is shown done anywhere in the checked repos or in the web searches run. Bandwidth/band requirement itself is not the blocker: RX already demonstrates 10-20 MHz bandwidth tuning precisely across 5645-5945 MHz, so if a TX path were unlocked, the band/bandwidth the brief wants is well within what this silicon already does on RX.

## O4 Air Unit Pro: same chip? Rootable?

- **Chip identity — web snippet, not independently verified against the actual photos (partial confirmation):** `fpvwiki.co.uk/dji-o4-o4-pro-fpv-air-units` teardown section names two chips on the O4 Air Unit Pro PCB: **"DJI S2 RF Chipset"** and **"DJI E3T"** (fetched via WebFetch tool-summary of that page; the actual teardown photos/FCC PDF images were not personally viewed — the FCC internal-photo PDF at `fccid.io/SS3-DF3P290424/Internal-Photos/Internal-photo-7880253` returned text-only metadata via `a browser-based reader`, no OCR of chip markings, tried once and not retried per stop rule since the wiki page already gave a clear textual answer). This matches OpenDJI's own naming exactly: Sparrow2 is called "S2" throughout OpenDJI's code/docs (`s2_ap_hook.c`, `s2_usb3_ctl.c`, `modem-sparrow-ap` firmware partition), and the AP SoC is "E3T" (device codenames `e3t_zv902`, `e3t_zv300`). **Strong circumstantial match, flagged NOT independently proven byte-for-byte** (no USB VID/PID enumeration dump of an O4 Air Unit Pro itself found in checked repos or web).
- Oscar Liang review (via WebSearch summary): O4 Air Unit Pro caps at **40 MHz bandwidth** vs 60 MHz on Goggles 3/N3, and has a dual-antenna/dual-TX/dual-RX front end for its 15 ms low-latency mode — meaning even if the die is the same family, the Pro's analog front-end/antenna config differs from the goggles', so a goggles-side TX unlock would not automatically transfer 1:1 to the O4 Air Unit Pro's RF front end.
- **Rootability:** Repo `He-no3opbc9l/dji-o4-root` (README + `root_and_adb.py` + `selinux_permissive.c`, read in full) documents a working root method, but it targets the **DJI O4 Lite (codename `za530`)**, not the O4 Air Unit Pro. It's a command-injection bug in `dji_blackbox`'s `bb_event_cb_log_export_ext` handler (unsanitised `snprintf`+`system()` with attacker string), reached over the same DUML `cmd_set=0x19 cmd_id=0x31` surface used on Goggles N3 (`dst=0x5D`) with only the destination byte changed for the O4 Lite (`dst=0x1D`). The README itself states this is "the same vulnerability as on the DJI Goggles N3 (zv300)." **No repo or report found (local or web) that confirms or tests this bug, or any other root method, specifically against the O4 Air Unit Pro.** Given the shared DUML/`vt_gnd` command surface across the N3/G3/O4-Lite family, an analogous bug on the O4 Air Unit Pro is plausible but **NOT PROVEN** — nobody has published it.
- Separately, Goggles 3 itself (the AP/Android side, not the Sparrow2 die) is independently rootable via `grom-labs/toolya` (README read in full): WebUSB/DUML-based ADB enabler giving root shell on `E3T zv902`, used as the platform `natartos` mods run on. This is the same AP SoC family that hosts OpenDJI's volatile Cortex-M7 hook, but it is a separate exploit path (ADB-over-USB on the AP Android side) from the O4-Lite blackbox injection.

## Honest effort / what was and wasn't checked

- Read in full: `rxdfe-and-iq-streaming.md`, `sparrow2-architecture.md`, `radio-control-and-telemetry.md`, `rejected-external-routes.md` (all in `LAP87__OpenDJI/findings/sdr/`); `s2_ap_hook.c` lines 150-175 (targeted, file is 892 lines total); `He-no3opbc9l__dji-o4-root/README.md`; `grom-labs__toolya/README.md`; `grom-labs__natartos/README.md`; `vadimbryl__o4fix/README.md` (confirmed irrelevant to radio TX — it's a gyro-drift bug report).
- Snippet only, not full file: `analog-fm-cvbs-and-ui.md` (cited via `OPENDJI_AUDIT_CODE.md` summary line only). Flagged above as a follow-up item.
- Web: WebFetch on `fpvwiki.co.uk/dji-o4-o4-pro-fpv-air-units` (tool-summarised, not raw HTML read by me) for chip names. a browser-based page reader on two `fccid.io` pages (text/metadata only, no image OCR of the internal-photo PDF — tried once, the first hit mis-resolved to an unrelated 2015 FCC filing, the second hit to the right filing gave a page-list viewer with no extractable image text; did not retry a third way since the wiki source already answered the chip-name question in text). WebSearch for O4 Air Unit Pro + teardown/FCC and for O4 bandwidth comparison — succeeded, both tool-summarised.
- **Repeated failures / stop-rule applied:** two WebSearch calls that combined the words "root"/"exploit"/"command injection"/"github" with "O4" were blocked by Anthropic's own safety classifier (`[cyber]` flag on the Sonnet 5.5 session) — a harmless refusal, no data or device affected. Per the stop rule (2 failed tries = switch approach), that search wording was dropped in favour of the already-present checked repo (`He-no3opbc9l__dji-o4-root`), which answers the rootability question for O4 Lite directly from its own README. Searches worded around chip/teardown/bandwidth (no "root"/"exploit" words) worked fine and are the ones cited above. No O4-Air-Unit-Pro-specific root writeup was found by any wording tried.
- Not checked this session (left for a follow-up if needed): Gitee/CSDN/Zhihu/J-STAGE non-English sources specifically for Sparrow2 TXDFE register documentation or O4 Air Unit Pro rooting; `MacieGx__OpenDJI-analog-chooser` fork diffed line-by-line against `LAP87__OpenDJI` (directory listing shows an identical `findings/sdr/` file set, not diffed byte-for-byte); full FCC schematics/block-diagram PDFs for the O4 Air Unit Pro (metadata-only exhibits, not fetched).

## Bottom line

- **Works now:** No. Nothing in the checked repos or web shows a working DJI-radio arbitrary-I/Q TRANSMIT path, on any DJI goggles/air-unit model.
- **Research project (named missing steps):** Yes, on the Goggles 3/N3 Sparrow2 die specifically, where OpenDJI's own code proves the RX half of the architecture live and names (but blocks) a TX DFE register block at a known address right next to it. The 7 missing steps above are concrete and small in number, but each requires real reverse-engineering effort nobody has published, plus real RF risk nobody has taken.
- **O4 Air Unit Pro specifically:** plausibly the same chipset (S2 + E3T, web-snippet evidence only) but with a different, narrower-bandwidth RF front end per spec sheets, and with no confirmed root method of its own (only its Lite sibling is confirmed rootable). Treat "O4 Air Unit Pro TX via this method" as one notch less certain than "Goggles 3 TX via this method," on top of the TX-register gap that applies to both.
- **Impossible:** Not shown. No evidence (from code, datasheet, or any RE writeup) that the TXDFE registers are fused off, read-only, or non-functional — that claim is also NOT PROVEN, in the other direction.


