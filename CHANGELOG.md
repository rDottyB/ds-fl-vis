# Changelog

## 1.1.0

**Download `DS-FL-v1.1.0.zip` below.** Copy its `dsfl` folder over your old one (your songs, samples and
kits stay put). On a 3DS, see the "3DS / 2DS" section of the README, or install it from Universal-Updater.

New:

- Automation. In tweak mode tap REC and move a knob while the song plays. Each knob you move gets its own
  lane under the playlist (up to 8 a beat). Draw on a lane, drag the points, and Y deletes the one you picked.
  Works on channel volume, pan, pitch, the synth knobs, mixer volume, pan, EQ and sends, swing, the
  new Syrum macros and almost every knob inside Syrum (filter, envelopes, LFOs, distortion, delay,
  reverb, oscillators). In Syrum, R+START turns REC on.
- Export to the SD card: L+X (or File > Export) gives you Mix, Stems (one WAV per mixer track) and MIDI, for
  the whole song or just the pattern. Everything lands in `dsfl/exports/<song name>/`, nothing gets
  overwritten, there's a progress bar with Cancel, and it checks the card has room first.
- Chop view: hold a sampler channel > Chop sample... (or the Chop button in the sampler). Slice into 4, 8
  or 16 parts or on the hits, then add, move or delete lines; they snap to zero crossings and every slice
  gets a short fade. Send the slices to the piano roll (C5 and up) or out to their own channels.
- Swing in the channel rack title bar (drag the % box), 0 to 75%. Any channel can ignore it (hold the channel >
  Ignore swing) so hi-hat rolls stay tight.
- 3DS / 2DS: a forwarder CIA (DS-FL on the HOME Menu) and a Universal-Updater store, each with a QR code
  on the GitHub page (scan the store in Universal-Updater, or the CIA in FBI).
- Syrum gets a plugin window with four macro knobs (cutoff, resonance, wavetable position, reverb).
  "Open Syrum" in it takes you to the full editor.
- File > New... has an Empty project (just the kit, nothing programmed).
- Help pages for automation, chop and export. The help is rewritten in plain sentences, and each page
  numbers only the parts it explains.

Changed:

- Songs are saved as version 4. Songs from 1.0 open fine (their swing is converted so it sounds the same),
  but 1.0 can't open songs saved in 1.1.
- Swing now goes from 0 to 75% and pushes the second 16th later than before at the same number.
- L+X opens the export window instead of exporting straight away. Press A in it for the old quick mix.
- The piano roll title shows the channel name in full.
- Pattern menu > Duplicate this pattern copies the steps and notes into a free pattern.
- Settings > Speakers > Loud turns the live sound up 6 dB with a soft limiter, for 2DS / 3DS speakers.
  Exports stay at their normal level.
- Kits don't need a `kit.txt` any more. Drop a kit folder into `dsfl/kits/` as it came, subfolders and
  all, and "Load kit into rack" picks the kick, clap, hat, snare, perc, 808 and open hat by their file or
  folder names. "Demo loop" only shows up when the kit has a `demo.wav`.
  A `kit.txt` still works if you want to pick the sounds yourself.

Fixed:

- Closing the lid while a beat played could leave a harsh noise, or freeze Syrum on a 3DS. DS-FL now
  stops the beat cleanly when the lid shuts, and it's ready to play again when you open it.
- Recorded and hand-drawn automation keeps only the points it needs (the peaks and corners), so lanes
  look clean and dots only show on the lane you've selected.
- Syrum's keyboard played softer than the same notes in the song. It now plays in the same velocity range.
- A sample placed on the playlist kept playing past the end of its clip, so cutting it did nothing to the sound.
  It now stops where the clip ends, with a short fade so there's no click (thanks neptunekiddd).
- Picking up a clip you'd cut on the playlist and placing it somewhere else now places the cut piece,
  not the whole pattern.
- The scrollbar on the right of the piano roll can be dragged, or tapped to jump up and down the keys
  (thanks Peter0x44).
- Opening a song with fewer channels than the one before didn't free the extra channels' samples, so sample
  RAM slowly filled up. Fixed.
- Loading `02 808.wav` names the channel "808" instead of "02 808".
- In the piano roll, note names on tightly packed notes no longer print over each other, and a clip you drag
  on the playlist no longer shows its name on top of other clips' names.
- The sampler shows "-" for the loop BPM when it can't tell, instead of 0.
- Closing the lid while the Wi-Fi page is open keeps the transfer going instead of pausing.
- Songs now remember their sounds relative to the `dsfl` folder, so a song made on one SD card plays on
  another (or on a flashcart). Songs saved with the old full paths find their sounds in the new place too.
- When playlist clips overlap, each clip's name stops where the next clip starts instead of printing over it.
- "16 steps", the page counter, the chord labels and the sampler's Chop button no longer touch the
  buttons next to them.
- Settings could show silly CPU numbers ("notes 10214%") for a moment when you opened it. Fixed.
- Swapping the screens (tweak mode) no longer flashes a moment of old playlist under the transport bar.
- Exporting an untitled song names the folder "Beat 1" (like Save does) instead of "My beat".
- Deleting the Syrum channel removes its automation lanes.
- Short track names with a number keep the number ("Lo 15" instead of "Loo 1").
- Open, New, MIDI import and Recover replaced your song without asking. If it has changes you haven't
  saved, they now ask first: A or the button goes ahead, B or Keep it stays on your song (thanks thenetlogs).
- Autosave never ran while a song was playing. Now it does, after 2 seconds without a tap or a button
  press, and the music keeps playing (thanks thenetlogs).
- A broken MIDI file could freeze DS-FL during import (thanks thenetlogs).
- The 3DS HOME Menu chime played as beeps. The banner sound is stereo now, as the 3DS expects (thanks Peter0x44).
- The README has a section for the white screen some DSi owners get at start, and a table of where
  DS-FL runs.

Faster and lighter (thanks thenetlogs):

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
