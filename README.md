# MASHINA STREAMER

**[User Manual — HTML (offline, firmware v0.22.0)](docs/USER-MANUAL.html)** — download the HTML file and open in your browser. Included in all newly packaged FWSC artifacts.

Six-track FM1 USB-streaming sampler. v0.22.0 introduces 44.1 kHz stereo Wi-Fi final-mix VBAN OUT to an external recorder (hardware validation pending). v0.21.1 retains USB-streamed editable MPR arrangements and removes simultaneous output WAV recording after hardware testing. External USB audio and Wi-Fi input recording remain available. New arrangements use inline pattern references and disk-backed rows; capture limits follow FAT32 capacity, safe USB throughput and extent availability, not a fixed launch or reference count. v0.20.0 adds recording, editing, saving and replaying live song/scene launches, automatic piano-roll octave selection, four-row FX and MAP note settings, and a twice-as-loud metronome. v0.19.0 adds pattern edit tools, sequenced-track mute/solo, replace recording, adjustable onset quantization and swing, four-row HOME settings, universal octave/audio CPU/battery status, and a three-times-louder metronome. v0.18.0 introduces a dedicated SEQ navigation mode, polyphonic piano roll, step-key entry, visible pattern management, variable time signature, metronome and optional count-in. v0.17.0 adds independent track scenes (96 clip slots and 48 combination presets); v0.16.0 adds linear song arrangement and live pattern launching; v0.15.1 adds USB-backed named pattern banks; v0.15.0 adds a six-track MIDI pattern sequencer with realtime overdub, independent lengths and MIDI export. v0.14.1 adds independent EDIT audition cursor, hold-to-audition full loops and fixed SEL modal redraw. v0.14.0 adds a shared BPM grid, per-track trigger quantization and tempo-synchronized loop playback. v0.13.0 adds sample loop editing, forward sustain loops, optional natural release tails, seam crossfades and zero-crossing snapping. v0.12.0 adds idle-only SEL file management, instrument renaming/renumbering and RAM-sized chopping without a fixed slice ceiling. v0.11.0 adds permanent per-USB WPA2 identity, storage-limited USB/Wi-Fi recording, adjustable chop spacing, trimmed instrument export, and assisted note-by-note multisampling. v0.10.0 adds Wi-Fi VBAN recording (first hardware-test candidate), internal keyboard, sample chopping and MAP per-note controls/choke groups. v0.9.0 adds threshold-triggered recording, pre-roll, silence auto-stop and trim, adjustable recording limit and saved-take shortcuts. v0.8.4 buffers short recordings before writing, adds an explicitly confirmed USB write benchmark and retains the exact failed bulk packet diagnostic. v0.8.3 adds adaptive recording write pacing, EP4 session cleanup and verified recovery of interrupted recordings. v0.8.2 adds deferred recording readback verification, a wider microphone scheduling window, and specific REC errors. v0.8.1 adds non-destructive EDIT trim, normalization/gain, fades, reverse and new-WAV export. v0.8.0 combines exclusive direct-to-USB recording with checked four-sector writes, USB transaction pacing and retained storage-phase error reporting, improved panel LED timing, the EDIT waveform/trim audition screen, and expanded RAM and application flash budgets. v0.6.0 adds USB performance metrics and 64 MIDI CC macros on LFO, with nine FX pages, independent track effects and tempo-synced delay. Includes automatic MIDI readiness, global EQ, HOME device settings, GLO mixer/tuning, stereo output, selectable mix gain, self-contained USB projects and three simultaneous track modes.
Derived from the MASHINA STREAM experimental engine; that repository remains separate.

At power-on, the monochrome MASHINA STREAMER splash displays the firmware version and a vertically pulsating waveform for three seconds before HOME. The bootloader shortcut bypasses the splash.

## USB stick layout

```text
STREAMER/
  INSTRUMENTS/
    PIANO/
      PIANO036.WAV
      PIANO037.WAV
  SAMPLES/
    IND_DRUMS/
      HARDKICK.WAV
      SNARE.WAV
  PROJECTS/
    LIVESET/
      LIVESET.MSP
      INSTRUMENTS/PIANO/PIANO036.WAV
      SAMPLES/IND_DRUMS/HARDKICK.WAV
```

Use FAT32 and PCM16 mono WAVs at 11,025 / 22,050 / 44,100 Hz. STREAMER is required
and ENV assigns WAVs from child folders of INSTRUMENTS and SAMPLES. SEL can browse deeper library folders, but files outside the playable hierarchy cannot be assigned. PROJECTS packages are opaque in SEL; loaded projects expose their private INSTRUMENTS/SAMPLES in ENV as PRJ categories. ASCII long names up to 22 characters are supported with valid FAT LFN;
otherwise the short alias is shown. Instrument filenames must end with the exact
three-digit MIDI note 000–127 before .WAV, with no duplicate notes in one instrument.
MAP can use any WAV filename.

## Modes

| Mode | Assignment |
|---|---|
| MAP | One independent WAV per MIDI note, any source from INSTRUMENTS or SAMPLES. Original speed and one-shot by default; per-note mixer and trigger settings. OFF means unassigned. |
| CLASSIC | One WAV, K1 root, variable-speed transposed ±24 semitones. |
| MULTI | One entire INSTRUMENTS child folder, original speed and exact suffix mapping. |

Each of six tracks has a mode, MIDI channel and ON/OFF. CLASSIC/MULTI support
GATE or ONE SHOT. Start with unassigned MAP tracks. Modes can retain their independent
assignments until USB remount or reboot, or persist all of them together with SAVE.

## Controls

