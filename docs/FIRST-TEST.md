# MASHINA STREAMER v0.22.0 — hardware-test candidate

Install only on a previously verified FM1 using the current MASHINA LOADER and
its normal package verification, dry-run and same-device backup match. Back up
the USB library and keep a known-good recovery FWSC. Stop on a mismatch or
compatibility error. Do not disconnect power during installation. New-chip
physical installation has not been verified; no raw flash or OTA procedure.

## Wi-Fi OUT: first hardware test

1. Load a known-working project from a backed-up FAT32 USB stick. Confirm
   normal MIDI playback with one track, without any Wi-Fi activity.
2. Stop all sound. On HOME use SELECT to reach **WIFI OUT 4/4**, press PLAY to
   enable the hotspot. Join the displayed network on the computer, keeping
   it connected even without internet. Select that computer with K1.
3. Run the bundled receiver in a terminal in the extracted build directory:
   `python vban_record.py performance.wav`. Choose a fresh filename. Or use
   Voicemeeter Banana's incoming VBAN stream, IP 192.168.4.1, UDP 6980, stream
   STREAMER-OUT, 44.1 kHz, PCM16 stereo, and arm its WAV recorder.
4. Press PLAY on WIFI OUT to begin. Play a few notes on a single track for two
   minutes, then REC to stop output. Local audio should sound normally and
   continue after output stops. The TX and QUEUE counts are passive diagnostics;
   TX counts completed radio DMA submissions, not confirmed reception.
5. Check the recorded stereo WAV in Sound Forge or another editor. Listen for
   clicks, missing notes, interruption, distortion and correct left/right
   channels. Note any FM1 status message (especially deadline or buffer full),
   and any receiver sequence-loss/error report. Stop the receiver to finalize
   the WAV; a sender disconnect also finalizes the verified contiguous prefix.
6. If stable, repeat with polyphonic multisamples, then two or more tracks,
   FX, normal patterns, SONG/SCENE launches and live parameter changes.
   Output stays 44.1 kHz stereo throughout; do not lower the format.
7. Test stopping OUT with REC from a performance screen, then starting a new
   session normally. Confirm MPR and input REC are unavailable during OUT,
   and usable again after stopping. MPR arrangements remain the only onboard
   performance recording mode. Wi-Fi microphone input/USB REC are independent.

## Other corrections

- ENV MAP: use K1 to select the MIDI note, K2/K3/K4 to browse, short ENV to
  apply. The filename above the browser is the note's assigned WAV; changing
  K1 does not change its assignment. OCT−/+ shift keyboard octaves only.
- Save/load and replay an MPR arrangement as usual with Wi-Fi OUT off.
- See USER-MANUAL.html for other controls, modes and file operations.

Wi-Fi OUT's actual radio throughput has not yet been physically validated.
Keep a conventional recording backup for important performances until tested.
