# MASHINA STREAMER v0.24.0 — first hardware test

Back up FM1 and the FAT32 USB stick. Use the verified app-only FWSC with MASHINA LOADER and its normal verification before install. Open USER-MANUAL.html. Test on a spare backed-up stick before a live performance.

1. Verify ordinary MAP/CLASSIC/MULTI playback, MIDI input and saved project load. Open ARP and check its four SELECT pages; SEQ has twelve pages.
2. PATTERN AUTO: choose VOL (K1), set two steps/values (K2/K3), HOLD or LINEAR (K4), OCT+ to set. PLAY, check motion, RELEASE and return to base. Choose RECORD with ALGORITHM, PLAY, move FX/GLO knobs or MIDI CC, stop and replay. Save the pattern.
3. SONG AUTO: load or create a saved song using that pattern and repeated rows. Record motion from ARP SONG AUTO; check it continues across patterns and does not alter the underlying MPT. Save and reload; compare PLAY and BYPASS. CLEAR AUTO: test POINT/PARAMETER/TRACK/ALL and OCT− undo for pattern and song.
4. SONG FILE → DUP SONG with a new name; check original song motion remains intact after editing copy. DUP+PATS with another name; check private bank and repeated references, edit the copied pattern and verify original stays unchanged.
5. SEQ TAKE ARR: save project, select SONG or SCENE, choose BOTH using ALGORITHM, ARM and OCT+. Launch clips, visit FX/GLO to modify sound, return to LIVE to launch more clips. REC or PLAY finishes. TAKE FILE shows name/type/duration/BPM; PLAY replays selected file with matching BPM and meter. Check original MPT/MSG unchanged. Repeat ARR and AUTO separately (AUTO must not launch clips).
6. Load a BOTH take, ARP TAKE AUTO: select target/track, browse, edit a value/time/shape, delete, undo or save as a new take. Test CLEAR AUTO with TAKE selected, then save as; launch rows remain. Verify RELEASE and end restore lower-layer values.
7. Compare CPU status, underruns and DMA late counts in ordinary playback, sparse and dense automation and several concurrent streams. Test USB capture and replay under realistic load. Report any missing audio, late events, UI faults or write errors.

Final-mix WAV recording and Wi-Fi OUT remain withdrawn; original exclusive USB/Wi-Fi input REC remains available.