- **HOME**: system controls and audio settings; SELECT changes pages. PLAY is panic on the first three pages (stop voices without disabling MIDI); WIFI OUT uses PLAY to start/stop transmission.
- **GLO**: SELECT changes pages, PRESETS selects track. Page 1: track type read-only, K2 MIDI channel, K3 ON/OFF, K4 gate/shot (MAP shows NOTE; edit each note in ENV). Page 2: K1 volume (0–100%), K2 pan (L100–R100), K3 transpose (±12 semitones), K4 trigger delay (0–250 ms). Page 3: global EQ low/mid/high (±15 dB), K4 ON/OFF. Page 4: USB performance (see below). Volume/pan are live; transpose/delay apply to subsequent triggers.
- **SEL (SCL panel button)**: single-page tree of STREAMER contents, folders before WAVs in alphabetical order. PRESETS selects a row, OCT+ expands a folder, OCT− collapses it. PLAY auditions a WAV; EDIT opens it.
  - K1 COPY / PASTE and K4 MOVE / PASTE: turn forward to select the source, select another folder (or a file in it), turn forward again, then confirm with OCT+. Turn backward to clear the clipboard.
  - K2 RENAME: K1 chooses character position, K2 changes character. OCT+ confirms, OCT− cancels. K3 DELETE requires confirmation.
  - ALGORITHM on a library folder opens NEW FOLDER; on a direct INSTRUMENTS bank it opens RENUMBER (K1 signed note shift). Renaming a bank also renames its numbered WAVs to the new prefix, preserving note numbers. The prefix uses up to five filename characters. Renumbering rejects duplicate/out-of-range notes.
  - A name collision requires a separate explicit overwrite confirmation; folder overwrite merges matching contents and leaves unrelated destination entries intact. Root/category/output folders and WIFI.KEY are protected, PROJECTS packages cannot be opened or edited, and only inactive projects may be deleted. Project copies are made through SAVE AS.
  - New searches and filesystem mutations require silence and an idle USB owner. Existing visible rows remain selectable while playing; stop active voices or preview before continuing. Operations do not cut playing sound. MIDI resumes automatically after exclusive USB work. Current library assignments follow valid moves/renames or clear if the new path is not playable; saved private project copies are independent. Copy/move data is verified; a failed copy phase leaves the move source in place. Back up the stick: FAT32 is not journaled, and interrupted multi-file operations can leave partial destination results or require repair.
- **ENV**: assignment page for the track selected in GLO. PRESETS changes its mode (MAP, CLASSIC, MULTI). The large heading shows the track and full mode name.
- **ENV assignment**: K1 MAP note / CLASSIC root; K2 OFF, INSTRUMENTS or SAMPLES;
  K3 child folder; K4 WAV. Turning K2 or K3 selects the first alphabetical file.
  Changing MAP note keeps K2–K4 and the visible WAV list unchanged, without editing its assignment. K2/K3/K4 browse without changing assignments. Short-press ENV to apply the highlighted WAV (or OFF); a persistent confirmation appears. The MAP line shows the selected MIDI note's actual assigned WAV filename or UNASSIGNED. OCT−/+ always change the keyboard octave on ENV. In MULTI, K2 is fixed to INSTRUMENTS unless a loaded project has its own bank folder (K2 switches library/project),
  K3 selects the whole bank (default first), and K4 browses its WAVs; K1 displays
  the selected file's suffix note read-only. File lists wrap both directions.
- **PLAY on SEL or ENV assignment**: preview selected WAV at original speed.
- **EDIT**: choose a WAV in SEL (or ENV), then press EDIT. SELECT changes five pages without wrapping:
  - **TRIM**: K1/K2 set start/end, K3 zooms and K4 scrolls the waveform. Broad views are approximate; zoom in for exact peaks and one-frame adjustment. ALGORITHM moves the independent audition cursor; PLAY auditions from it to the WAV end. Hold OCT+ to test the trimmed attack, loop and release.
  - **LOOP (5/5)**: see Sample looping below.
  - **PROCESS**: K1 gain 0–200% in 5% steps (turn past 200% for peak normalization), K2/K3 fade in/out 0–2000 ms, K4 reverse. The waveform shows the source, not rendered processing.
  - **SAVE** twice on either EDIT page creates a new PCM16 mono WAV at the source rate, combining trim and processing. Results go to `STREAMER/SAMPLES/EDITED/edit001.wav` onward. The original file and its assignments remain unchanged. PLAY on PROCESS auditions the latest saved result while the current settings match it; otherwise it plays the unprocessed trim. SEL returns to the original browser selection. Playback pauses during exclusive export and resumes automatically.
  PLAY again stops; EOF stops automatically. Preview temporarily pauses MIDI playback and restores it automatically.
- **MASTER (physical volume knob)**: live output level, including previews. SELECT changes HOME/GLO/FX pages, stopping at the first and last page (no wrapping), never volume. HOME settings are independent of projects.

Connect a powered USB OTG stick and TRS MIDI controller. Press SEL/ENV/SAVE/GLO to mount, then assign tracks or load a project. MIDI input is ready automatically after cache preparation; there is no manual arming. During preview, source changes or project IO, playback pauses safely and resumes automatically. SEL directory reads that require USB and all SEL file mutations wait until playback is idle. ENV assignment changes and project IO retain their existing exclusive pause behavior. Sequencer transport stops for exclusive sample/USB operations; live MIDI resumes automatically. No ADSR or song arrangement in this stage.

The existing 17 voice descriptors are shared by all modes. The expanded 256 KiB
audio arena provides up to 128 KiB for MAP/MULTI source metadata and attack caches,
with at least 128 KiB for streamed bodies and up to 16 KiB read-ahead per voice.
Exclusive recording reuses the arena for a 224 KiB PCM ring. Very large banks may
still require onset prefill; physical USB bandwidth and CPU limits remain unchanged.
Passive U and DMA counters indicate playback streaming issues.

## HOME 4/4 — Wi-Fi OUT (44.1 kHz stereo)

Prepare saved patterns/song/scene and samples, stop sound, select HOME WIFI OUT using SELECT and press PLAY to enable the hotspot. Join the displayed network on the computer/phone; K1 selects an authenticated DHCP client's IP. Start a VBAN receiver for UDP 6980, stream `STREAMER-OUT`, 44.1 kHz stereo PCM16. On a computer the included standard-library recorder is `python tools/vban_record.py performance.wav` (new file only). Press PLAY on WIFI OUT to start, then use HOME, FX, LFO, GLO mixer/EQ and SEQ pattern/song/scene playback. FM1 still plays locally; its hardware MASTER level is in the transmitted mix. REC anywhere or PLAY on WIFI OUT stops and finalizes the packet stream, and shuts down the hotspot. Stop/close the receiver to finalize its WAV.

