# Changelog

## Unreleased

- About 760 KB more free memory: opening, importing and exporting now share one spare copy of the song instead
  of keeping eight.
- Every copy of a song is 16 KB smaller (steps no longer carry an unused byte), so undo and the spare copies
  take up to 0.5 MB less on DSi. Render backups made by 1.0.0 still unrender.
- Buttons and the D-pad respond faster: checking whether a key press changed the song (for undo) took about
  20 ms on a DS on every press and repeat, now about 3 ms.
- Busy songs leave more CPU for sound: the sequencer reads the notes once per step instead of once per playlist
  track, and a step can hold 128 notes (was 48) before it falls back to a slow scan every tick. A MIDI import
  with 4-note chords on 16 channels used about 14% of a DS for the sequencer alone, now about 8%.

## 1.0.0

First public release.

**Download `DS-FL-v1.0.0.zip` below.** Unzip it, copy the `dsfl` folder to the root of your SD card (next
to `_nds`), then open `dsfl/DS-FL.nds` from TWiLight Menu++. You'll need about 40 MB free. Full steps are
in `HOW TO INSTALL.txt` inside the zip.

I built this with AI, so it's not perfect. If something breaks, open an issue. And if you want to make it
better, go for it: fork it, change it, send me what you make.

What's in it:

- Channel rack (16 channels, up to 64 steps, rolls, velocity graph), piano roll with slides, playlist with
  pattern and audio clips, mixer with 8 inserts, EQ, delay, reverb, sidechain and a soft clipper on the master.
- Instruments: Sampler with slicer and tempo sync, DS Synth, Wave Draw, the built-in DS Rompler, the
  General MIDI bank, your own SoundFonts and Syrum, a wavetable synth with its own editor and 42 presets
  (one live Syrum per project).
- Three Y2KRAZY drum kits (Vol 1, Vol 2, Young Money); Vol 1 is the default kit.
- Render to audio: turn any channel into a WAV that plays back for almost no CPU, and Unrender to get the
  instrument back.
- Pads: drums, chords with an arpeggiator, XY performance pad; recording with count-in.
- Five themes and a colour editor, visualizers, picture help, a 10-step tutorial.
- WAV export with a share card; Wi-Fi page to download mixes, stems, MIDI and projects and to send MIDI,
  WAV, MP3/M4A, SoundFonts and projects to the DS.
- MIDI import, now up to 2048 notes (was 1024), with your own kits or the built-in drums.
- Fixed: Done / X on the Wi-Fi page could stop responding after a download.
- Fixed: long file and folder names could be cut off (kit demo preview, MIDI list, uploads, ZIP names).
