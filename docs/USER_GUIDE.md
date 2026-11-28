# Ynot user guide: your first song

The same steps are in the app as an interactive tutorial (**Help > Tutorial: Your First Song**),
with a "Do it for me" button on each step. Shortcuts: see SHORTCUTS.md.

## 1. Start
**File > New Song** gives you an audio track (microphone, guitar) and an instrument track (MIDI).
**File > New Demo Song** opens an example. Songs are folders ending in `.ynot` (in
Documents/Ynot). Ynot autosaves unsaved changes every minute and offers to recover them after a
crash; **File > Save** saves the song itself.

## 2. Connect your gear
- **Audio** (top bar): choose your interface, which inputs you record from, which outputs you
  hear, sample rate and buffer size. The window shows the round-trip latency.
- **Low Latency** (top bar): the smallest buffer your interface allows, and effects that add delay
  (look-ahead limiter, pitch correction, latent plugins) are skipped while you play and record.
  Turn it off for mixing big songs. Exports are never affected.
- **MIDI keyboards and pad controllers** work when plugged in (pads play drums and the sampler).
  Pitch bend, mod wheel and sustain work. To control a fader with a knob: right-click the fader >
  MIDI Learn > turn the knob. Transport buttons work (MMC). **Transport > MIDI Controller > Send
  MIDI Clock** syncs arpeggiators.
- **Plugins** (top bar) scans your Audio Units (Mac) and VST3 (Mac, Windows). Older Intel-only
  Audio Units load on Apple silicon automatically (see DOWNLOADS.md).

## 3. Make a beat
**+ Track > Drum track**, or press **B**: the step sequencer. Rows are drum sounds, columns are
16th notes. Click to place hits, drag to paint, Shift-click for accents, right-click for
velocity. Swing, grid (1/8 to 1/32, triplets) and length (1-8 bars) are at the top.

## 4. Play and record
- Press **R** on a track to arm it. Audio tracks: pick the input with the **In** button.
- **Record** starts recording; **Space** stops. **Count-in** gives a bar of clicks first;
  **Click** is the metronome; **Monitor** lets you hear your input through the track's effects.
- **Loop** (L) + Record = a take on every pass. Right-click the clip > **Takes** to choose.
- **Punch**: Shift-drag the ruler to set a range; only that range is recorded.
- **Keys** shows an on-screen keyboard (or play A W S E D F... on the computer keyboard).

## 5. Edit
Drag clips to move them, drag edges to trim, right-click for split, quantize, time-stretch
(Mono / Poly / Varispeed) and more. Drag a box to select several clips; Cmd+C / V / D / Delete
work on all of them. **Ynot Tune** (track menu > Add effect) corrects vocal pitch.

## 6. Samples and the sampler
**P** opens the Sampler. **Load sample...** or right-click a recording > **Send to Sampler**.
Auto-chop puts each hit on its own pad (C1 up: the first pad bank on most controllers); drag
slice lines to adjust. **Keys** mode plays one sample across the keyboard.
**File > Ynot Sound Packs** has royalty-free drum hits, breaks and loops.
**File > Sample Clearance** lists every outside sample and who owns it; export the clearance
sheet before releasing.

## 7. Mix
**X** opens the mixer: faders, pan, mute, solo, meters. The button under each name sets the
track's **output** (master or a group) and **sends** (reverb, delay). **+ Track** adds a Reverb
return, Delay return or Group bus. Effects: a track's name menu > Add effect (EQ, compressor,
reverb, delay, Ynot Tune, or your plugins). The master strip's **FX** button holds mastering
effects.

## 8. AI
- **AI > Mix Assistant**: pick a style, **Listen to my mix**, tick the suggestions you want,
  **Apply selected** (one Undo puts it back). **Master it** brings the song to a loudness target
  (Streaming -14 LUFS, Loud -9, Dynamic -18) with peaks under -1 dB.
- **AI > Detect Key & Chords**; right-click a clip for **Audio to MIDI** and **Detect tempo**.
- **AI > Make an Original Idea from a Reference Song**: new parts in a song's style (its audio is
  never copied).

## 9. Export and share
- **File > Export** (Cmd+E): WAV, AIFF, FLAC, MP3, M4A, Ogg; 16-bit is dithered.
- **File > Send Song as a File**: one `.ynotsong` with everything, for AirDrop, email, messages.
- **Collaborate** (top bar): work on a song live with others, on the same network or anywhere
  (Tailscale or a relay). See COLLABORATION.md.