While OUT is enabled, project/library/sample edits, pattern file/step writing, external audio REC and all MPR TAKE actions are unavailable. The workspace is exclusive; no simultaneous MPR capture. USB playback is prioritized, with OUT stopped and a status displayed on queue, transport, or audio deadline failure. The receiver detects gaps and keeps the contiguous WAV prefix. The 6 Mbps OFDM transmit path needs real FM1 hardware testing; no lower-rate fallback.

## SAVE — USB projects

Press SAVE. K1 chooses LOAD, SAVE or SAVE AS. Actual project IO temporarily pauses MIDI and resumes automatically after success. LOAD uses K4 to
select a project folder. SAVE updates the current project. SAVE AS uses K2 to
select one of eight positions and K3 to choose a character (A–Z, digits, underscore,
hyphen; trailing spaces shorten the name). PLAY selects, PLAY again confirms.
HOME exits. While saving, the bottom bar shows the percentage of sample bytes
copied, compared or reused. Scanning and finalizing are labeled separately;
100% is reached only after the project is saved, synchronized and reloaded.
The current project name is shown on the SAVE page; assignments
remain live after loading or saving. Reboot is not needed.

Each project is a directory under STREAMER/PROJECTS with its same-named MSP
settings file and independent INSTRUMENTS/SAMPLES folders. MAP and CLASSIC copy
only assigned WAVs; MULTI copies its complete bank. Inactive mode assignments,
disabled tracks are included, together with track volume, pan, transpose and trigger delay, track FX, global EQ, BPM, per-track quantization/loop sync and CC macros (MSP7 adds timing, MSP1–MSP6 default timing OFF; MSP6 includes all MAP note settings; MSP1–MSP5 use default note settings; MSP4 retains its original 32 macros, MSP1–MSP3 load with default new parameters, BPM and empty macros). Physical MASTER volume is live and never restored from a project. Identical dependencies
are reused; conflicting files are never overwritten (use SAVE AS with a new name).
Previously referenced multisample banks cannot gain unexpected notes during an
update. Old unreferenced project WAVs are retained. Project loading validates
settings and file references before replacing live state; filenames are relative,
never physical FAT cluster numbers. Copy the entire project directory to another
FAT32 stick with the same folder/manifest name to use it there.

SAVE writes USB only, never device flash. First hardware write test: use a backed-up
spare stick; do not unplug while saving. The stick must support SCSI cache sync.
Write failures or power loss can leave incomplete folders or a dirty FAT requiring
PC repair; FAT32 is not a journaled filesystem. No automatic deletion on failure.

## Build and installation

Install only the gated app-only FWSC using MASHINA LOADER, not raw flashing or a
normal updater. See [first test](docs/FIRST-TEST.md). Native and actual target layout
checks precede artifact creation; the independent loader simulation verifies both
flash geometries and exact authorized write ranges. Pinned safety gates are unchanged.
See [DEV_STATE.md](DEV_STATE.md) and [AGENTS.md](AGENTS.md).

## License

GPL-3.0-only. Hardware and engine provenance in firmware/UPSTREAM.md.

For v0.2 see [project hardware test](docs/PROJECT-TEST.md).


### HOME and track mixer

HOME controls: hold time (0.3–0.6 s), continuous knob speedup, idle button glow (OFF/DIM/HIGH), encoder direction calibration (K4 right, hold PLAY, rotate each indicated knob clockwise; HOME cancels). Audio: stereo/mono, speaker EQ (FLAT/LOWCUT/BASS+), MIX GAIN (OFF/LITE/FULL), ABOUT. These preferences are session-only, independent of projects; no flash or settings-file writes. Speaker EQ affects the shared analog output. OFF bypasses dynamic gain (final codec saturation remains); LITE and FULL are progressively stronger linked stereo peak control before physical MASTER. They are not the synth's identical leveler DSP.

GLO 1/5 shows the six tracks. GLO 2/5 shows all six tracks and their four mixer values in one table (K1–K4 column headers; PRESETS selects the highlighted row). MAP transpose changes playback pitch, not pad assignment; CLASSIC adds pitch shift to the existing root-relative range; MULTI selects the transposed exact note WAV (missing notes do not play). Offset is a positive trigger delay, not a sample start trim; gate note-off cancels pending triggers. There is no manual arming; mixer edits are live and source changes automatically rebuild caches. HOME/GLO PLAY is panic. No per-note mixer controls.

### Real-time processing (FX)
All three modes support independent track effects. SELECT navigates nine pages,
PRESETS selects track (BPM is global). LFO opens CC macros; REC opens the recording screen. For USB audio recording tests, connect a powered USB hub with a FAT32 stick and a class-compliant full-speed UAC1 audio input already attached before mounting. Use a backed-up spare stick. REC starts/stops exclusive recording, K1 selects 11.025/22.05/44.1 kHz, K2 adjusts input gain (0–200%). New PCM16 mono files are saved under STREAMER/SAMPLES/RECORDINGS with sequential recNNN.wav names. Playback pauses during capture and resumes after safe finalization. There is no user-set maximum duration; the FAT32 file limit and available allocatable storage are the bounds. The first 192 KiB of PCM is buffered without USB data writes (about 8.9/4.5/2.2 seconds at 11/22/44 kHz). If stopped before that threshold, PCM is written after capture stops; longer takes transparently switch to direct streaming, leaving 32 KiB incoming-audio headroom. BUFFERED SAVE indicates no concurrent storage packet was needed. Acknowledged recording batches are verified by independent physical CRC32 readback after capture stops, with verification progress, before publishing the WAV; final partial sectors and metadata retain exact immediate readback. If a capture interruption occurs and the USB transport stops cleanly, the contiguous audio captured before the fault can be saved as a verified shorter WAV (INTERRUPTED - WAV SAVED). No audio is fabricated or inserted. An unsafe stop, failed data write or failed verification prevents publication. Errors during final metadata publication may leave the volume dirty; check it on a PC before further writes. Reservation errors distinguish a dirty filesystem, no contiguous space, and other failures. After a recording, BULK MAX reports the longest observed outstanding storage packet in microseconds. On a shared-bus stall, STALL reports the associated in-flight packet duration in microseconds, last observed pending CSR (decimal), and byte offset within the BOT phase. v0.8.3 physically saved recordings at all three rates including interrupted-prefix saves up to 90 seconds; occasional missed-frame errors remain. v0.9.0 requires physical validation.

