# MASHINA STREAMER v0.23.0 — first hardware test

Back up FM1 and the FAT32 USB stick; use the verified MASHINA LOADER app-only FWSC with its normal verification before install. Read USER-MANUAL.html. Do not rely on an untested build in a live performance.

1. Use a saved project with a looping melodic or drum pattern. Verify normal playback and the v0.21.1 MAP workflow (short ENV assigns, OCT shifts octave, assignment confirmation and filename).
2. SEQ → AUTOMATION (last SELECT page). K1 choose VOL, K2 select step 1, K3 set low value, K4 HOLD; OCT+ sets. Add a high value at a later step. PLAY and verify changes at the selected steps; stop and verify base volume returns.
3. Change first point to LINEAR and replay; confirm intermediate step levels. Try PAN on stereo headphones or external recorder. Delete an individual point using OCT−.
4. ALGORITHM RECORD; set note entry OFF on SETUP for an automation-only pass. PLAY, wait through optional count-in, open FX and move cutoff/drive and reverb or GLO mixer volume/pan. PLAY stops and disarms. Replay; confirm actual values and sound. Repeat with realtime note OVERDUB and an assigned external MIDI CC.
5. Save named pattern, project SAVE, reload. Duplicate and copy a track; check motion on the destination. Test SONG and independent SCENE clip launches including ONCE and STOP. Test bypass on AUTOMATION while stopped, then enable again. Check normal MPR capture/replay referencing automated patterns.
6. Test several concurrent streams and automation targets; monitor CPU, audio underruns and DMA late counters. Notes and points share the bounded pattern pool; verify no silent point loss at capacity. MIDI export remains notes/timing only.

The experimental Wi-Fi OUT feature is withdrawn; original exclusive USB/Wi-Fi input REC remains supported. Report failures before using this candidate for performances.
