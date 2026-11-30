# Ynot AI Studio

AI menu > **AI Studio**. Free, and runs on your own computer.

## Engines

| Engine | Used for |
|--------|----------|
| ACE-Step 1.5 (MIT) | Songs, reconstruction, regenerating sections, adding one instrument, 12-stem extraction |
| Demucs htdemucs_6s (MIT) | Exact 6 stems |

**Set Up AI Engine** downloads both engines once:

- Needs the internet for that one download and about 15 GB of free space.
- The first start downloads the models.
- After that, everything runs offline.
- On Apple silicon it uses MLX.

## Pages

There's a drop-down and tabs at the top. A live display shows whatever is playing.

### Generate

- **Prompt box:** genre, tempo, instruments, drums, vocal delivery, harmonies, production, mood and arrangement.
- **Lyrics box:** supports `[Verse] [Pre-Chorus] [Chorus]/Hook [Bridge] [Outro]` and ad-libs in (brackets). Use **+ Insert section** to add a tag.
- **Modes:**
  - Song
  - Instrumental
  - Vocals only
  - One instrument
  - Reconstruct (a new performance of the source)
  - Remix
  - Regenerate a section (the rest stays untouched)
  - Extend
- **Controls:**
  - Audio reference influence, prompt and style influence, creativity and length (0-100% where it applies).
  - Keep melody, chords, rhythm or vocals.
  - Lock the original tempo and key.
  - Exclude instruments or styles.
- **Keep vocals** splits the vocals off exactly, has new music played around them, then puts them back.

### Stems

- **Exact:** 6 stems that add back up to the mix.
- **Detailed:** up to 12 stems, rebuilt by the AI. These are close to the mix but not identical.
- You can play, mute, solo, regenerate or replace each stem, or drag it to the timeline.
- **Add all to timeline** puts every stem on one start tick.
- **Export 24-bit WAV** saves the stems as files.

### Analyze

Shows tempo, key, chords, melody, rhythm, structure, instrumentation and vocals. **Use as reference in Generate** carries the results over to the Generate page.

## Original Idea window

The **Sounds** drop-down has three choices:

- Ynot synths (as before)
- Your original's real sounds (drum hits and tones cut from your song)
- AI generated (opens AI Studio with the reference)

## Testing

`tools/ai_test/` has a stand-in engine server for `--ai-studio-test`.