| Page | K1 | K2 | K3 | K4 |
|---|---|---|---|---|
| DRIVE | Amount | Hard/soft/fold | Tone (darkening) | Mix |
| DELAY | Amount | Free time 20–1000 ms | Feedback 0–90% | Free / 1/16 / 1/8 triplet / 1/8 / dotted 1/8 / 1/4 |
| REVERB | Amount | Size | Decay | Damping |
| CHORUS | Amount | Rate | Depth | Stereo width |
| CUTOFF | 100–16000 Hz | OFF/LP/HP/BP/NOTCH | Mix | — |
| RESONANCE | Amount | Cutoff | Filter type | Mix |
| BITCRUSH | 16–1 bit | Mix | — | — |
| DOWNSAMPLE | 1–64x | Mix | — | — |
| BPM | Global 40–240 BPM | Quantize | Loop sync length | Restart grid (idle) |

CUTOFF/RESONANCE edit the same filter. BPM drives synced delay, trigger quantization and loop sync; free-time delay ignores BPM. No external MIDI clock in this version. All effects are
bypassed by default. Each track has isolated wet history and parameters.
The delay's compact companded pool is divided among enabled delay tracks;
longer times or more delay tracks lower its wet sample rate. Changes to the
effective delay time or active delay partition clear affected echo history.
Chorus and reverb also use compact reduced-rate wet processing; dry streaming
remains full-rate. Preview is dry.
Physical MASTER and HOME speaker EQ remain independent.

### LFO — MIDI CC macros
Up to 64 project macros; each has a MIDI channel, CC number, target, range
0–127, reverse, type (RNG/TGL), and enable. To add:
1. LFO, OCT+, then move a controller CC.
2. Open FX or GLO, select the desired track/page, and turn the destination
   knob. The new macro appears in LFO. Capture does not change the target.
3. SELECT selects macro row; K1 type, K2 min, K3 max, K4 reverse. ALGORITHM (or PRESETS)
   clockwise enables, counterclockwise disables. OCT- requests deletion,
   OCT+ confirms, OCT- cancels. In learn mode OCT- cancels.
4. Play or move controller normally on any page. Range maps the full target
   range; toggle uses rising CC values >=64 with release below 64.
Targets: all FX parameters (including global BPM), GLO volume, pan, transpose,
trigger delay, global EQ gains and enable. Note routing and device-specific
HOME settings are deliberately not macro targets. Macros and BPM save/load
with a project. Reserved MIDI channel mode CC120–127 are not learnable.


The performance footer shows M (detected MIDI receive/queue losses, including
CC queue overflow), C/N (last note-on channel/note), V (active voices), U
(missing sample frames) and D (late DMA halves). Counters reset on cache
preparation; a trailing + indicates a capped display value. M is not a
count of incoming MIDI bytes and cannot detect controller-side loss.

### GLO 4/5 — USB performance
K4 clockwise runs a read-only benchmark of 96 successive physical 512-byte
sector commands followed by 96 commands interleaved across six data-region
areas. No filesystem or USB writes; real playback pauses briefly, then
automatically resumes for subsequent notes. Results are measured decimal
KB/s and average/peak physical sector latency; a cached sector is never
counted as a physical read. The USB-only estimate for 11.025, 22.05, 44.1 kHz
PCM16 mono uses 80% of interleaved throughput. It is not a polyphony
guarantee or a new voice cap. The benchmark is synthetic, not actual file
access; FAT fragmentation, pitch and DSP may change real performance.
PLAY toggles passive live monitoring (one-second windows of physical reads,
wall-time KB/s, average and peak latency, existing underrun/DMA-late counts).
Benchmark rates remain visible; latency values switch to live mode when
enabled. Idle live windows report zero load and no latency estimate. Results
reset on media change. No automatic test on mount. K4 tests and PLAY monitor
do not change track settings or save anything to the stick.

### GLO 5/5 — USB write test
Turn K4 clockwise to arm, then press PLAY to start; K4 counter-clockwise cancels before starting. Playback pauses and automatically becomes ready again after the test. The test reserves up to 2 MiB of contiguous free FAT32 space, performs sequential four-sector writes with varying data, then independently reads back and verifies every completed batch before releasing the reservation. No named file is created or existing file modified. Results show decimal KB/s, verified KiB, average and peak 2 KiB write (including CRC preparation) latency. Data writes are budget-limited to 15 seconds at terminal command boundaries; reservation, verification and cleanup take additional time. Results show only after successful verification and cleanup. This is an exclusive storage test, not a guarantee of concurrent mic capture. Use a backed-up stick; never unplug or power off during the test. Storage/verification failure can leave the FAT dirty; check/repair it on a PC before further writes.

### REC workflow

- SELECT changes between four REC pages without wrapping. Page 1: K1 rate, K2 gain, K3 trigger threshold OFF or -60 to -6 dBFS in 3 dB steps, K4 silence auto-stop OFF or 0.1–10 seconds. Page 2: K1 pre-record OFF or 10–250 ms, K2 auto-trim OFF/START/END/BOTH, K3 silence level -60 to -6 dBFS, K4 displays the storage limit. Page 3: K1 recording source USB or WIFI. Page 4: instrument recording destination, bank, note and step.
- For Wi-Fi, use a FAT32 stick and choose WIFI on REC 3/4. Join the displayed WPA2 network with the displayed password, keep the phone connected even without internet, and set a VBAN sender to 192.168.4.1, UDP port 6980, stream name STREAMER, raw PCM16 mono/stereo (11.025/16/22.05/32/44.1/48 kHz). REC reserves USB space and waits for incoming audio; then start the sender. REC stops and verifies the WAV; use the existing threshold, gain and trim options. The hotspot is active only while REC is open, credentials are persistent on the USB stick, and the phone must reconnect after leaving REC. Missing packets stop capture and preserve only the verified contiguous prefix. Wi-Fi capture was physically verified in v0.10.0; v0.11.0 credential persistence and long recording still need physical validation.
- REC arms when a threshold or START trim is enabled; REC again cancels if no sound has triggered. The input meter remains live. Pre-roll retains preceding real PCM only for a triggered start, counts against duration and intentionally preserves attack context. START trim with no explicit threshold uses the silence level; END trim cuts after the last above-threshold sample. Auto-stop uses the silence level and counts from the actual trigger. All thresholds operate on gained mono output PCM.
- After a successful normal or interrupted save, PLAY auditions the last take, EDIT opens its waveform, ENV selects it in MAP/CLASSIC (short-press ENV to apply the assignment; no implicit assignment when entering). MULTI requires an instrument folder, so select a MAP/CLASSIC track first. Last-take identity is session-local and checked against the current USB before use. Playback is suspended throughout armed/capture/finalization; it resumes automatically. No partial or unverified WAV is published.

