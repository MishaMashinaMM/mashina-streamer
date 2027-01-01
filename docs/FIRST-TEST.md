# MASHINA STREAMER v0.9.0 — hardware test

**Experimental candidate:** install only on a previously verified old-chip FM1
using the current MASHINA LOADER, normal dry-run and same-device backup match.
Keep a known-good recovery FWSC and backup existing performance data. Cancel on
mismatch/compatibility errors. Do not disconnect power during installation.
New-chip hardware installation has not been verified. No OTA or raw flash tools.

1. On FAT32, prepare STREAMER/INSTRUMENTS/PIANO with e.g. PIANO036.WAV through
   PIANO095.WAV. Prepare STREAMER/SAMPLES/IND_DRUMS with multiple deliberately
   unsorted WAV filenames and a second sample folder. Use PCM16 mono WAVs at
   11,025, 22,050 or 44,100 Hz. All folders must be within the fixed structure.
2. Press SEL (SCL panel label) to mount/open browser. PRESETS selects a row; OCT+ expands and OCT− collapses folders. Check sorted entries, scrolling, one expanded branch and project opacity. PLAY auditions at original speed; second PLAY stops, EOF also stops.
   Check automatic MIDI return when preview stops. Check ENV/HOME/PRESETS/K mapping.
3. GLO page 1: PRESETS selects track 1, K2 MIDI channel 1, K3 ON. ENV: PRESETS selects MAP (one-shot by default); K1 MIDI note 36, K2 SAMPLES,
   K3 IND_DRUMS, K4 choose WAV. Move K1 to an unassigned and already assigned
   note; K2/K3/K4 must remain unchanged with no new assignment. Scroll K4
   to assign the next WAV, or hold OCT+ to assign the current WAV without scrolling.
   Return to 36; check MAP status and press ENV to recall its prior file.
   OFF clears only selected note.
   Assign a WAV from INSTRUMENTS to another arbitrary note too. Use PLAY preview.
4. Select track 2 in GLO; set its MIDI channel and ON. ENV PRESETS CLASSIC, choose root 60 and a WAV. Select track 3 in GLO, then ENV PRESETS MULTI, choose PIANO folder in ENV
   assignment. K1 should display file suffix note while K4 browses file list;
   K2 fixed INSTRUMENTS. Preview individual files. Other tracks can remain
   empty or OFF.
5. Without pressing PLAY, use TRS notes to trigger MAP, play transposed CLASSIC and
   exact MULTI, including same-channel layers or separate channels.
   Check note-off in CLASSIC/MULTI GATE vs SHOT; MAP ignores note-off by default.
   HOME/GLO PLAY stops sounding voices but leaves MIDI enabled. ENV reopens existing assignments. Test SEL/ENV auditions
   again. Report audible latency, U/DMA, voice activity or panel mapping issues.
   The physical MASTER knob controls listening volume; SELECT changes pages in HOME/GLO. GLO mixer controls apply live; transpose and offset apply on subsequent notes.
6. HOME: SELECT changes between CONTROLS and AUDIO. Verify backward on the first page and forward on the last page do nothing; repeat on GLO and FX. Check button glow and
   encoder speedup. K3 on AUDIO selects MIX GAIN OFF/LITE/FULL; compare overlapping
   voices at a safe physical MASTER level. Check stereo/mono and speaker EQ.
7. GLO: SELECT navigates track overview, six-row mixer table, global EQ and USB performance. PRESETS
   selects a row. Adjust K1 volume, K2 pan, K3 transpose and K4 delay on several
   tracks; check that only the affected values/selection rows redraw. MIDI automatically resumes after cache changes. Verify stereo pan at the audio out, transpose and gate
   cancellation of delayed notes. No manual arming. Test automatic resumption after audition and edits.
8. FX: SELECT navigates DRIVE, DELAY, REVERB, CHORUS, CUTOFF, RESONANCE, BITCRUSH, DOWNSAMPLE and BPM. PRESETS selects track. Check distinct delay times/feedback on separate tracks; enable sync and change global BPM. REC opens the exclusive USB audio recorder.
   Check strong crusher at 1 bit, downsample at 64x, all filter types, and wet/dry.
   While holding a dry streamed note, turn SELECT across all nine FX pages; shared grid/header must remain and U should stay unchanged if the workload is otherwise stable. M reports detected MIDI losses, not received bytes. Compare CC and local K1 bitcrush during gate playback.
   Check GLO EQ low/mid/high +/-15 dB and ON/OFF. Compare polyphony and DMA/underruns both dry and with effects active. PLAY panic clears effects tails.
