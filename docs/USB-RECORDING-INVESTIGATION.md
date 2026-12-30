# External USB audio recording — feasibility investigation

Status: complete first direct-to-USB recording candidate implemented, including REC UI, bounded capture/PCM pipeline, EP4 transport and MSC arbitration. Native verification only; no target/FWSC build or physical verification yet.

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
- Direct-to-disk writer is now called exclusively by the REC workflow. Recording workspace overlays the idle playback/project arena; no new dedicated resident PCM buffer.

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
  leaving audio streaming interface at alt 0 until REC starts. Full configs use 4096 bytes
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
  frame/fault latch. The scheduler now gates every MSC packet in the REC
  workflow and services EP4 between completed transactions. Its timing guard is a provisional starting point, not
  a guarantee that bulk transfers complete within the frame.
- Native mock controls cover direct MSC and powered hub (UAC+MSC), bounded
  config and unsupported UAC2/bulk audio, incomplete reset, oversized
  descriptor, scheduler ownership and deadline tests. Actual FM1 target RAM
  and controller behavior have not been measured.

## Integrated REC candidate
- `firmware/hal/usb_storage_host.h`: UAC1 alternate selection + sample-rate
  SET_CUR/GET_CUR verification when advertised, EP4 backing DMA 1028 bytes
  (accept only descriptor length <=384), one SOF-paced input token, single
  foreground SIE owner. FS bulk-emulated ISO IN initially follows the
  proven SUM-1 request style (see its design, not copied implementation).
  Reference register definitions/EP4 enable mask from Felucca BSP
  [9baba54e](https://github.com/hugelton/felucca-bsp/tree/9baba54e89e86ef624b4cba929ec4734655ba003).
  MSC packet admission, pending polling, terminal completion integrated
  around CBW/data/CSW. Missed frame, malformed packet, ring overrun or
  transport error invalidates capture. Allow up to eight empty startup
  packets before first nonempty audio, never skip empty packets later.
  For terminal capture failure finish
  current BOT without further audio; never clear a still-pending request,
  never initiate another USB transaction after nonterminal timeout.
  Stop UAC alt 0 and disable EP4 DMA before arena reuse.
- `core/record_capture.c/.h`: PCM16/24 input, stereo arithmetic mono mix,
  exact rational resampler to 11025/22050/44100, symmetric 48-tap Q15
  Blackman-windowed FIR for downsampling then linear interpolation, gain
  0–200% and signed saturation, peak meter. 56 KiB bounded ring within
  existing 60 KiB audio arena; drain in <=512-byte blocks including while
  new audio arrives at storage packet boundaries. No RAM-only capture.
  Native 48k stereo PCM24-to-22.05k WAV and 48-to-44.1k gain/clip tests,
  exact sample counts, all 18 input/output rate pairs, DC and high-frequency
  rejection, ring wrap/overrun, reentrant packet ingress during disk writes,
  malformed input, full cap and final header/readback.
- `firmware/main.c` and `firmware/record_ui.h`: REC opens screen; next REC
  starts or stops. K1 rate, K2 gain (5% steps), K3/K4 unused. Input level,
  file, duration, cap and status. Fixed content drawn before capture.
  During capture only short retained meter/time updates with audio service
  yield, no playback/cache/preview/CC operations or idle delay. Ignore other
  page/knob controls while recording. Reserve up to 120 seconds initially,
  halve when no contiguous free extent (down to 7 seconds); provisional
  capacity policy, not a RAM-duration limit. Automatically save at the
  reserved limit. STOP disables capture, drains, finalizes, syncs and resumes
  prior playback preparation; failed captures abort clean chain if storage
  safe, otherwise dirty-volume repair warning. Fresh powered hub with both
  devices connected before mount is required initially; no live mic hotplug
  enumeration. The original direct-stick path remains supported in code.
- New recording buffers are all inside the existing arena (compile-time
  size assertion); only small UI/link metadata resident outside it. Target
  linker/RAM/flash audit still required. No target build or FWSC yet.

## Next gated milestone
- After explicit FWSC approval run target/loader audit for both flash
  geometries. Physical validation with a previously tested powered hub,
  compatible class-compliant UAC1 input and backed-up spare FAT32 stick.
- Test normal direct-stick playback again, then REC at 11.025/22.05/44.1k,
  gain, short/long/repeated clips, audition via SEL/ENV, auto-resume,
  filenames, file integrity/duration and unplug/failure behavior. Real
  USB MSC NAK latency may exceed the scheduler budget even with buffering;
  actual success/quality is unverified. If it fails, isolate transport
  timing before increasing scope. No diagnostic-only RAM recorder.

No code from SUM-1 was copied. Its published design is reference evidence,
not proof that the mixed MSC/UAC workload works with STREAMER.


## First physical test / follow-up
v0.7.0 failed immediately with both a desktop USB microphone and Behringer UM2, no meter response at any selected WAV rate or tested gain. Generic error was insufficient to identify stage. Pending follow-up distinguishes stream-init, packet cadence, EP4 CSR, SOF and storage errors and retains numeric packet evidence on REC. Rate negotiation tolerates a terminal GET_CUR stall only when SET_CUR succeeded (or SET_CUR stall with exact GET_CUR confirmation). This is a controlled compatibility change, not proof of failure cause. First short aligned input packet is retained, pre-capture initial SOF sync delay accepted; no omitted audio or relaxed frame deadlines after capture starts. No FWSC until approval.

## Pending REC storage pacing (next v0.7.2; no build approval)
- Physical v0.7.1: MIC FRAME MISSED - NO WAV after 6 packets at 44.1 kHz, 13 at 22.05 kHz, 27 at 11.025 kHz. Every test RX=176 CSR=3 F=2. Capture starts; packet count scales inversely with output rate, strongly implicating first 512-byte PCM drain / BOT write or readback, not UAC negotiation. Exact failed BOT phase not yet proven.
- Recording-only four-sector contiguous WRITE(10) + independent READ(10) verification (all bytes, valid CSW); final partial batch uses existing checked sector writes after capture stops. 56 KiB ring unchanged, 1536 extra bytes in existing idle arena, 32-bit size assertion passed. No changes to playback path, project write checks, metadata writes, flash or recorder UI controls.
- Pacing at terminal packet boundaries only: 4 ms after WRITE data before CSW, 2 ms after READ CBW before data request; service microphone while MSC has no outstanding request. No forced NAK cancellation/FADDR switching, no relaxed microphone deadline. Delays provisional, not guaranteed readiness; can still fail if stick NAK persists. On failure retain first BOT stage/opcode/owner in REC (W/R=WRITE/READ, A=idle; stages 1 CBW, 2 DATA, 3 CSW, 4 write settle, 5 read settle, 0 idle; suffix B=bulk A=audio -=none).
- Native optimized record, USB host, project, pitch, display tests passed; record ASan/UBSan passed (leak detection disabled because sandbox ptrace prevents LSan); 32-bit freestanding syntax passed. Record tests cover checked multi-block data, reentrant ingress, ring wrap, partial first and final batches, corruption fail closed. Pi32v2 build/audits and physical transport remain pending. Stage only; await explicit user approval before triggering FWSC.