### Internal keyboard

The 27 physical keys play only the selected track (PRESETS on GLO 1/5 and 2/5 or FX), independently of the external MIDI channel. MAP follows each note’s trigger setting; CLASSIC and MULTI follow the track trigger setting. Default F3–G5 (MIDI 53–79); OCT−/OCT+ shift by 12 notes, clamped to −4/+4 octaves. GLO track/mixer pages show the octave and current MIDI range. On ENV assignment in MAP/CLASSIC, short OCT+ shifts up; holding OCT+ for the HOME hold-time setting applies the highlighted source. OCT− is immediate. LFO retains its existing OCT shortcuts. Held notes release their original note/track across octave and track changes; keys held through an exclusive storage/recording pause do not retrigger on resume. HOME LED GLOW sets idle key brightness as well as buttons; pressed keys during MIDI-ready performance use the same bounded full-brightness pulses. No keyboard playing during recording or preview.

### Sample chopping (EDIT 3/5 and 4/5)

Select a WAV in SEL or ENV, or press EDIT after saving a recording. Trim the intended source range first. SELECT moves between TRIM, PROCESS, CHOP, EXPORT and LOOP. Changing trim boundaries resets the current chop markers. Marker storage uses the available RAM pool rather than a fixed slice count; nothing is written until confirmed export.

- CHOP K1 selects MANUAL/EQUAL/SILENCE/TRANSIENT/LAZY. MANUAL: PRESETS selects an existing boundary (or NEW), K2 moves it or the new-marker cursor, EDIT or ALGORITHM clockwise adds the cursor, ALGORITHM counter-clockwise removes a selected internal marker. K3 zooms, K4 scrolls. EQUAL: K2 selects the slice count up to available marker capacity; EDIT generates. SILENCE/TRANSIENT: K2 adjusts threshold; EDIT scans the selected range, exact PCM in 5 ms windows with 40 ms minimum separation. Automatic detection skips leading quiet and leaves contiguous slice tails; refine in manual mode. LAZY: EDIT resets markers, PLAY previews the trim and keyboard presses add markers at the rendered playhead (small DMA timing offset is possible). PLAY also previews the source in other methods.
- SAVE from CHOP opens EXPORT. K1 first MIDI note (default 36), K2 target OFF/T1–T6, K3 selected slice; PLAY auditions that slice. SAVE twice creates new PCM16 WAVs at source rate under STREAMER/SAMPLES/CHOPS, chop001.wav upward, preserving source audio (PROCESS parameters are not applied). Optional assignment commits all slices to consecutive free notes on a MAP track only after complete successful export and clean FAT finalization. Occupied notes are never overwritten; choose a free range or OFF. Completed files may remain if later export fails, but no mapping is applied. Project SAVE persists assignments as usual.

### MAP note mixer and choke groups

On a MAP track, SELECT moves between three ENV pages (no wrapping). CLASSIC and MULTI retain their single assignment page.

- 1/3: assign WAVs as before.
- 2/3: K1 note, K2 volume (0–100%), K3 pan (L100–R100), K4 transpose (±12 semitones).
- 3/3: K1 note, K2 trigger offset (0–250 ms), K3 choke OFF or group 1–8, K4 ONE SHOT/GATE.

K1 selects the same note across all pages without changing the WAV browser. PRESETS changes track mode; PLAY is panic on pages 2/3. Audition with the internal keyboard or TRS controller. Note volume/pan combine with track volume/pan live; pitch and delay add to track values at the next trigger. Trigger and choke are latched at note-on. Choke groups are independent per track: a mapped note stops the other active voices in its group, including local keyboard or TRS voices, but shared FX tails may continue. Stereo insert FX preserve per-note pan; delay/chorus/reverb use a shared mono send with the track's stereo returns. Projects save all note settings (including unassigned notes); default is unity, centered, zero transpose/offset, OFF choke, ONE SHOT. Older MSP project versions load with these defaults.

## v0.11.0 recording and multisampling

- Wi-Fi: first use creates `STREAMER/WIFI.KEY` on the FAT32 stick. The same stick retains its random WPA2 SSID/password across power cycles; a different stick has a different identity. The key is stored in plaintext, so keep it private. An invalid key is never overwritten; restore a valid backed-up key or remove it on a computer to create a new identity.
- REC: no adjustable time ceiling. Output stops and the unpublished recording is discarded if usable FAT32 space or the WAV file-size limit is exhausted. Existing files are not touched. Space is reserved in growing, batch-aligned extents; severely fragmented media may run out of usable space before every free cluster is consumed. Final verification duration scales with the recording. Dirty/failed media requires repair on a PC.
- REC 4/4: K1 selects normal recording or instrument; K2 selects `INSTRUMENTS/RECnnn`, K3 selects the next MIDI note and K4 the note step. Use threshold, pre-roll, auto-stop and trim on the first two pages. Press REC for each note. A fully verified save advances the note; occupied notes are rejected. Select the instrument folder in MULTI mode to play it. No automatic note detection or external synthesizer control.
- EDIT CHOP: SILENCE and TRANSIENT K3 changes the minimum gap (5–2000 ms). EXPORT K4 switches CHOPS / INSTRUMENT. Instrument export assigns sequential MIDI note numbers from K1, trims each slice using the chop level with 5 ms padding and creates a fresh TAKE folder. Optional K2 selects a MULTI track; assignment only after the complete verified export. Existing source and outputs are retained. Ordinary CHOPS export can exceed 128 slices; MAP and instrument export are constrained only by the 128-note MIDI range and available marker memory.


