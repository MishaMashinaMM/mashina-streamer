# MASHINA STREAMER

Six-track FM1 USB-streaming sampler. v0.3.0 adds HOME device settings, six-track GLO mixer/tuning, stereo output and selectable mix gain to self-contained USB project storage, sample browsing and three simultaneous track modes.
Derived from the MASHINA STREAM experimental engine; that repository remains separate.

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
and the three category folders can contain child folders of WAVs. No root WAV fallback or arbitrary deeper library folders. Loaded projects expose
their own INSTRUMENTS/SAMPLES branches in SEL and ENV as PRJ categories. ASCII long names up to 22 characters are supported with valid FAT LFN;
otherwise the short alias is shown. Instrument filenames must end with the exact
three-digit MIDI note 000–127 before .WAV, with no duplicate notes in one instrument.
MAP can use any WAV filename.

## Modes

| Mode | Assignment |
|---|---|
| MAP | One independent WAV per MIDI note, any source from INSTRUMENTS or SAMPLES. Original speed, one-shot. OFF means unassigned. |
| CLASSIC | One WAV, K1 root, variable-speed transposed ±24 semitones. |
| MULTI | One entire INSTRUMENTS child folder, original speed and exact suffix mapping. |

Each of six tracks has a mode, MIDI channel and ON/OFF. CLASSIC/MULTI support
GATE or ONE SHOT. Start with unassigned MAP tracks. Modes can retain their independent
assignments until USB remount or reboot, or persist all of them together with SAVE.

## Controls

- **HOME**: system controls and audio settings; SELECT changes pages. PLAY arms/disarms assigned tracks.
- **GLO**: track overview and combined mixer/tuning page; SELECT changes pages, PRESETS selects track. K1 volume (0–100%), K2 pan (L100–R100), K3 transpose (±12 semitones), K4 trigger delay (0–250 ms). Mixer settings apply on the next arm.
- **SEL (SCL panel button)**: K2 category, K3 child folder, K4 alphabetically sorted WAV list.
- **ENV**: PRESETS selects track. Page 1: K1 mode, K2 channel, K3 ON/OFF, K4 trigger
  (MAP fixed ONE SHOT). OCT+ opens assignment page, OCT- returns.
- **ENV assignment**: K1 MAP note / CLASSIC root; K2 OFF, INSTRUMENTS or SAMPLES;
  K3 child folder; K4 WAV. Turning K2 or K3 selects the first alphabetical file.
  Changing MAP note restores that note's actual assignment. In MULTI, K2 is fixed to INSTRUMENTS unless a loaded project has its own bank folder (K2 switches library/project),
  K3 selects the whole bank (default first), and K4 browses its WAVs; K1 displays
  the selected file's suffix note read-only. File lists wrap both directions.
- **PLAY on SEL or ENV assignment**: preview selected WAV at original speed.
  PLAY again stops; EOF stops automatically. Stop before making other changes.
- **MASTER (physical volume knob)**: live output level, including previews. SELECT changes HOME/GLO pages, never volume. HOME settings are independent of projects.

Connect a powered USB OTG stick and TRS MIDI controller. Press SEL/ENV/SAVE or PLAY to
mount, then assign tracks. HOME or GLO PLAY arms TRS performance. No external MIDI triggers
during file preview. No manual rename/delete/move/conversion, FX, global performance EQ, ADSL or sequencer in this stage.

The existing 17 voice descriptors are shared by all modes. The 60 KiB streaming arena
is smaller than the original 72 KiB to retain six full 128-note MAP tables and browsing
state. Large banks may require onset prefill; native tests are not physical performance
measurements. Passive U and DMA counters indicate playback streaming issues.

## SAVE — USB projects

Stop playback, then press SAVE. K1 chooses LOAD, SAVE or SAVE AS. LOAD uses K4 to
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
disabled tracks are included, together with track volume, pan, transpose and trigger delay (MSP2; MSP1 loads with neutral mixer settings). Physical MASTER volume is live and never restored from a project. Identical dependencies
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

GLO 1/2 shows the six tracks. GLO 2/2 shows all six tracks and their four mixer values in one table (K1–K4 column headers; PRESETS selects the highlighted row). MAP transpose changes playback pitch, not pad assignment; CLASSIC adds pitch shift to the existing root-relative range; MULTI selects the transposed exact note WAV (missing notes do not play). Offset is a positive trigger delay, not a sample start trim; gate note-off cancels pending triggers. Stop playback before editing, then PLAY to re-arm. No new FX or per-note controls.