9. LFO: OCT+ then send a controller CC; FX/GLO then turn the destination knob. Check the macro returns to LFO, range/reverse/toggle, row selection, enable and delete. Test BPM, FX and global EQ targets while playing.
10. GLO 4/5: K4 clockwise runs the read-only USB performance benchmark; PLAY switches live monitoring. Check benchmark rates, latency, estimated stream counts, real underruns/DMA late counts, and automatic MIDI resumption. Try another backed-up FAT32 stick. GLO 5/5: K4 clockwise arms the write test, PLAY confirms; K4 counter-clockwise cancels. Check verified bytes, write throughput and average/peak 2 KiB latency, automatic MIDI resumption, no new files and existing WAVs unchanged. Do not remove USB during test. Dirty/no-contiguous-space errors must fail safely.
11. SAVE AS a new project on a backed-up FAT32 stick. Observe the bordered
   progress bar/percentage. Alter the mixer, then LOAD the saved project and
   verify all track values, FX, EQ, BPM, macros and assignments return, while HOME and MASTER remain
   independent. See PROJECT-TEST.md for portability. No forced reboot needed.
   After loading the project, check that the panel LEDs remain steady in DIM and HIGH.
12. Select a WAV in SEL or ENV, then open EDIT/TRIM. K1/K2 adjust start/end, K3 zooms and K4 scrolls. Check the waveform and one-frame precision at maximum zoom. ALGORITHM moves the independent audition cursor; PLAY auditions from there to the WAV end. Hold OCT+ to audition from trimmed START, with loop/tail settings if enabled. SELECT opens PROCESS (followed by CHOP and EXPORT, no wrapping): K1 gain or NORMALIZE, K2/K3 fades, K4 reverse. On either page press SAVE twice to create a new WAV in SAMPLES/EDITED. Verify the progress, new filename, preservation of the original WAV/assignment and automatic MIDI return. PLAY on PROCESS auditions the saved result; changing a processing setting or trim returns audition to the unprocessed trim until saved again. Check local-only LCD patches. SEL returns to the original browser entry.
13. With a backed-up spare FAT32 stick and USB audio input connected through a powered hub before mounting, use REC at 44.1, 22.05 and 11.025 kHz. Check the meter, REC start/stop, verification percentage after STOP, sequential recNNN.wav files, playback of the new recordings and automatic MIDI resumption. The WAV is published only after deferred physical CRC32 verification and checked finalization. Record several takes below the RAM-first thresholds (2.2 s at 44.1k, 4.4 s at 22.05k, 8.8 s at 11.025k); after STOP expect BUFFERED SAVE. LONG takes automatically stream; record 10 consecutive takes at 44.1 kHz (vary lengths up to 30 seconds), then repeat at the other rates without rebooting. If capture fails, note the retained error, packet count, BOT phase/owner and BULK MAX in microseconds, plus STALL duration, pending CSR and phase offset if present. A recoverable interrupted recording should report INTERRUPTED - WAV SAVED; audition the shortened WAV and check no sound after the failure was appended. No file should be published on storage/verification failure or unsafe stop. If USB DIRTY or CHECK STICK appears, back up and repair/check the stick on a PC before recording again. No playback during recording. Adaptive pacing at terminal WRITE sector boundaries does not guarantee that an individual storage request will finish in time; sustained capture still requires physical validation.
14. Compare playback polyphony and underruns with the previous verified version, including a large MULTI bank and all three sample rates. Review the attached TARGET-LAYOUT.txt for actual application and RAM usage.
15. REC 1/2 and 2/2: verify SELECT clamps at both ends and K changes redraw only corresponding fields. With threshold enabled, arm in silence, then sound a short note; repeat with pre-record 0 and 100 ms. REC cancels an untriggered take without creating a file. With auto-stop 0.5 s, check that silence ends capture; compare OFF and BOTH trim in EDIT and audition the attack/end. Test recordings beyond 120 s, storage-limited capture, maximum pre-roll, each output rate, manual stop, interrupted save and last-take PLAY/EDIT/ENV shortcuts. ENV arrival must not change the current mapping until holding OCT+; test MAP/CLASSIC and MULTI rejection. Verify subsequent MIDI playback and project saves.
16. With a project loaded, play all 27 keys and chords on MAP/CLASSIC/MULTI. Check selected-track-only playback with multiple tracks sharing a MIDI channel, GATE/SHOT, OCT−/+ clamping, and original-note release after octave or track changes. In ENV check short OCT+ transposes without modifying the mapping and long OCT+ assigns once using HOME hold time. LFO shortcuts remain unchanged. At HOME LED GLOW OFF/DIM/HIGH check idle key and button brightness, hold several keys, play chords and observe that only pressed keys brighten and no neighboring LED pulses or audio/DMA late/underruns appear. Repeat while project is loaded, after REC saves and MIDI playback. Physical timing/brightness still requires testing.