### Sample looping (EDIT 5/5)

Choose a WAV in SEL or ENV and press EDIT. Set the intended trim, then SELECT to LOOP:
- K1 loop START, K2 loop END (exclusive); PRESETS zooms and ALGORITHM scrolls. At maximum zoom K1/K2 move by individual PCM frames. Loop points stay within the trim.
- K3 CROSSFADE: 0–500 ms, limited to half the selected loop length. Very short loops allow frame-sized adjustment. A linear overlap blends the last crossfade frames into the first ones, and the next pass resumes after the overlapped head.
- K4 LOOP/TAIL: OFF (no loop), TAIL OFF (GATE loop, immediate note-off), TAIL ON (GATE loop with natural release). PLAY auditions the selected loop immediately and repeats until PLAY is pressed again; OFF auditions the trim. Stop playback before pressing EDIT to snap both boundaries to nearby zero crossings (±10 ms, rising crossings preferred; unchanged if none found). EDIT on TRIM also snaps both trim boundaries. On TRIM, ALGORITHM moves the independent purple audition cursor (zoom for single-frame precision); PLAY starts there and runs to the WAV end. Hold OCT+ on TRIM or LOOP to audition from trimmed START, sustain while held, and release according to TAIL ON/OFF. With loop OFF, release cuts the trimmed audition. These previews bypass BPM timing.
- SAVE twice creates a new WAV in SAMPLES/EDITED. LOOP SAVE and snapping require idle playback/USB ownership. All enabled loop parameters are saved in a standard forward infinite WAV smpl chunk and a STREAMER msxf chunk containing the crossfade and tail setting. Imported loops without the tail setting default to TAIL OFF. Trimming translates the stored points; reversing mirrors them. PCM is not shortened or pre-mixed by the loop; source WAVs remain unchanged. Assign the saved WAV in ENV or copy/rename it into an instrument bank. The loop follows the file through copies and project saves; no MSP schema change.
- With LOOP SYNC OFF, GATE notes on MAP, CLASSIC and MULTI play the attack from the start and repeat the selected loop for as long as the note is held. TAIL OFF stops on note-off; TAIL ON takes the next clean exit, bypassing its seam crossfade and playing the original PCM through the saved WAV end. Set LOOP END before the trim end to leave an audible tail. If a crossfade is already underway, or a streamed exit is too close for safe refill, playback waits for a subsequent seam. A pending, not-yet-started delayed note is canceled on release. Retrigger, choke, track disable and PANIC still stop the voice immediately; a tail occupies a voice until it ends. ONE SHOT still plays the whole WAV once. Crossfades and loop period are in source frames, so classic pitch changes the duration normally when LOOP SYNC is OFF. SEL/ENV audition remains finite; use EDIT LOOP to audition repetitions. Imported WAVs with a single forward infinite smpl loop are recognized; other loop types are ignored. No pitch-preserving time-stretching or latch mode yet.

### BPM-aware triggering and synchronized loops (FX 9/9)

PRESETS selects the track. K1 sets the shared global BPM (40–240, also controls tempo-synced delay; existing BPM CC macro remains available). K2 QUANTIZE and K3 LOOP SYNC are independent per-track settings. Both default OFF and are saved in the project.

- **K2 QUANTIZE:** OFF, 1/16, 1/8, 1/4, 1/2, 1 BAR, 2 BAR, 4 BAR, 8 BAR (current time signature). OFF triggers immediately as before. Otherwise an incoming TRS or physical-key NOTE ON waits until the next selected boundary of the shared audio-frame clock. Notes hitting an exact boundary can start there. ONE SHOT releases do not cancel scheduled hits; a GATE release before onset cancels it. Same-note repeats before a boundary coalesce, and chokes/retriggers take effect when the queued note actually launches. Existing positive trigger offsets are applied after the boundary, deliberately shifting the onset.
- **K3 LOOP SYNC:** OFF or the same musical lengths. Select the intended duration of one repeat, not the original sample BPM. For example, 1 BAR at 120 BPM is two seconds. On GATE notes with a valid loop, playback starts at the repeated portion (loop start plus crossfade overlap), skipping any introductory attack, and changes source playback speed so the repeat lasts the chosen duration. The crossfade is included in the effective period. A BPM change updates playing synced loops without resetting their playback phase. Combine K2 and K3 for launches and repeats aligned to the same grid; use matching subdivisions for musical alignment.
- Sync is repitching, not time-stretching. The chosen duration determines speed and pitch; CLASSIC/MAP pitch transposition is overridden for a synchronized loop, while MULTI still chooses the note WAV (including its lookup transpose). ONE SHOT and samples without valid GATE loops retain normal pitch and playback. TAIL ON continues through the saved WAV end at the synchronized playback rate. Playback ratios outside 1/8–8× the WAV's native speed are rejected rather than played off-tempo.
- **K4 RESET GRID:** turn clockwise while idle to restart at bar 1, beat 1. The grid runs while MIDI playback is ready, freezes during a temporary exclusive pause and resets on cache rebuild/project load. PLAY remains PANIC. The timing line displays bar/beat, Q queued notes, W grid boundaries deferred for buffer readiness, X dropped queue entries and R unsupported sync rates. The 64-event queue reserves free voices for prefill without cutting sounding notes before the launch. If a late/uncached clip cannot be prepared in time, it waits for a subsequent matching boundary instead of starting off-grid. Changing a track's timing cancels that track's pending notes; already-playing notes retain their selected loop length.
- The internal grid is not external MIDI Clock, MIDI pattern sequencing, or a song arranger. No extra tracks or flash writes are introduced.


## Metronome, meter and count-in (v0.18)

HOME 3/4 METRONOME: K1 click volume (0–100%, zero silent),
K2 numerator (1–16), K3 denominator (2/4/8/16), K4 REC ONLY / ALWAYS.
PRESETS chooses count-in OFF / 1 BAR / 2 BARS. The click uses no sample
voice or USB bandwidth and follows the shared audio-frame clock;
the downbeat is accented. BPM remains quarter notes per minute.
The meter is saved in the project, with 4/4 as the old-project default.
Click volume, mode and count-in are session preferences.

