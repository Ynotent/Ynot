# Ynot keyboard shortcuts

Ynot uses the key commands of the big studio apps (the same keys as Logic Pro), so if you
already know those, you know Ynot. On Windows and Linux use **Ctrl** where this says **Cmd**
and **Alt** where it says **Option**; region mute is **Ctrl+Shift+M** there. In the app:
Help > Keyboard Shortcuts.

## Transport
The control bar along the top: To Start, Rewind (,), Forward (.), Stop (again: back to the
start), Play (Space), Record (R); the clock (drag or double-click its BPM); Loop, Click,
Count-in, Punch, Monitor, Low Latency; master volume and CPU load on wider windows.

| Keys | Does |
|---|---|
| R | Record (with no track armed, the selected track is armed and records) |
| Return | Back to the start |
| C (or L) | Loop on/off; also the Loop button (right-click it for loop lengths) |
| Drag in the ruler's top strip | Highlight what to loop (turns the loop on); drag inside it to move it, drag its edges to resize, click it to turn the loop on/off |
| Space | Play / stop |
| Return | Go to the start |
| R | Record (again to stop) |
| C (or L) | Cycle (loop) on / off |
| U | Set the cycle to the selected regions |
| K | Metronome click |
| , and . | Back / forward one bar |

## Song
| Keys | Does |
|---|---|
| Cmd+N | New Song: choose Empty Project, Basic, Beat Making, Songwriter, Band Recording or Voice/Podcast, and add any number of audio and software instrument tracks |
| Option+Cmd+N | New Tracks: several audio or instrument tracks at once, with the instrument you pick, below the selected track |
| Cmd+O | Open (a song folder or a .ynotsong file) |
| Cmd+S | Save |
| Shift+Cmd+S | Save As: choose Package (one item in Finder, with its recordings inside) or Folder (a song folder holding the song and its own Bounces folder, where its bounces go) |
| Cmd+B or Cmd+E | Bounce / export |
| Cmd+I | Import audio |
| Option+Cmd+A | New audio track |
| Option+Cmd+S | New instrument track |

## Tracks
| Keys | Does |
|---|---|
| Up / Down | Select the track above / below |
| M | Mute the selected track |
| S | Solo the selected track |
| Click a track name | Select that track (and open its menu) |
| Cmd-click a track name | Add or remove a track from the track selection |
| Shift-click a track name | Select every track between the last one and this one |
| Shift+Up / Shift+Down | Add the track above / below to the track selection |
| Drag track names up / down | Move the selected tracks together (a blue line shows where they land) |
| Option+Cmd+Up / Down | Move the selected tracks up / down one row |
| Ctrl+Cmd+B (Ctrl+Alt+B on Windows) | Bounce in Place: render the selected regions, or the selected tracks, with their instrument and effects onto a new audio track below; the originals are muted, not deleted |

## Regions
| Keys | Does |
|---|---|
| Left / Right | Select the previous / next region on the selected track |
| Cmd+Z / Shift+Cmd+Z | Undo / redo |
| Cmd+A | Select all |
| Cmd+C / Cmd+X / Cmd+V | Copy / cut / paste at the playhead |
| Cmd+R (or Cmd+D) | Repeat: a copy right after the selection |
| Cmd+T | Split at the playhead |
| Cmd+J | Join the selected regions (MIDI merges; audio is mixed into one new region) |
| Ctrl+M | Mute / unmute the selected regions |
| Option+Left / Right | Nudge by the grid |
| Option+Up / Down | Move the selected regions to the track above / below |
| Drag selected regions | Move them together in any direction: left/right in time, up/down across tracks (audio stays on audio tracks, MIDI on instrument tracks) |
| Q | Quantize the selected MIDI regions to 1/16 |
| Delete / Backspace | Delete |
| Esc | Back to the Pointer tool, then clear the selection |
| Shift-click or Cmd-click | Add a region to the selection |
| Drag on empty space | Select with a box |

Edit menu also has: Fades..., Reverse Audio, Normalize Audio (sets region gain so the peak is 0 dBFS).

## Select (like Logic)
| Keys | Selects |
|---|---|
| Shift+F | All regions following (from the selected region, or the playhead) |
| Shift+I | Regions inside the cycle |
| Shift+E | Equal regions (same recording/notes and length); in the Piano Roll, notes of the same pitch |
| Shift+M | Muted regions |
| Shift+T | Invert the selection |
| Shift+V (Piano Roll) | Notes at or above the selection's velocity |

