# MASHINA STREAMER — checkpoint

## Stage
v0.1 first SEL/ENV implementation derived from MASHINA STREAM v0.7.1 (89ff44f2c79fe6312fff887cff5c55712b474e3b). STREAM physical evidence: ~6 simultaneous 44.1 kHz MULTI voices, ~10–12 at 22.05/11.025 kHz without perceived onset latency. STREAMER target/physical pending. Source repository untouched.

## Architecture
- `core/browser.c/.h`: strict STREAMER/{INSTRUMENTS,SAMPLES,PROJECTS}/child/WAV catalog, no root fallback, case-insensitive alphabetical eight-entry window with forward/back wrapping, no arbitrary file-count cap. MAP stores 128 independent compact references per track (folder/category, cluster, size); CLASSIC keeps root and file; MULTI keeps instrument directory and exact suffix lookup. Configuration session-only, cleared on remount.
- `core/pitch.c/.h`: MAP uses note-indexed arbitrary source records; fixed native pitch one-shot. CLASSIC variable speed ±24 semitones; MULTI native speed by 000–127 suffix. Six independent channels; all modes share 17 voice descriptors, adaptive sector pool, immutable attacks, per-voice FAT cache, generation/epoch checks. 60 KiB arena (15 pages; 12 KiB reallocated from previous 72 KiB for six full MAP tables/UI). Multi/MAP reserves at least 32 KiB streaming, rate-weighted attack budget; dense maps may prefill before playing. No USB in IRQ. Master SUM fixed level, inherited SELECT listening volume (no new mixer controls).
- `firmware/main.c`: HOME PLAY arm/stop; SEL/SCL K2 category, K3 folder, K4 WAV, PLAY native-speed audition/stop; ENV PRESETS track, first page K1 mode/K2 ch/K3 ON-OFF/K4 GATE/SHOT (MAP forced one-shot); OCT+ assignment page K1 MAP note or CLASSIC root, K2 OFF/category, K3 child, K4 WAV. MULTI K1 inferred, K2 fixed. K1 MAP restores prior assignment; category/folder changes default first alphabetical file; MULTI folder autoassigns whole bank. PLAY previews raw selected WAV, no TRS MIDI routing during preview. Idle complete panel scan from pinned MASHINA map, armed three-column scan unchanged. Stop before browsing/editing. Strict read-only USB, no file modification/project/FX.
- `firmware/keys.h`: physical ENV/HOME/SCL and PRESETS/K1–K4 coordinates from MASHINA revision 730eaceb81f57020c2ff81fcc1db261e4b4305d3, no imported full input driver. Physical mapping verification pending.

## Verification
Optimized and ASan/UBSan native tests pass (local leak sanitizer disabled under ptrace), 32-bit freestanding syntax passes. Native inherited pitch/interpolation, mixer, ring ownership, MIDI/retrigger, 17 simulated low-rate voices, nested FAT/LFN, 360/768-note banks; new strict catalog, sorted/wrapped browsing, recall, arbitrary mapped note, mixed MAP/CLASSIC/MULTI, per-track gate. Reduced audio arena may change real polyphony; dense caches can delay attacks. Actual target memory audit and audio/UI behavior pending.

## Package gate
Same 128 KiB XIP / 96 KiB RAM guards, pinned SDK hashes, app-only tag/layout, pinned MASHINA LOADER a62e64c9 independent exact full-flash before/after audit for both 1 MiB geometries (143 app sectors 0x4000–0x92fff). No firmware writes. New target artifact name only.

## Next
Gated FWSC and physical test of SEL/ENV buttons, PRESETS and K roles, sorted directory browsing, audition and all three track modes together. Consolidate feedback before mixer/FX/file writes/project work.