In SEQ SETUP choose OVERDUB or REPLACE and press PLAY. With count-in enabled,
silent REC ONLY begins immediately; otherwise it waits for the next
downbeat. After the selected complete bars, recording starts; PLAY
cancels a pending count-in. Count-in OFF keeps the normal next-downbeat
start. Manual step entry does not use count-in. Meter changes require
stopped transport and released notes. Bar divisions drive sample
quantize, synced loops, song/scene launching, arrangement length and
MIDI file time signatures; lane lengths remain independently editable.

## MIDI pattern sequencer (v0.15)

Press SEQ, then turn SELECT to navigate the piano roll, setup, pattern banks, songs and scenes. HOME contains system settings.
Saved patterns are limited by USB/FAT32 space, not by the eight RAM cache slots.
Up to eight resident patterns share 3072 note events (maximum 1024 per pattern). Each pattern has
six lanes corresponding to the sampler tracks; each lane independently
loops from 1 to 64 sixteenth-note steps. No limit on notes per step beyond
the shared pool and 17 simultaneous hardware voice descriptors.
At most 17 new sequencer onsets per grid boundary; any additional hits
or not-ready streams are reported in MISS rather than sounding late.

- **SEQ 1/4 Piano roll**: 16 steps × 12 pitches, K1 step, K2 pitch,
  K3 velocity, K4 gate duration. PRESETS changes step batch, ALGORITHM track.
  OCT+ adds; hold OCT+ and turn K1 to extend. OCT- removes the selected note,
  including its body; hold OCT- to clear all onsets at the selected step.
  Chords can occupy the same step. Manual editing requires stopped transport.
- **SEQ 2/4 SETUP**: K1 working pattern, K2 track length, K3 entry
  (OFF / STEP KEYS / OVERDUB / REPLACE), K4 BPM, PRESETS track. STEP KEYS writes
  a chord at the cursor while stopped on the piano roll. Shortening hides
  rather than deletes later steps.
- **PLAY** on any SEQ page starts on a shared musical downbeat, stops
  sequence voices only, or cancels a queued start. K1 selects a new
  pattern on the next bar while running. Live MIDI remains independently
  routed. Gate lengths act on GATE samples; ONE SHOT completes normally.
  Existing loop BPM sync and effects apply; track trigger quantization
  does not re-quantize sequenced notes. Foreground lookahead stages
  the next sixteenth without reading USB in the audio IRQ.
- **Realtime overdub**: arm K3 OVERDUB and start PLAY; once running, play FM1
  keys or TRS notes on the selected track's MIDI channel. Captures
  the selected onset quantization strength, incoming TRS velocity (internal keys use 127),
  and quantized held duration. A note is monitored live, not immediately
  duplicated at an upcoming sequencer boundary. Turn REC OFF or stop to
  finalize held notes. During an armed pattern switch capture stays on
  the currently playing pattern until the downbeat. REPLACE latches the
  selected lane and clears it only at the actual recording downbeat; cancel
  count-in without loss, or undo the take after stopping.
- **SEQ 3/4 EDIT TOOLS**: NOTE/STEP/RANGE/TRACK scopes, copy/paste,
  five-action undo/redo of the active working pattern, full-pattern
  duplication, transpose, velocity scale/randomization and delete.
  K1 scope, K2 range end, K3 action, K4 amount, PRESETS track, ALGO start,
  OCT+ apply, OCT- roll. Whole-track paste replaces the lane; smaller
  pastes overlay onsets at the cursor. Editing is stopped-only;
  sequenced-track mute/solo and ALL ON may operate during performance.
  QUANT 0–100% controls realtime onset correction; SWING 50–75% delays alternate
  steps. Both save with the project; recorded offsets persist in MPT2
  pattern files and MIDI export. History/clipboard reuse the CHOP workspace and are discarded before
  sample EDIT; no permanent reduction to CHOP or audio RAM.
- **SEQ 4/4 BANKS**: first SAVE AS a project. K1 browses banks, K2 browses
  pattern files in the selected bank, K3 chooses action and OCT+ executes.
  The bank shows its total pattern count. NEW BANK proposes BANK001;
  use PRESETS to choose a character and K4 to edit it, then OCT+ to create.
  NEW starts an empty working pattern. SAVE writes the current RAM pattern
  into the selected bank (or explicitly replaces its original file in that
  bank). SAVE AS creates an independent copy in the chosen bank. First-time
  names default to PAT00001, PAT00002, etc., based on the highest existing
  generic name in that bank; edit the proposed 1–8 character name before
  confirming. LOAD selects a saved pattern, RENAME changes its disk name,
  DELETE removes its file after confirmation, REFRESH reloads the bank list.
  OCT- cancels. An asterisk indicates unsaved changes. Names use FAT-safe
  uppercase letters, digits, underscore and hyphen.
- Pattern files: `STREAMER/PROJECTS/<PROJECT>/PATTERNS/<BANK>/<NAME>.MPT`.
  Banks and file writes/scans require quiet audio; choose and LOAD a pattern
  from the currently visible eight-entry window during playback with REC OFF.
  One sector at a time is read after audio refill, and a fully validated
  resident pattern is queued for a bar boundary. Unsaved/playing/queued
  patterns are never evicted. Save edited patterns if cache space runs out.
- **SAVE/LOAD/SAVE AS** preserves unsaved working notes in MSP9 and named
  files in the project's banks. SAVE AS copies all banks, even empty ones.
  Named patterns are reopened from the bank browser after project load;
  clean cache copies are not duplicated in the project manifest. Older
  projects initialize their previous sequence data as unsaved RAM patterns.
  Exclusive storage operations stop sequence transport; ordinary live MIDI
  returns automatically. The selected pattern and transport are session-only.
- **MIDI export**: first save a project, stop all sound, then on SEQ 2/4
  press OCT+ twice (OCT- cancels). A new `P01_0001.MID` etc. is created
  in the active project folder, never overwriting existing files.
  Standard MIDI File type 1 contains a tempo/time signature track and
  six MIDI tracks with their configured channels and velocities. The
  longest lane rounded up to a bar sets export duration; shorter lanes
  repeat and final note-offs are clipped at the endpoint. No sample
  audio or FX data in MIDI export. SAVE AS preserves pattern data, not prior MIDI export files; re-export from the new project if needed. Song arrangement and LIVE mode are available in v0.16.


