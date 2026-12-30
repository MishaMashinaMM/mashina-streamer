# MASHINA STREAMER

Six-track FM1 USB-streaming sampler. First-stage v0.1 establishes the read-only
sample browser, assignment workflow and independently playable track modes.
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
```

Use FAT32 and PCM16 mono WAVs at 11,025 / 22,050 / 44,100 Hz. STREAMER is required
and the three category folders can contain child folders of WAVs. No root WAV fallback
or arbitrary deeper folders in this version. SEL browses all three categories but
only WAV files. ASCII long names up to 22 characters are supported with valid FAT LFN;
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
assignments until USB remount or reboot. No persistence or project writing yet.

## Controls

- **HOME**: performance overview, PRESETS selects track, PLAY arms/disarms assigned tracks.
- **SEL (SCL panel button)**: K2 category, K3 child folder, K4 alphabetically sorted WAV list.
- **ENV**: PRESETS selects track. Page 1: K1 mode, K2 channel, K3 ON/OFF, K4 trigger
  (MAP fixed ONE SHOT). OCT+ opens assignment page, OCT- returns.
- **ENV assignment**: K1 MAP note / CLASSIC root; K2 OFF, INSTRUMENTS or SAMPLES;
  K3 child folder; K4 WAV. Turning K2 or K3 selects the first alphabetical file.
  Changing MAP note restores that note's actual assignment. In MULTI, K2 is fixed,
  K3 selects the whole bank (default first), and K4 browses its WAVs; K1 displays
  the selected file's suffix note read-only. File lists wrap both directions.
- **PLAY on SEL or ENV assignment**: preview selected WAV at original speed.
  PLAY again stops; EOF stops automatically. Stop before making other changes.
- **SELECT**: inherited master listening level. No per-track volume/pan or global
  setting pages in this stage.

Connect a powered USB OTG stick and TRS MIDI controller. Press HOME/SEL/ENV to
mount, then assign tracks. HOME PLAY arms TRS performance. No external MIDI triggers
during file preview. No USB write, rename/delete/move/copy/conversion, FX, EQ,
ADSL, sequencer or project IO in this stage.

The existing 17 voice descriptors are shared by all modes. The 60 KiB streaming arena
is smaller than the original 72 KiB to retain six full 128-note MAP tables and browsing
state. Large banks may require onset prefill; native tests are not physical performance
measurements. Passive U and DMA counters indicate playback streaming issues.

## Build and installation

Install only the gated app-only FWSC using MASHINA LOADER, not raw flashing or a
normal updater. See [first test](docs/FIRST-TEST.md). Native and actual target layout
checks precede artifact creation; the independent loader simulation verifies both
flash geometries and exact authorized write ranges. Pinned safety gates are unchanged.
See [DEV_STATE.md](DEV_STATE.md) and [AGENTS.md](AGENTS.md).

## License

GPL-3.0-only. Hardware and engine provenance in firmware/UPSTREAM.md.
