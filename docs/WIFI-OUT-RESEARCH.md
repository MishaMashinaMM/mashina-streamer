# Full-quality Wi-Fi OUT feasibility — 44.1 kHz stereo only

This is a research checkpoint, not an enabled firmware feature. It builds on v0.21.1. The user requires 44.1 kHz as the initial (and only research) sample rate; start with stereo PCM16 exactly from the signed 24-bit final output, not a resampled fallback.

## What already works and what does not

- The WPA2 direct AP, USB-specific persistent identity, local IPv4/DHCP, authenticated PCM16 VBAN input, radio DMA and RF safety gates have been exercised on FM1 in the existing REC feature. That is evidence for the receive path, not simultaneous sample playback or sustained transmit throughput.
- `firmware/wifi_record.h:wifi_tx` calls `fm1_wifi_tx_prepare`, which explicitly selects 1 Mbps CCK. 44,100 x 2 x 16 = **1,411,200 bit/s** just for audio. This rate cannot work, even with zero overhead.
- `firmware/hal/fm1_wifi.h` already describes 2 Mbps CCK and 6 Mbps OFDM rate descriptors. The AP advertises OFDM rates. Start audio data TX trials at 6 Mbps OFDM while preserving the proven management/DHCP/handshake rate. 6 Mbps is a PHY rate, not a measured usable throughput. No claim of successful 6 Mbps hardware operation.
- Current synchronous TX waits for a DMA completion flag for up to 10 ms. It is inappropriate as an unconditional data-packet sender in the playback foreground. A DMA completion alone is not proof of reception. New data TX needs independent scheduling, bounded service and validated TX/ACK semantics; never rewrite the DMA buffer before completion. No USB or radio TX calls in the audio IRQ.

## Fixed data path

256 frames per packet = two 128-frame DMA halves, 1,024 PCM bytes + 28-byte VBAN header. Approximately 172.266 packets/s, 5.805 ms per packet, 176,400 PCM bytes/s. Existing IPv4/UDP and 802.11/LLC wrapper creates a 1,112-byte plaintext MPDU. CCMP IV/MIC and FCS add approximately 20 bytes before PHY/ACK overhead. Illustrative 6 Mbps serialization of 1,132 bytes takes ~1.51 ms (25.99% nominal airtime excluding contention, beacons, ACK, retries, PHY preamble, RX/CPU service). Measured losses and deadlines are decisive.

`core/vban_tx.*` implements the 44.1 kHz stereo packet queue. IRQ produces fixed halves, signed PCM24 -> PCM16 floor shift, never overwrites an accepted packet or calls USB/radio. Foreground owns packet dequeue; enqueue failure latches, requiring explicit safe stop/reset. Eight complete packets (~46.44 ms), not a cap on recording time. Current prototype does not emit a final half packet: a normal target STOP should either complete the next half before stopping or submit a partial VBAN packet and extend the receiver tests. Recordings are loss-detecting, not guaranteed lossless across RF.

`sw_vban_frame` builds an authenticated local unicast MPDU using the explicit receiver's DHCP lease + keyed pairwise slot; no broadcast, untrusted endpoint, old arbitrary ARP mapping or concurrent external audio REC. Use stream `STREAMER-OUT`, UDP 6980, AP source 192.168.4.1, select receiver IP from connected DHCP clients. Native tests exercise actual WPA2 handshake, DHCP, and MPDU bytes. Encapsulation function is not called by existing firmware. Packet queue intentionally not in target Makefile yet.

Host 32-bit ABI sizes: queue 8,436 B + existing v0.21.1 MPR workspace 26,784 B = 35,220 B; last audited physical CHOP region 39,620 B, nominal 4,400 B remaining (before further integration/alignment). Therefore future simultaneous MPR+Wi-Fi OUT appears plausible without reducing the 256 KiB playback arena; target link/runtime audit still required. On first hardware candidate prioritize Wi-Fi-only audio output before combining MPR. Allocate CHOP only under explicit mutually exclusive ownership with sample EDIT / pattern undo; no permanent reduction of those capacities. All radio DMA remains in verified low ordinary RAM.

## Receiver