## Songs and live pattern launching (v0.16)

SEQ SELECT continues beyond SEQ 4/4 to three SONG pages. Save a project
and its named patterns first. Songs reference saved pattern bank/name pairs,
not RAM slots or FAT cluster numbers. If a pattern is renamed or deleted,
the old song reference is missing until repaired (REPLACE the row).

- **SONG 1/3 ARRANGE**: choose a saved pattern in SEQ 4/4, then SELECT to
  ARRANGE. K1 selects an arrangement row; K2 sets 1–99 repetitions; K3
  selects ADD/REMOVE/MOVE UP/MOVE DOWN/REPLACE, OCT+ applies. K4 BPM,
  PRESETS sets the external launch keyboard's first MIDI note (default
  53/F3). PLAY runs from the first row, then stops after the last repeat.
  Each repetition spans the longest lane rounded up to a bar in the project meter; shorter
  lanes repeat independently. The next row is loaded during playback.
  If it is not ready for the transition, playback stops at the planned end
  rather than playing an incorrect pattern or starting off-grid.
- **SONG 2/3 LIVE**: 11 black keys latch one of 11 independent live banks;
  16 white keys launch the assigned pattern in that bank (176 assignments).
  K1 selects a song row, OCT+ arms assignment, press the desired black
  key then white key. K2/K3 can also select bank/key. OCT- cancels assignment
  or clears a selected mapping while stopped. Black keys never launch or
  stop a pattern. K4 chooses NOW, BEAT, 1 BAR, 2 BARS, 4 BARS; ALGORITHM
  selects LOOP or ONCE. NOW launches at the next audio rendering opportunity
  after the pattern is ready, with later steps on the shared grid. ONCE uses
  one cycle regardless of arrangement repeat count. PRESETS selects the
  reserved external MIDI launch channel (default 16). Use the 27 consecutive
  notes from the configured base; physical FM1 keys use their black/white
  layout independently of keyboard octave. Other MIDI channels remain
  playable. PLAY stops the sequence, or launches the selected assigned key
  when stopped. Dim assigned keys, bright active bank/playing key, blinking
  queued key. A selected live bank warms up to three assigned patterns as
  cache/headroom permits; manual launches take priority.
- **SONG 3/3 FILE**: K1 selects a song file; K2 chooses LOAD/NEW/SAVE/SAVE AS/
  DELETE/REFRESH. OCT+ twice for explicit confirmation; first SAVE or SAVE AS
  opens editable SON00001-style naming, based on the highest existing generic
  song name. K3 chooses character, K4 edits it. OCT- cancels. Song files are
  checked portable MSG1 files in `STREAMER/PROJECTS/<PROJECT>/SONGS/<NAME>.MSG`.
  A song holds up to 256 arrangement rows, all 176 live key assignments,
  launch settings and dedicated MIDI channel/base. Song SAVE is separate
  from project SAVE; unsaved song edits must be saved or explicitly discarded
  before replacing/loading an existing project. Project SAVE AS copies all
  saved song files and pattern banks.
- Named pattern and song edits, directory indexing and file writes require
  quiet audio. Ready song references can load pattern data with bounded
  foreground USB reads after audio refill, never in an interrupt. Song
  transport stops during exclusive storage/preview and resumes ordinary live
  MIDI automatically. Pattern storage remains USB-limited; RAM cache and
  per-pattern capacity are as described above.

## Independent track scenes (v0.17)

SEQ SELECT pages 8–10 add SCENE LIVE, COMBINATIONS and FILE alongside the
existing SONG ARRANGE/LIVE modes. Each scene has 6 tracks × 16 clip slots
(96 total), and 3 banks × 16 combinations (48 total). The USB pattern
library is not restricted to 96 files.

1. In SEQ, create a pattern. In PATTERN BANKS select SAVE LANE to save only
   the previously selected sequencer track as a new named MPT, or use a
   previously saved full pattern. The source lane can be extracted from
   any saved MPT and routed to any destination track.
2. Select that saved pattern in PATTERN BANKS, then go to SCENE LIVE.
   K1 chooses its source lane. OCT+ arms assignment; press one of the
   first six black keys to choose the destination track, then one of the
   16 white keys to assign the clip. OCT- clears a selected slot while stopped.
3. Black keys 1–6 latch a track; white keys launch that track's clip
   without changing other tracks. Black 7 stops the selected track;
   black 8 stops all lanes. K4 sets NOW/BEAT/1 BAR/2 BARS/4 BARS;
   ALGORITHM sets ONCE/LOOP on the selected track; PRESETS sets MIDI channel.
   PLAY starts the selected clip or stops the scene session immediately.
4. COMBINATIONS: K1 sets A1–C16, K2 selects a track, K3 sets KEEP,
   STOP, or an assigned clip. K4 sets global BPM. OCT+ captures the active
   six-track combination (silent tracks become STOP); OCT- clears to KEEP.
   Black 9–11 on LIVE latch A–C; white keys trigger combinations atomically.
   PRESETS on COMBINATIONS sets the external MIDI base (27 consecutive keys).
5. FILE: LOAD/NEW/SAVE/SAVE AS/DELETE/REFRESH, with OCT+ confirmation
   and OCT- cancellation. Saved scenes live in
   `STREAMER/PROJECTS/<PROJECT>/SCENES/<NAME>.MSC`; default names SCN00001
   etc. are allocated from the highest existing generic number.
   Project SAVE AS copies scene files, pattern banks and song files.

All lanes share the BPM grid but retain independent lengths and playheads.
Unchanged tracks continue without restarting. The foreground stages
requested clips from USB and the audio owner commits them together at an
eligible boundary; a cold clip may wait for loading and the next boundary.
The shared 3072-event pool and 17-onset per-edge budget still apply; an
oversized combination fails without replacing active lanes. Missing or
renamed source patterns need reassignment. MIDI trigger channel is reserved
during scene performance; other MIDI channels continue playing normally.
