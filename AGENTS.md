# MASHINA STREAMER development rules

- Product firmware derived from MASHINA STREAM v0.7.1; keep the experimental source and all other MASHINA repositories unchanged.
- Functionality, audio timing, usage efficiency and hardware/flash safety are equal requirements.
- Read AGENTS.md and DEV_STATE.md first, read only relevant files, batch changes, run targeted native regressions and one gated FWSC build. Do not repeatedly poll CI.
- Never perform USB reads in an audio IRQ. Only consume prepared RAM buffers there. Publish immutable source tables before arming; preserve generation checks and foreground refill.
- Hardware-test workflows must exercise actual product features, no diagnostic-only controls or mandatory reboot/power cycles. Passive counters allowed.
- First stage is read-only SEL and ENV MAP/CLASSIC/MULTI; no FX, global settings, per-note/track mixer, ADSL, persistence or USB writes. Preserve inherited master listening volume only.
- No flash writes from firmware. Preserve pinned app-only FWSC layout and independent loader audits, both geometries, exact write-set and same-device backup checks. No OTA/raw flashing or write-range expansion.
- Retain GPL/upstream attribution. Do not import unused synth/sequence/UI code or unverified hardware drivers wholesale.