17. EDIT CHOP: test manual NEW/selected marker positioning, zoom/scroll, ALGO delete, equal counts including more than 32, silence and transient detection on a drum recording, lazy key presses while preview plays. Move a marker and verify only affected waveform columns change. EXPORT: audition each slice, choose first note and MAP track or OFF, SAVE twice; verify exact PCM files in SAMPLES/CHOPS, incremental filenames, original unchanged, consecutive notes and automatic MIDI playback. Existing mapped notes must reject export/assignment until a free range or OFF is selected. Loading a project saved afterward preserves mapping. Check backed-up spare FAT32 stick; write faults must never apply partial maps.

   Both OCT at boot returns UBOOT. No device flash writes; USB writes are
   restricted to explicit project saves, new recordings under STREAMER/SAMPLES/RECORDINGS, new edited WAVs under STREAMER/SAMPLES/EDITED, slices under STREAMER/SAMPLES/CHOPS, confirmed SEL file operations and explicitly confirmed, bounded unpublished scratch write tests.

Package licensing: reused GPL-3.0-only hardware code retains original attribution.
Unmodified Apache-2.0 JieLi AC79 SDK uboot.boot, cfg_tool.bin, cfg/eq_cfg_hw.bin
are pinned/hashed; see LICENSES/Apache-2.0.txt and UPSTREAM.md. SPL metadata
is not written by the application-only installer.

18. MAP ENV SELECT 2/3 and 3/3: adjust individual notes while others play; verify independent level/pan with dry and insert FX, combined track pitch/offset, and one-shot/gate on TRS and internal keys. Put closed/open hats into one choke group and a third sound into another group; the first two should cut each other, the third should continue. Unmapped notes must not choke. SAVE/LOAD and check all parameters; verify older projects default to one-shot. Check knob-local LCD updates and underruns with multiple active notes and effects.


19. SEL library management: use a backed-up spare FAT32 stick. Copy a WAV (K1), select destination, K1 again, OCT+; audition both. Repeat with same-name collision, cancel first, then explicitly confirm. Move (K4) and rename (K2), verify original is removed only after successful move, and live MAP/CLASSIC assignments follow valid destinations. Delete a disposable file/folder (K3); cancel first. Copy and move a folder including subfolders; compare contents. Verify protected folders, hidden credential file and active project cannot be deleted; delete only an inactive disposable project.
20. Rename a numbered instrument bank, then ALGORITHM renumber with a small overlapping note shift; verify actual filenames, MULTI playback, live MAP references, and rejection of range/duplicate conflicts. ALGORITHM on a category opens new-folder naming. Compare saved project playback before/after library changes; SAVE AS makes an independent copy.
21. While a sustained MIDI note or SEL preview is playing, attempt each file action and expansion/scroll requiring a USB directory read; no note or preview should be cut and no USB change should occur. Release the note or stop preview and retry. Verify unchanged LCD rows have no visible redraw. Check low-space copy/move errors, source preservation on failed copy phase, clean remount and normal playback. Export more than 128 ordinary chops, then verify instrument export rejects a range outside MIDI 000–127.


