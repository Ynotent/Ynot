# Ynot Video: the music video maker

Free, on your computer, nothing uploaded. **File > Make a Music Video** (or **AI > Music Video Maker**).

## What it makes
Videos up to **3 minutes** from your song, your photos, and Ynot's visualizers and titles, cut to the
beat and finished with a cinematic **Look** (colour grade, film grain, halation, bloom, lens
vignette and fringing, handheld camera drift, zoom punches and flashes on the beat).

It does not generate people or scenes (that needs very large AI models and paid cloud services);
it makes polished visualizer, lyric-style and photo-montage videos from what you give it.

## Your own video (import) and lip sync
**Import Media...** takes photos and video files: MP4, MOV, M4V and the other formats your computer
can play (Mac: H.264, HEVC, ProRes, MPEG-4 and more; Windows: the codecs Windows has, HEVC with
"HEVC Video Extensions"). Phone videos shot sideways are turned the right way up.

**Lip sync:** film yourself performing to the song, import it, add it to the timeline, then click
**Sync to Song** in the inspector. Ynot listens to the video's own sound, finds where it is in your
song and locks it there to the frame, and it stays locked when you move or trim the clip. Cut
between several takes and they all stay in sync.

## Caption Sync Creator (lyrics on screen)
Click the **Captions** tab (beside Inspector):
1. Paste your lyrics and click **Make Captions from Lyrics** (section labels like [Chorus] are
   skipped). They start roughly timed, one line per bar.
2. **Tap Sync: Lines** plays the video: tap **T** (or Return) as each line starts. Or
   **Tap Sync: Words** and tap every word for exact karaoke timing. Esc stops.
3. Fine-tune: click a line to jump to it, then **-50 ms / +50 ms** or **Start at playhead**.

Styles: any font on your computer (Avenir Next, Futura, Helvetica Neue, Didot, Impact...), bold,
UPPERCASE, outline and shadow, a box behind; animations: Karaoke (words light up as they're
sung), Word pop, Line fade, Typewriter, Bounce; colour pairs; lower third, middle or top.
Captions sit on top of the look, so the text stays sharp. Automatic word timing from the vocal
isn't included (it needs speech recognition that doesn't work reliably on singing over music).

## Sizes and formats
| Format | Size |
|---|---|
| Vertical 9:16 (TikTok, Reels, Shorts) | 1080x1920, 4K 2160x3840, 5K 2880x5120, 6K 3456x6144 |
| Square 1:1 / Portrait 4:5 | 1080x1080 / 1080x1350 |
| Wide 16:9 (YouTube) | 1920x1080, 4K 3840x2160, 5K 5120x2880, 6K 6144x3456 |

24, 30 or 60 fps. Codecs on a Mac: **H.264** (plays everywhere, up to 4K), **HEVC/H.265** (smaller
files, 5K and 6K), **Apple ProRes 422 / 4444** (.mov, for further editing). Windows: H.264 and HEVC
(HEVC needs "HEVC Video Extensions"). Audio: AAC 256 kbps, locked to the picture frame-accurately.

5K and 6K take much longer to render: a 3-minute 6K video can take half an hour or more on a laptop.

## Looks (by genre)
Cinematic, Night Drive (hip-hop/trap/drill), Velvet (R&B/soul), Bright Pop, Grit (rock/punk/metal),
Faded Film (lo-fi/indie), Neon Rave (EDM), Golden Hour (country/folk), Vivid Heat
(Afrobeats/Latin/dancehall), Monochrome (jazz/blues/classical/gospel), Tape (retro/synthwave/phonk).

## Editing (like a pro video editor)
- **Browser** (left): your photos and the generators (Visualizer bars/wave/ring, Gradient, Title,
  Visualizer overlay). **Import Photos...** copies them into the song folder (private to your account).
- **Viewer** (middle): live preview with the look; Space plays it with the song.
- **Inspector** (right): duration, transition (cut, cross dissolve, flash, zoom, dip to black),
  camera move (zoom start/end, pan), title text, and **Color**: Global/Shadows/Midtones/Highlights
  colour wheels with brightness, exposure, contrast, saturation, temperature, tint, highlights,
  shadows, and a luma **curve**. Copy/Paste a grade between clips.
- **Timeline** (bottom): connected clips above the primary storyline, the song's waveform below,
  beat ticks on the ruler. The storyline stays closed up (ripple edits).

**Auto Edit to the Beat** makes a first cut; **Cuts** sets the pace (every beat, 2 beats, bar,
2 bars, 4 bars) and cuts snap to the beats found in the song.

| Keys | Does |
|---|---|
| Space / L / K / J | Play-pause / play / stop / back 2 s |
| Left / Right (Shift: 10 frames) | Step a frame |
| Up / Down | Previous / next edit |
| Home / End | Start / end |
| A / B | Select tool / Blade tool |
| Cmd+B | Blade at the playhead |
| E / W / Q | Append / Insert / Connect the Browser's selection |
| Delete | Ripple delete |
| Cmd+Z / Shift+Cmd+Z | Undo / redo |
| Cmd+= / Cmd+- / Shift+Z | Zoom in / out / fit |
| Cmd+E | Share (export) |