`python tools/vban_record.py performance.wav` on a computer joined to FM1 Wi-Fi. No dependencies beyond Python. Accepts only STREAMER-OUT 44.1 kHz stereo PCM16; explicit source IP defaults to 192.168.4.1. Writes a new WAV (never overwrites), reorders a small bounded window, rejects duplicate packets, detects sequence gaps, retains contiguous prefix rather than synthesizing samples, finalizes on Ctrl+C or after the sender vanishes. A receiver must be armed before enabling the sender. A phone could use a compatible VBAN receiver with recording capability, not yet tested. Receiver only works against an actual transmitting firmware, which is not yet available.

## Initial hardware candidate gate

1. Real production feature: HOME Wi-Fi OUT START/OFF and authenticated peer selection (plus existing network credentials). Begin with 44.1 kHz stereo exclusively; keep FM1 output audible. Stop via user action or endpoint/transport fault. No diagnostic-only modes.
2. Start AP while quiet using the verified RF initialization/identity flow; then restore normal playback. Keep separate Wi-Fi input exclusive. Suppress source changes / exclusive USB mutations until output safely stops.
3. Queue from the actual post-mix DMA half, publish only on a clean deadline. Foreground refills voices first and offers TX only with adequate source-frame headroom (account for pitch and sample rate, not just bytes). Implement split start/poll DMA for data, don't let management reuse in-flight buffers, retain current 1 Mbps control frames, service bounded RX/AP maintenance between refill. Stop output if queue fills, data deadline is missed, USB underruns or audio DMA goes late; never stop normal local playback merely to protect recording. Receiver reports network loss. Do not claim reliable recording until both sides are measured.
4. Cross-link, target RAM/XIP/guard/flash audit, manual update, FWSC only with explicit user approval. First hardware test is actual 44.1 kHz stereo sound, not a reduced-rate or synthetic throughput mode. Test 2+ minutes of one sampled track, then normal multisample chords and increasing real tracks/FX; examine recovered WAV and packet continuity, passive queue/late/underrun counters, receiver loss, actual transmit service times. If 6 Mbps not sustainable, investigate validated higher OFDM rates/driver scheduling; no lower audio rate fallback.

## Results (host only)

- 104,000 full packets (603.72 s audio-equivalent, 106,496,000 PCM bytes) exact sample order, 32-bit sequence/ring wrap, signed conversion and no overwrite on overflow; optimized and ASan/UBSan PASS.
- Existing WPA2/DHCP receive path + outgoing fixed-quality encrypted-unicast frame construction, rejects unauthenticated/missing/broadcast peers; native and target feature-guard syntax-mode tests PASS. Actual radio encrypt/transmit/ACK not tested.
- Python receiver exact stereo WAV, sequence wrap/reorder/duplicate and gap/prefix tests PASS; real paced localhost UDP, 172 packets and exact WAV bytes PASS. This is not FM1 RF throughput evidence.
- No firmware UI or actual radio behavior modified; no new target/FWSC generated. v0.21.1 hardware-fix branch remains intact.


## v0.22.0 implementation checkpoint

The subsequent implementation adds HOME 4/4 WIFI OUT with authenticated receiver selection, actual DMA half capture, split foreground TX/RX DMA ownership and a separate bounded management queue. Each session borrows CHOP exclusively (20,796 B on measured 32-bit ABI), so MPR recording/playback and sample EDIT are unavailable while OUT is on. The previous nominal simultaneous-workspace estimate is historical; the user explicitly does not require concurrent MPR capture. Radio control Tx remains at 1 Mbps, 44.1 kHz stereo data at 6 Mbps OFDM. AP startup is quiet; ready while connected, PLAY captures, REC anywhere or PLAY on page 4 finishes the packet and shuts down the hotspot. Sample refill wins; the headroom gate includes source pitch/rate. Full queues, audio deadline changes, disconnected peer or radio DMA timeout stop OUT, not local playback. Existing Wi-Fi REC is still synchronous/exclusive and cannot access the radio DMA during OUT. No new flash scope.

Host sender, receiver, radio framing, source-headroom and existing playback/MPR/REC regressions pass. The split hardware DMA path still needs physical testing and target cross-link/guard verification; neither local host tests nor a radio DMA DONE flag proves packet delivery. The updated HTML manual describes the real product workflow.