Edit > Select also has "All on the Same Track(s)".

## Audio File Editor (E, or double-click an audio region; it docks at the bottom like the Piano Roll, E again closes it)
Sample-accurate editing of part of a region: drag to select (Shift-click extends; Cmd+wheel or
+/- zooms down to single samples), then **Silence**, **Gain...**, **Fade In**, **Fade Out**
(equal-power), **Normalize** (-0.1 dBFS), **Reverse**, **Invert** (polarity). Edges are crossfaded so
edits never click. Space plays the selection; Cmd+Z undoes. The original recording is kept, so
other regions using it are untouched.

## Event List (D)
Every note, controller (CC) and pitch bend of the selected MIDI region with position
(bar beat division tick), pitch or number, velocity or value, and length. Double-click a value to
type a new one; Delete removes the selected events; + CC / + Bend add one at the playhead; the
Notes / Control / Bend buttons filter.

## Project Audio (F)
Every recording in the song: length, format, size, and which tracks use it. Preview it, select
the regions using it, or **Delete Unused** to free space (can't be undone).

## Tools (T)
| Keys | Tool | Click does |
|---|---|---|
| 1 | Pointer | Select, move, trim |
| 2 | Pencil | Empty instrument lane: a new 1-bar MIDI region |
| 3 | Eraser | Delete the region (the whole selection if it's selected) |
| 4 | Scissors | Split where you click (Option: cut the rest into equal parts) |
| 5 | Glue | Join with the selected regions |
| 6 | Mute | Mute / unmute the region |
| 7 | Fade | Drag in from an audio region's left or right half to set its fade |

## Views
| Keys | Does |
|---|---|
| Z | Zoom to the selection (or the whole song) |
| Cmd+Left / Right, Cmd+- / Cmd+= | Zoom out / in |
| A | Automation lanes |
| X | Mixer |
| E | Editor for the selected region: Piano Roll (MIDI) or Audio File Editor (audio) |
| P | Piano Roll |
| D | Event List: every note, controller and pitch bend of the selected MIDI region, editable |
| F | Project Audio: every recording in the song, where it's used, preview, delete unused |
| B | Step sequencer (drums) |
| Shift+P | Sampler |
| I | Inspector |
| Cmd+K | Musical typing (on-screen keyboard) |

## Piano Roll
| Keys | Does |
|---|---|
| Up / Down | Move notes a semitone (Shift: an octave) |
| Left / Right | Move notes by the grid |
| Q | Quantize the selected notes |
| Cmd+A / C / X / V / D | Select all / copy / cut / paste / duplicate notes |
| Option-drag | Copy notes |
| Cmd+wheel | Zoom |

## Automation (A)
| Action | Does |
|---|---|
| Click a lane | Add a point (snaps to the grid) |
| Drag a point | Move it (hold Shift to place it off the grid) |
| Option-click a point | Delete it |
| Right-click a lane | Choose Volume, Pan or a plugin setting; delete all points |

## Mixer channel strips (like a console)
Top to bottom: **Audio FX** insert slots, **Sends** (each shows its bus and a level knob: drag it,
double-click for -12 dB; click the name to change the bus, switch pre/post fader or remove it;
the "+ send" slot adds one to any bus or a new reverb/delay return or empty bus), the **Output**
(Stereo Out, a bus, or a new group bus), pan, fader with meter, mute and solo.

## Time stretch modes (right-click an audio region > Time stretch)
| Mode | For |
|---|---|
| Monophonic | Vocals, bass, solo instruments (one note at a time) |
| Polyphonic | Chords, pads, keys, full mixes |
| Slicing | Drums and percussion: cut at each hit, hits stay sharp |
| Rhythmic | Rhythm guitar, keys and other loops: like Slicing, gaps filled by looping |
| Varispeed | Speed and pitch together, like tape |

## Factory plugins (built in, no installs)
Effects: Ynot EQ, Compressor, Limiter, Reverb, Delay, Tune (pitch correction), Lowpass, Gain,
**Chorus, Flanger, Phaser, Tremolo/Auto-pan, Drive (tape/tube/fuzz), Bitcrusher, Gate, De-Esser,
Stereo Width (mono bass), Auto Filter (LFO or touch-wah), Pitch Shifter, Tape Echo, Transient
Shaper, Room, Tilt EQ, Utility (gain, pan, mono, swap, polarity)**.
Every category in the plugin menu (EQ, Dynamics, Reverb, Delay, Pitch, Filter, Modulation,
Distortion, Imaging, Utility; Synthesizer, Keyboards, Bass, Drums, Sampler) has Ynot's own
plugins first, with your installed plugins of the same kind below them.
Instruments: Ynot Synth, Drums (Analog and '80s Machine kits), Sampler, **Keys (electric piano), Organ (drawbars), Bass (mono,
glide), Pad (string ensemble), Pluck (plucked string), Piano (acoustic-style), Mallets (marimba, vibraphone, bells, kalimba),
Brass (section stabs and swells), Lead (mono lead with glide)**.

## Aux (send) presets
From a mixer send slot or a track's Sends menu: Reverb Aux, Delay Aux, **Parallel Compression
Aux** (hard, fast compression blended under the dry track: punch and density, transients kept),
**Parallel Saturation Aux**, or an Empty Aux.

## Tempo and Snap
- Tempo: drag the tempo button, or the BPM in the clock display, up or down (whole BPM; hold
  Shift for tenths). Double-click either to type a tempo. A single click opens tempo changes.
- Snap menu: Smart (follows the zoom and the time signature's beat), Bar, Beat, 1/8, 1/16,
  1/32, every straight / dotted / triplet value, and Off. Bar and Beat follow the time
  signature. The Time Signature submenu has simple, compound (6/8, 9/8, 12/8) and odd meters,
  plus Other... for any signature.

## Quick Help, tempo, snap
- **?** (toolbar, or the ? key): Quick Help. Point at anything and a panel explains it.
- **Tempo**: drag the tempo display up or down to change it (Shift: 0.1 BPM steps); click it for
  exact values and tempo changes.
- **Snap** (toolbar): Smart (follows the zoom), Bar, Beat, 1/8, 1/16, 1/32, triplets, or Off; hold
  Shift while dragging to place anything off the grid. Also **Waveform colour** (track colour,
  white, black, contrasting). Track colours: click a track's name > Colour.

## Track buttons
R arm, M mute, S solo, **L Low Latency** (while playing/recording this track, its effects that add
delay are skipped; exports still use everything), Freeze.

## Mixer insert slots
| Action | Does |
|---|---|
| Click a slot | Open the plugin's window |
| Option-click a slot | Bypass it |
| Right-click (or the arrow) | Bypass, replace, move up/down, remove |
| Click the empty slot | Plugin selector: built-ins and installed plugins by category, by maker (Audio Units, VST3), and Recent |

## Musical typing (Keys showing)
| Keys | Does |
|---|---|
| A W S E D F T G Y H U J K | C to C, one octave from middle C (white and black keys) |

## Timeline and regions (mouse)
| Action | Does |
|---|---|
| Click the ruler | Move the playhead |
| Option-drag the ruler | Draw the cycle |
| Shift-drag the ruler | Draw the punch-in range |
| Drag a region | Move it |
| Drag a region's edge | Trim it |
| Option-drag an audio region's right edge | Time-stretch it |
| Double-click a MIDI region | Open it in the Piano Roll (drum patterns: step sequencer) |
| Double-click an empty instrument lane | New MIDI region |
| Right-click (long-press on touch) | Menu: takes, stretch, AI tools, send to sampler... |
| Right-click a mixer fader or knob | MIDI Learn (control it from a hardware knob) |

## Inspector (left of the tracks)
The selected track's channel strip, with the strip it feeds next to it, like a pro DAW:
Input (audio tracks: the interface input; auxes: what feeds them), Audio FX slots (click or
double-click a plugin to open its window; adding one opens it straight away), Sends (drag the
knob for the level; click the name to show that aux in the second strip and for options),
Output, pan, fader and meter. The second strip shows the clicked send's aux, else the track's
group bus, else Stereo Out.

## Plugin windows
Ynot's own effects and instruments open a window of knobs. Drag up/down (Shift for fine),
double-click a knob for its default. Bypass, Reset, and Expand (bigger knobs); the window can
also be resized. Every move can be undone.
Click or double-click any effect or instrument slot (Mixer, Inspector, the track's own strip) to
open its interface: Ynot's knobs, or the plugin's own window for installed plugins (or a
generic one if it has none). Each copy of a plugin gets its own window, and bypassed plugins
open too.

## Tools button (toolbar)
Every editing tool (Pointer, Pencil, Eraser, Scissors, Glue, Mute, Fade) plus the region
functions in one dropdown: split, join, repeat, mute, quantize, nudge, move between tracks,
Reverse, Change Tempo..., Normalize, Fades, Audio Editor, Bounce in Place, and Select.

## Audio regions (right-click)
- Reverse: plays the region backwards.
- Change Tempo...: Ynot detects the tempo the audio was recorded at; type the tempo you want.
  Keep the pitch (Monophonic, Polyphonic, Slicing or Rhythmic) or change speed and pitch
  together (Varispeed).

## Mood light
The **Mood** button (toolbar) turns on colour and light that move with your music; the arrow
next to it (or View > Mood Light) chooses:
- Visual: Glow (soft wash) or a 3D scene with neon glow (Aurora Particles, Silk Ribbons, Neon
  Tunnel, Hyperspace, Halo, Neon Horizon) following the live music: spectrum, bass and beats.
- Motion: **Follow the beat** (a flash on every beat, strongest on the downbeat, colours change
  each bar, brighter when the music is louder) or **Steady** (slow drifting colours).
- Colours: Chill, Warm, Club, Sunset, Ocean, Forest, Neon, Ultraviolet (blacklight).
- Show: **Behind the tracks** (the light glows through the track lanes) or **Full screen** on
  its own (Space plays/stops, Esc or double-click comes back).

## Visualizer Studio (File > Export Visualizer Video, AI menu, or the Mood menu)
Pick a template (Aurora Night, Ultraviolet, Silk Dream, Trap Tunnel, Hyperdrive, Pop Halo, Neon
Horizon, Club Strobe, Sunset Drive), the sync (Beat, Bass, Energy, Bars), the scene, the format
(16:9, 9:16, 1:1, 4K) and the length; Play preview hears the song with it; Export Video makes an
MP4 (or HEVC / ProRes). The visuals are made on your computer by Ynot's own code: no watermark,
no stock footage, so the video is yours to use commercially (your music's rights still apply).

## Plugin Manager (Plugins > Plugin Manager)
Every plugin on this computer from every developer, by name, developer, format and kind (search
at the top). Ynot loads VST3 plugins (Mac, Windows, Linux) and Audio Units (Mac): the formats
almost every developer makes. Each plugin runs in its own protected process.
- **Install Plugin...** (or drag onto the window): a `.vst3` (or `.component` on a Mac) is copied
  into your plugin folder (on a Mac its download quarantine is cleared so it loads) and scanned.
  A developer's installer (`.pkg`, `.dmg`, `.exe`, `.msi`) is opened; Ynot scans when it's done.
- **Add Folder...**: for developers that install into their own folder.
- **Retry Failed**: plugins that crashed or hung during a scan are tried again.
- **Rescan All**: after updating plugins.
Not possible: AAX plugins (Avid licenses them only to Pro Tools) and CLAP-only plugins; most
developers also ship VST3/AU versions of those.

## Routing (every track and aux)
- Each track shows where it goes and its sends on its name line ("-> Group . Reverb -12");
  click that for the Sends / Output menu. Click a track to select it; the track menu opens from
  its name or a right-click; double-click a track to rename it.
- Auxes have sends and an output too, so buses can feed other buses (no loops: those choices
  aren't offered).
- Output can also be an interface output pair (Interface outputs: Out 3-4, 5-6...), straight to
  your audio interface, bypassing the master. Every input of the interface can be used (mono or
  stereo pairs, up to 256).

## Playing and recording
- Count-in: Off, 1, 2, 3 or 4 bars (the Count-in button or Transport menu).
- The selected instrument track plays from your MIDI keyboard without arming it.
- R with nothing armed arms the selected track for that take and disarms it afterwards.
- View > Follow Playhead: Scroll with the music (default), Page by page, or Off.

## Drag and drop
- Drop audio files (WAV, AIFF, MP3, M4A, FLAC...) on the tracks: onto an audio track, or new tracks.
- Drop MIDI files (.mid): each part becomes a region where you drop it, on new instrument tracks
  (or onto the instrument track you drop a single part on).
- Drag a region out of Ynot's window to Finder, the desktop or another app: audio regions become
  24-bit WAV files, MIDI regions .mid files.

## Step sequencer (B): channel-rack tools
- Click a step on/off, drag to paint, Shift-click accent, Option-click soft, wheel for velocity.
- Right-click a step: velocity, **Repeat (roll)** 1x-4x, **Nudge** (earlier / on the grid / later).
- Right-click a sound's name: **Fill every** step / 2 / 4 / 4 off-beat / 8, **Shift** left/right,
  **Mute this row**, Clear.
- The **velocity graph** under the grid shows the selected sound's hits: drag to shape them.
- **Humanize**: small random velocity and timing changes (Cmd+Z undoes).
- Swing 50-75%, grid 1/8 to 1/32 and triplets, 1-8 bars; timing is sample-accurate.

## Sampler keymap (Multi mode) and slicing on the fly
- Sampler mode **Multi: samples on key ranges**: drop audio files or drag audio regions onto the
  Sampler; each becomes a zone on the next free octave, pitched from its root key (the first
  one spans the whole keyboard). Set each zone's lowest key, highest key and root; overlapping
  zones layer. Plays from your MIDI keyboard like any instrument.
- **S** slices on the fly: in the Sampler (Chop), press Play sample and tap S to drop a chop
  there; while the song plays, S cuts the selected region (or the selected track's region under
  the playhead) at the playhead; stopped, S solos the track.

## Time stretch modes
Monophonic, Polyphonic, Slicing, Rhythmic (pitch kept), Speed (FX: speed and pitch together, like
tape) and Granular (FX: a stuttery tape-chop texture).

## Track height and scrolling
- Drag a track's bottom edge (on its name panel) up or down to make it smaller or bigger, so its
  waveform is bigger; Option/Alt-drag sizes every track.
- The arrows at the right of the tracks scroll up and down (hold to keep going); the mouse wheel
  and trackpad still work.

## Plugin channels
Every effect (on tracks, auxes and the Stereo Out) can run in **Stereo**, **Mono** (mono in and
out) or **Mono -> Stereo** (mono in, stereo out, e.g. a stereo reverb on a mono vocal): click the
slot's arrow (or the track menu's effect) > Channels. The slot shows (mono) or (m->s).

## Recording modes
- Punch: the Punch button (or Shift-drag in the ruler for the range); only the range is recorded,
  with a pre-roll. The red band in the ruler shows the range while Punch is on.
- Punch on the fly: press R (or Record) while the song plays and recording starts right there,
  with no count-in and no jump back; press R again to drop out and the song keeps playing. Do it
  as many times as you like in one pass; each drop-in is its own take. With the loop on, a drop-in
  ends at the loop end.
- MIDI onto existing notes (Punch menu): **New region** (default, layered on top), **Merge**
  (overdub into the region that's there) or **Replace** (old notes in the take's span go).
  Inside a punch range the old notes are always replaced; with the loop on, every pass merges.
- Audio: a new take covers what was under it; with the loop on, each pass is a take.

## Input Pre (mic preamp on each input)
Open it from a channel's **Input** slot (Mixer/Inspector) > **Input Pre (mic preamp)...**, or Audio I/O > **Input Pre...**.
| Control | Does |
|---|---|
| Gain | 0 to +60 dB on that input |
| -20 dB pad | for loud sources (kick, guitar amp, screaming vocals) |
| Ø Polarity | flips the input's polarity (fixes a thin sound when two mics are on one source) |
| Low cut | 40-200 Hz, removes rumble, handling noise and plosive thumps |
| Sheen | up to +6 dB of open, airy top end |
| Drive | clean to warm, then thick saturation (rounded, never a hard clip) |
| Presets | Vocal, Rap vocal, Acoustic guitar, Guitar amp, Kick / bass amp, Drum overheads, Loud source, Voice / podcast, Warm and thick |
| Meter | green/yellow is good; the top light turns red on a clip (click to clear) |
The preamp is on the input itself, so what you hear while monitoring is what's recorded. Settings belong to this computer's inputs, not the song, and are kept between sessions.

## Loop Browser (O)
| Keys / action | Does |
|---|---|
| O | Open / close the Loop Browser (also Track > Loop Browser) |
| Click a loop | Preview it, in the song's tempo ("Preview in song tempo") |
| Double-click, or Add to song | Put it at the playhead on a new track |
| Drag a loop onto a track | Drops it there |
| Follow song tempo | Loops you add are stretched to the song's tempo (4 bars stay 4 bars) |
| Kind / Key / Tempo drop-downs | Filter by kind (Drums, Bass, Keys...), key, and tempo range (or near the song's tempo); the search box matches name, kind, key and tempo |
| Add folder... / Rescan | Your own loop folders; Music/Ynot/Loops is always included |
Tempo and key come from the loop's name ("Dusty Keys 92bpm Am.wav"), or the tempo from its length. Ynot's 40 factory loops (green dot: breaks, melodic loops and full ideas, 70-174 BPM) are royalty-free.

## Playing: Octave, Transpose, wheels, Controller view
Next to the on-screen keys (Cmd+K):
| Control | Does |
|---|---|
| Oct - / Oct + (or Z / X while musical typing) | What you play (MIDI keyboard, on-screen keys, typing) an octave down / up |
| Tr - / + | Transpose what you play by semitones |
| Pitch / Mod wheels | Bend (springs back to the middle) and mod wheel; they also move with your controller's wheels |
| Controller | Switch the piano keys to the Controller view: 25 keys, 12 pads, 8 knobs and both wheels light up and move as you play your MIDI keyboard (keys follow its octave). Click keys or pads to play |
Recorded notes are what you heard (transposed). Your MIDI keyboard needs no driver: plug it in (USB) and play.

## Transpose (playback)
- Right-click an instrument track > **Transpose track**: everything it plays, up or down (octaves, fifths, steps).
- Right-click a MIDI region > **Transpose region**: that region only. The notes themselves don't change (the Piano Roll still shows them as written); drum patterns aren't transposed.

## Ynot Drums kits
Ynot Drums has two kits (Kit menu in its window, or pick **Ynot '80s Drum Machine** from the instrument menu):
**Ynot Analog** (deep, boomy) and **'80s Machine** (punchy, bright, gated snare, deep sweeping toms, a little early-digital grit), with Tune for the whole kit. Both are synthesized by Ynot (no samples), royalty-free.

## Zoom sliders and the arrangement's right-click menu
- **Width** and **Height** sliders (top right of the tracks): drag Width to zoom time in/out, Height to size every track (bigger waveforms). Double-click Width for the normal zoom. They follow Cmd+scroll, pinch and Z.
- **Right-click empty space** in the tracks: Move playhead here, Paste here, Create MIDI region here (instrument tracks), Import audio file here (audio tracks), Loop Browser, New track, Loop this bar, Select (all, following, inside loop, muted), Snap, Tools, and **View**.
- **View** (also in the View menu as "Arrangement view"): Arrangement look (Compact, Standard, Large, Detail), Track height for all tracks, Zoom (in, out, fit the song, to selection), Automation, Follow playhead, Waveform colour, and showing the Inspector, Mixer, Step sequencer, Piano Roll, Keyboard, Controller view and Mood light.

## Copy by dragging (Option)
Drag a region (or several selected regions) and hold **Option (Alt)**: a green "+ Copy" outline shows where the copy goes. Let go of the mouse while still holding Option and it's a copy (the original stays; the copies are selected). Let go of Option first and it's a move. It works across tracks of the same kind, and the same way for notes in the Piano Roll.

## Marker track and arrangement sections
The marker track sits at the top of the ruler (View > Marker track; it appears by itself once there are markers).
| Keys / action | Does |
|---|---|
| Option+' | Add a marker at the playhead |
| Option+. / Option+, | Go to the next / previous marker |
| Right-click empty space > Add marker here / Add section here | Markers, or sections: Intro, Verse, Pre-Chorus, Chorus, Hook, Bridge, Breakdown, Build-up, Drop, Solo, Outro |
| Right-click the marker track > Add sections for the whole song | Sections every 8 bars from the song's regions |
| Click a marker or section | Go there |
| Double-click | Rename (double-click empty marker track: new marker) |
| Drag a section | Move it with all its music (every track's regions, automation, markers); the gap closes |
| Option-drag a section (Option held when you let go) | Copy it there; what's after moves later |
| Right-click a section | Duplicate, Copy to the end, Move earlier / later, Loop it, Select its regions, Length, Delete section and its music, Remove the marker only |
Regions crossing a section edge are split there, so a section always carries exactly its own bars.

## Audio to MIDI
Right-click an audio region (or the AI menu):
- **Audio to MIDI (melody, bass or voice)**: one note at a time, onto a new Ynot Synth track.
- **Audio to MIDI: chords**: polyphonic (piano, guitar, pads, up to 6 notes at once, C2-C7), onto a new Ynot Keys track under the original.
Both run on this device; the original audio is untouched.

## Score (N)
Select a MIDI region and press **N** (or the **Score** button in the Piano Roll): the region in standard notation on a grand staff (treble from middle C up, bass below), with chords, rests, dotted values, ties across bar lines, ledger lines, and sharps or flats chosen from the region's key. The playhead follows and playing notes light up; click a note to hear it, click in a bar to move the playhead there; scroll for more lines. N again (or Score) goes back to the Piano Roll.

## Master Suite (AI menu > Master Suite, or the Mixer's Stereo Out menu)
Goes on the Stereo Out and opens a full window. Everything is heard live while the song plays.
- **Spectrum:** before (blue) and after (glowing line), live. Drag the EQ's numbered handles on it (scroll a handle for width, double-click to flatten).
- **Modules:** EQ (5 bands), Dynamics (3-band compression with adjustable splits), Imager (width per band), Exciter (harmonics, run at double rate so they stay clean, plus warmth), Maximizer (true-peak look-ahead limiter: Push, Ceiling, Release, Output). Turn each on or off; < > change the order (the Maximizer is always last).
- **Meters:** In / Out peak, loudness (LUFS), gain reduction per band and for the Maximizer, stereo picture and correlation.
- **Presets:** Clean Master, Hip-Hop: Punchy, Trap: Heavy 808, R&B: Smooth, Pop: Bright, Rock: Energy, EDM: Loud and Wide, Lo-fi: Warm and Dusty, Acoustic: Natural, Streaming (-14 LUFS), Loud Club, Vocal Forward.
- **Compare (same loudness):** hear the song without the suite at the same loudness, for an honest before/after. **Suite on/off** bypasses it. Space plays and stops.
Settings are saved with the song and undoable.

## Page arrows and the audio editor

- Step Sequencer, Piano Roll and Mixer: arrows at the panel edges move to the next/previous page (bars, notes or channels), so long loops are always reachable.
- Double-click an audio region: its wave opens at the bottom (where the Piano Roll docks).
  - ◀▶ / ▶◀ stretch the wave wider or narrower; ▲▼ / ▼▲ make it bigger or smaller (also Up/Down keys, Alt+wheel).
  - Side arrows (or Left/Right keys) page through the wave.
  - Edit tabs: Silence, Gain, Fade In, Fade Out, Normalize, Reverse, Invert (Cmd+Z undoes).

## Arrow keys: nudge and playhead

- Click a region, then **Left / Right**: it moves one step per press.
- **Nudge** drop-down (toolbar): Snap value, Bar, Beat, 1/8, 1/16, 1/32, 1/64, Tick, 10 ms, 1 ms, Sample (sample-exact). It also switches the arrows back to "select the next region" if you prefer that.
- Click the ruler (or empty space): **Left / Right** move the playhead by the snap value, **Shift+Left / Right** by a bar. The playhead glows while the arrows control it.
- AI Studio > Stems: **Loop bars** (bars 1 to 32 by default, any range within 1-32) repeats those bars of a stem in time to the end of the song; **Restore** undoes it.
- AI Studio: finished tracks are in **My AI Tracks** (and the Music > Ynot AI Tracks folder).

## Region loop (drag to repeat)

- Hover over the **top of a region's right edge**: the cursor turns into a loop arrow. Drag right and the region repeats as far as you drag (snaps to the grid). The repeats show lighter, with a dot where each one starts.
- Drag the end of the repeats to make the loop longer or shorter; drag it back to the region's end to turn the loop off.
- Repeats are played, not copies: edit the region and every repeat follows. The lower part of the right edge still trims.
