# External USB audio recording — feasibility investigation

Status: direct-to-USB recorder development approved. Native-tested incremental FAT/WAV writer and filename allocation implemented; no USB capture transport or user-facing recorder yet.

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
  explicit write, readback/sync and dirty-volume checks. Previously no incremental unknown
  length WAV writer existed; the new recorder API below provides this. Current application RAM limit is 96 KiB; v0.5.0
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

## Approved product workflow
- REC opens the recording screen. K1 selects 11025/22050/44100 Hz, K2 adjusts
  recording gain (independent of physical MASTER). USB AUDIO and MONO are
  fixed labels, not controls. K3/K4 unassigned. Footer REC: START / STOP.
  Use retained field-local updates, level meter, elapsed duration and status.
- Exclusive mode disables MIDI playback, audition and monitoring during
  capture; resume normal playback readiness automatically once stopped and
  storage is safe. Only RAM transfer buffering, no RAM-only recorder.
- New files go to STREAMER/SAMPLES/RECORDINGS/rec001.wav, increment from
  the highest existing matching number (case-insensitive), not first gap.
  Digits expand after 999; fail rather than wrap at 99999. No overwrite.
  Normal SEL/ENV access after a successful save.

## Implemented storage foundation
- `core/record.c`: destination folder creation and sequential name discovery.
- `mf_record_open/append/finish/abort` in `core/fat32.c`: reserve a contiguous
  bounded FAT extent before capture (capacity supplied by eventual recorder
  controller; no final recording length chosen yet). Incremental PCM16 mono
  sector writes use existing checked write and readback. File stays unpublished
  until STOP finalizes its WAV header/size, releases unused extent and syncs.
  Abort frees an unpublished intact chain; media failure leaves dirty-volume
  protection active and may orphan clusters. Contiguous reservation can fail
  on fragmented media. No guarantee of power-loss recovery or real-time
  transport performance. Native tests exercise this against a mock FAT device.
- Direct-to-disk writer is not called by production UI yet. No new resident
  recording buffer allocated in firmware; no target or FWSC build.

## Remaining implementation milestones
1. Implement combined hub enumeration: independent addresses, configurations,
   endpoints, toggles and DMA buffers; direct stick support remains intact.
   Parse UAC1 PCM capture formats and class-specific sample-rate controls.
2. Implement a single foreground SIE owner with deadline-aware audio servicing
   between completed MSC packets. Do not interrupt a pending USB transaction:
   SUM-1 documents a wedge after aborting a NAK-pending bulk-IN. Existing
   blocking storage polls cannot simply run alongside the SUM-1 capture ISR.
   A resumable BOT packet state machine may be required. Measure audio misses,
   storage latency/queue depth and transport errors. No simultaneous playback.
3. Integrate capture directly with the writer. Reuse idle 60 KiB audio arena
   as bounded PCM ring (~0.70 s at 44.1k mono before bookkeeping), downmix and
   resample using proper anti-aliasing, gain and meter. Fail closed on ring
   overrun or incomplete capture; no silently incomplete published WAV.
   Choose a practical bounded reservation policy; report duration/space limit.
4. Add production REC screen and retained meter/status, safely finalize and
   resume performance. Native transport/state tests, strict target RAM and
   flash audit, explicit FWSC approval, then physical tests using a backed-up
   spare FAT32 stick and a verified powered hub/UAC1 mic/interface.
5. Validate recordings in SEL/ENV, duration, gain and rates, sustained recording,
   repeated start/stop, unplug/storage error behavior and direct-stick playback.

No code from SUM-1 was copied. Its published design is reference evidence,
not proof that the mixed MSC/UAC workload works with STREAMER.
