# External USB audio recording — feasibility investigation

Status: research only, no recorder, hub driver, audio capture or FAT writer changes.

## Evidence
- [SUM-1 design](https://github.com/grownseed/sum-1/blob/main/docs/DESIGN.md):
  FM1 WL82 USB0 host is full-speed (12 Mbit/s), with a global FADDR register,
  EP4 audio RX, SOF-paced switching between UAC1 devices and powered hub
  enumeration. The author reports four clean audio inputs and documents
  failures of concurrent host bulk-IN MIDI polling. SUM-1 records to a browser
  over Wi-Fi, not to a local MSC stick. Its larger RAM layout is not the same
  as STREAMER's verified 96 KiB allocation; do not transplant it unverified.
- [SUM-1 setup](https://github.com/grownseed/sum-1/blob/main/docs/SETUP.md):
  externally powered hub is required, use a known-good tested wiring setup.
- STREAMER `firmware/hal/usb_storage_host.h`: direct-root, address 1,
  mass-storage first interface, synchronous CBW/data/CSW, EP1 OUT and EP2 IN,
  64-byte bulk packets, one-sector READ/WRITE(10). The blocking polls can last
  up to one second per packet, so a concurrent audio ISR cannot safely seize
  global FADDR/INDEX or requests while BOT is in progress.
- STREAMER `core/fat32.c:mf_put`: known-length copy/publish API with existing
  explicit write, readback/sync and dirty-volume checks. No incremental unknown
  length WAV writer exists. Current application RAM limit is 96 KiB; v0.5.0
  target reports 80 B data + 97460 B BSS, only 764 B remaining.

## Proposed topology and constraints
Powered hub with one FAT32 MSC stick and one full-speed UAC1 capture device
(USB mic or class-compliant audio interface with capture endpoint). UAC2-only,
high-speed-only, proprietary drivers, low-speed audio and output-only devices
are not initial targets. Use an already working SUM-1 hub/mic pairing.
For 44.1 kHz PCM16 mono, USB input plus USB storage output each carry 88.2 kB/s,
176.4 kB/s total payload; a 48 kHz stereo input plus mono 44.1 kHz output is
280.2 kB/s before overhead. The theoretical bus rate alone does not establish
reliable recording: deadline-bound 1 ms audio and variable storage latency
must coexist. Native audio may be 48 kHz; convert to one supported WAV rate
(11025/22050/44100), with proper anti-aliasing, channel selection/downmix.

## Gated future milestones (requires approval)
1. Read-only combined hub enumeration: independent addresses, configurations,
   endpoints, transfer toggles and DMA buffers; verify both devices on same hub.
   Direct stick support must remain intact. No FAT writes or flash changes.
2. One UAC1 input at 16/22/44.1/48 kHz as exposed by device; capture to RAM and
   meter input without audio playback, measure missing packets, frame timing, and format. Schedule
   audio at SOF and serialize SIE ownership. Test actual storage reads between
   audio transactions. Do not simply run the current blocking BOT loop and
   SUM-1 ISR on the same registers. Compare endpoint/DMA behavior.
3. Record-only mode: suspend all playback, preview, MIDI note triggers and audio monitoring and repurpose the existing 60 KiB
   audio arena as PCM ring; 60 KiB is about 0.70 s at 44.1k mono, 1.39 s
   at 22.05k or 2.79 s at 11.025k, before ring bookkeeping. Use bounded
   asynchronous BOT command states, audio priority, and checked write
   latency/overrun accounting. Test actual capture + storage writes with
   a discardable backed-up stick. Keep existing firmware flash boundaries.
4. Once timing proven, add incremental safe file creation under a dedicated
   STREAMER/SAMPLES/RECORDED folder. Preallocate bounded capacity or use
   a journal/temporary unpublished chain; on STOP flush complete sectors,
   finalize RIFF/PCM header and actual length, sync, then publish a new WAV.
   Never overwrite existing samples; write failures must fail closed without
   advertising a complete file. Reuse tested FAT bounds, dirty-volume checks
   and readback where possible. Reload through current SEL/ENV browser.
5. After STOP and safe publication, resume normal sampler operation and make
   the file available in SEL/ENV. Simultaneous playback/capture is explicitly
   out of scope. No claims of physical viability until actual tests pass.

No code from SUM-1 was copied. Its published design is reference evidence,
not proof that the mixed MSC/UAC workload works with STREAMER.
