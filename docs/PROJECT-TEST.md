# MASHINA STREAMER v0.4.0 — project storage hardware test

Install only the gated FWSC using verified MASHINA LOADER dry run and
same-device backup match. Retain a known-good recovery FWSC. Use a backed-up
spare FAT32 stick, not the only copy of your sample library. Power must remain
connected during saves. Read-only v0.1 playback already passed physical tests.

1. Prepare a bank and a sample directory with several WAVs. Configure MAP,
   CLASSIC and MULTI tracks and different MIDI channels; include one disabled
   track. Play them via MIDI without manual arming.
2. SAVE button: K1 SAVE AS, K2 character position, K3 character. Name the project
   e.g. PUNKY01. PLAY twice to confirm. Watch the bordered progress bar and percentage advance even within a large WAV, then FINALIZING PROJECT and PROJECT SAVED.
3. After automatic MIDI resume: verify the saved state sounds the same. In ENV, project-owned
   sample categories appear as PRJ INSTRUMENTS / PRJ SAMPLES. Edit a channel or
   assignment, SAVE > SAVE > PLAY twice.
4. SAVE > LOAD (K1), K4 select PUNKY01, PLAY twice. Verify edits, disabled tracks,
   mixer values and assignments restored. HOME settings remain independent. MASTER follows the physical knob, never project data. No reboot needed.
5. SAVE AS PUNKY02; confirm both projects load separately. On a computer,
   inspect STREAMER/PROJECTS/PUNKY01 and PUNKY02: each contains its same-named
   MSP and relevant WAV trees; MAP/CLASSIC copy only assigned files and MULTI
   the whole bank. Copy one project to a second stick with STREAMER/PROJECTS
   but without the original sample library. Load and play it after MIDI is ready to verify independence.
6. Try SAVE AS with an existing project name; it must refuse without changing
   either existing project. No deliberate disconnect during writes required.

USB write error: stop further writes and check/repair the stick on a computer.
If cache sync is unsupported, saving fails rather than using an unsafe fallback.
No internal flash writes; no file deletion or project cleanup in this release.
