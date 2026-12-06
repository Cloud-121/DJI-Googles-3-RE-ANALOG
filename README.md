# Goggles 3 Analog/RE

hiii, this is my inprogress work and is not done or may never be done.

But unlike others,,, i blieve all work should be open source.

### Radio module

I've mostly given up, There is a lot of info in KNOWLEDGE_BASE.md about what was tried.

### Wifi module
---
**Progress: ~45%.** all the walls are mapped,, one live door is located but not opened yet.

## what already works
- root + SELinux permissive (needs the `/dev/mem` poke after every cold boot)
- SDRH unsigned patches — data regions yes, code regions blocked by the bootloader
- S2/O4 radio software surface fully mapped → hard wall (RSA-3072 + TBIE in OTP)
- internal WiFi chip (Unisoc SC2355 / Marlin3Lite): plaintext unsigned firmware,
  working NPI control channel, raw modem memory read/write
- modem firmware dumped + disassembled, MAC ROM dumped, crash path understood

## whats left (the hard part)
1. find the WiFi firmware command that starts raw I/Q capture on a 5.8 GHz analog channel
2. find where the samples come out (NPI reply / SDIO stream / modem RAM buffer)
3. run the FM demod on real samples and inject video into the display
4. package it to survive cold boot + WiFi resets

## the plan
the S2 radio is closed. the WiFi chip is open. it has its own 5.8 GHz radio and its firmware
has sniffer / RF-test / RX-IQ code in it — so the goal now is to drive that firmware instead
of the S2.

full log + next experiments: `todo.md`
everything learned so far: `KNOWLEDGE_BASE.md` (§18 = WiFi path)

PS. yes, this is heavily worked by ai, do I like it? no.... but with the goal of trying to get this done quickly it's being used. Once a proof of conncept is done, the code will be cleaned up and huamn written/reviewed.
