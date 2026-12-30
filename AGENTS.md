# MASHINA STREAMER development rules

- Product firmware derived from MASHINA STREAM v0.7.1; keep the experimental source and all other MASHINA repositories unchanged.
- Functionality, audio timing, usage efficiency and hardware/flash safety are equal requirements.
- Read AGENTS.md and DEV_STATE.md first, read only relevant files, batch changes and run targeted native regressions. Never trigger a FWSC build without explicit user agreement; while waiting, stage changes on a non-main branch (main pushes automatically build). Do not repeatedly poll CI.
- All UI pages must use retained, field-local LCD updates: unchanged glyphs, labels, rows and borders must issue zero transfers. Knob movement must never clear/repaint the full page; mode changes clear only the changed content body. Every K1–K4 option uses the same six-pixel cell inset via ui_k_option. Preserve the display regression tests.
- Never perform USB reads in an audio IRQ. Only consume prepared RAM buffers there. Publish immutable source tables before enabling automatic MIDI; preserve generation checks and foreground refill. Pause for exclusive USB/cache operations and automatically resume; no manual arm or stale queued notes.
- Hardware-test workflows must exercise actual product features, no diagnostic-only controls or mandatory reboot/power cycles. Passive counters allowed.
- Current scope: SEL/ENV MAP/CLASSIC/MULTI, SAVE/LOAD/SAVE AS, HOME device controls and GLO track mixer/tuning. USB writes restricted to self-contained projects under STREAMER/PROJECTS, with FAT bounds, dirty-volume guard, readback and sync; no source WAV overwrite or deletion. No FX, per-note mixer or ADSL yet. HOME preferences session-only; project stores track mixer but no device settings. Physical MASTER pot exclusively controls live listening volume; never restore gain from projects.
- No flash writes from firmware. Preserve pinned app-only FWSC layout and independent loader audits, both geometries, exact write-set and same-device backup checks. No OTA/raw flashing or write-range expansion.
- Retain GPL/upstream attribution. Do not import unused synth/sequence/UI code or unverified hardware drivers wholesale.
