# External USB audio recording — feasibility investigation

Status: incremental FAT/WAV writer, filename allocation, hub/device discovery, addressed MSC and native-tested SOF arbitration implemented. Physical hub support unverified; audio packet transport and REC screen not yet connected.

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
- Original STREAMER `firmware/hal/usb_storage_host.h`: direct-root, address 1,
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

## Implemented combined-device discovery and transport prerequisites
- `core/usb_host.c/.h`: bounded full-configuration parsing, MSC BOT
  interface discovery (64-byte bulk endpoints), UAC1 Type-I PCM capture
  (16/24-bit mono/stereo, supported rates chosen from 44.1/48/22.05/11.025/
  32/16 kHz; discrete or continuous sample rate, endpoint frequency control).
  Require 1 ms ISO IN and packet <=384 bytes. Unsupported devices are not
  selected. First supported stick and first capture input selected in port
  order; one hub up to seven ports, no cascaded hubs/LS/HS.
- Foreground EP0 control requests now use per-device address/MPS, bounded
  multi-packet descriptor read and support OUT data for future SET_CUR.
  Enumerate root or powered hub: configure, port power, status/reset/change,
  assign unique downstream addresses, configure compatible devices while
  leaving audio streaming interface at alt 0. Full configs use 4096 bytes
  of idle arena scratch, no new descriptor or USB-audio DMA buffer resident
  in the playback arena. No new audio IRQ work.
- MSC packet addressing targets the discovered stick; dedicated EP1/EP2
  toggles retained. Idle hub port connection change invalidates mounted
  storage; never reuse a replacement device's addresses/LBAs.
  Timeout latches controller fault instead of initiating another request
  over a potentially still pending transaction; halt recovery only on a
  terminal explicit stall. No flash/write-range changes.
- `uh_schedule_*`: native-tested foreground arbiter, one audio packet per
  observed 1 ms frame, 250 us initial bulk start guard, conservative frame
  edge estimate, frame/time wrap, in-flight owner held across NAK, missed
  frame/fault latch. This scheduler is not yet wired to physical EP4 or
  MSC packet loops. Its timing guard is a provisional starting point, not
  a guarantee that bulk transfers complete within the frame.
- Native mock controls cover direct MSC and powered hub (UAC+MSC), bounded
  config and unsupported UAC2/bulk audio, incomplete reset, oversized
  descriptor, scheduler ownership and deadline tests. Actual FM1 target RAM
  and controller behavior have not been measured.

## Remaining implementation milestones
1. Bind arbiter to EP4 capture and the MSC packet boundaries; configure
   selected audio alternate setting + SET_CUR/GET_CUR when supported.
   Preserve single SIE owner and wait for terminal hardware completion.
   Real hardware ISO scheduling behavior (including whether a request waits
   for next SOF) and NAK/stick latency must be evaluated before asserting
   continuous recording. On capture failure finish any already-active BOT
   safely where possible and never publish broken capture.
2. Integrate capture directly with the writer. Reuse idle 60 KiB audio arena
   as bounded PCM ring (~0.70 s at 44.1k mono before bookkeeping), downmix and
   resample with anti-aliasing, gain and meter. No RAM-only recorder. Choose
   practical bounded reservation policy; report duration/space limit.
3. Add production REC screen, retained meter/status, safely finalize and
   resume performance. Native transport/state tests, strict target RAM and
   flash audit, explicit FWSC approval, then physical tests on a backed-up
   spare FAT32 stick and verified powered hub/UAC1 mic/interface.
4. Validate direct-stick playback, recording duration/gain/rates, repeated
   recordings, unplug/storage failure, successful SEL/ENV use.

No code from SUM-1 was copied. Its published design is reference evidence,
not proof that the mixed MSC/UAC workload works with STREAMER.