22. EDIT 5/5 LOOP: choose a sustained sample or long recording, trim, K1/K2 choose a loop, PRESETS zoom, ALGORITHM scroll, K3 choose 0 then 5–50 ms crossfade, K4 TAIL OFF (GATE loop). EDIT snaps boundaries when no sound is playing; inspect fine zoom and compare seam with/without fade. PLAY starts at loop start, repeats, and stops on second PLAY. Save twice while idle; reopen the new WAV and check metadata and original unchanged. Test PCM16 rates 11/22/44.1 kHz, short cached loops and longer loops beyond attack cache, non-sector-aligned ranges, reverse/trim, loop OFF and one-shot.
23. Assign loop WAV to CLASSIC, MAP (ENV 3/3 individual GATE) and MULTI (copy/rename into instrument bank). Hold/release several pitches from internal keys and TRS; verify onset, loop seam, polyphony, original-note release, restrike, choke and panic. Try one-shot to ensure no indefinite playback. Save a second WAV with K4 TAIL ON and a visible region after LOOP END; reopen it to check the setting, assign it and release during the attack, sustain and crossfade. Verify it exits cleanly and plays the remaining WAV once, including across short and long streamed loops. Release several voices together; retrigger, choke and PANIC must still stop the old tails. Save/load a project and confirm loop points still work after changing the library file. Check U/DMA counters with multiple simultaneous streamed loops; confirm waveform marker edits patch only affected columns.


24. FX 9/9 BPM: K1 choose 120 BPM, PRESETS select each track, K2 choose independently OFF, 1/16, 1/4 or 1 BAR. With playback idle turn K4 clockwise to reset the shared grid. Trigger from TRS and internal keys between beats; verify OFF plays immediately, queued notes launch together on matching boundaries, different divisions share downbeats, GATE release before launch cancels, ONE SHOT release does not. Repeat a note and use choke groups; PLAY cancels pending and sounding notes. Check only changed K fields and timing line redraw. Try positive mixer/note offsets, disable tracks and change timing with notes queued; no stale triggers after SEL, REC or project load.
25. Assign a loop WAV with a post-loop tail. Set K3 LOOP SYNC to 1 BAR, K2 QUANTIZE to 1 BAR, GATE enabled. At 120 BPM a repeat is two seconds regardless of source length/crossfade; start skips the one-time attack. Change BPM while holding two or more loops, verify continued tempo alignment, speed/pitch follows BPM, release with TAIL ON plays the remaining source once and PANIC/retrigger remains immediate. Try cached and long streamed loops, the three WAV rates, all track modes, several simultaneous notes and very late loop starts. If W increments a not-ready launch should defer to the next boundary, never play late between boundaries; R counts unsupported speed choices. Check U/DMA counters and audible timing. SAVE/LOAD must retain per-track K2/K3 and global BPM. Switch both timing settings OFF and recheck normal playback.

25. On SEL delete a disposable folder (and cancel another confirmation), verify no leftover progress/dialog borders. On EDIT/TRIM move the purple cursor at both overview and maximum zoom, check PLAY from cursor, unchanged trims, and immediate stop. Hold OCT+ on TRIM and LOOP with nonzero attack and tail, release with TAIL ON/OFF, and test release during preparation and leaving EDIT mid-preview.


26. SEQ HOME pages 3/4 and 4/4: enter a polyphonic pattern using OCT+ and remove a note with OCT-. Try six different lane lengths, velocity and gate length; PLAY should start on a downbeat. Switch patterns mid-bar and confirm only the next downbeat changes it. Play internal keys/TRS concurrently; stopping sequence must not stop unrelated live notes. Check long synced loops, one-shot and natural tails, counters and partial redraw.
27. Arm REC on SEQ 2/2, start and wait for transport, overdub selected-track keyboard and TRS notes of differing velocity and held duration. Stop, inspect steps and audition again. Switch pages/track, stop during a held note, perform SAVE/LOAD/SAVE AS and confirm pattern contents; load an older project for empty patterns.
28. Save a project, stop all sound, OCT+ twice on SEQ 2/2 exports MIDI to the saved project; OCT- cancels. Repeat to verify unique names, import both into a DAW and inspect six track/channel assignments, tempo, note times, durations and velocities; no earlier MIDI file or sample changed. Test full/dirty media only with a backed-up spare stick. Check the ordinary FM1 playback and editor after export.
