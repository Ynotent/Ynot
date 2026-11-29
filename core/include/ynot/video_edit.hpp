// The music video edit: a timeline in the style of pro video editors.
//   Primary storyline (lane 0): clips back to back, no gaps (ripple edits keep it closed up).
//   Connected clips (lane >= 1): titles and overlays pinned to a time above the storyline.
// Each clip has its own colour correction (colour wheels, curves, exposure, temperature...)
// and camera move; the whole video gets a Look (video_look.hpp) for film emulation.
// Saved as video.json inside the song folder.
#pragma once

#include <array>
#include <optional>
#include <string>
#include <vector>

#include "ynot/json.hpp"
#include "ynot/media.hpp"
#include "ynot/video_look.hpp"

namespace ynot {

struct ColorWheel {
    float hue = 0;         // degrees, 0 = red, 120 = green, 240 = blue
    float amount = 0;      // 0..1 how far toward that hue
    float brightness = 0;  // -1..1
};

struct ColorCorrection {
    float exposure = 0;     // stops, -3..3
    float contrast = 0;     // -1..1
    float saturation = 1;   // 0..2
    float temperature = 0;  // -1 cool .. 1 warm
    float tint = 0;         // -1 green .. 1 magenta
    float highlights = 0;   // -1..1 (pull down / lift the brights)
    float shadows = 0;      // -1..1
    ColorWheel master, shadowsWheel, midtonesWheel, highlightsWheel;
    std::vector<std::pair<float, float>> curve;  // luma curve points (x, y) in 0..1; empty = straight
    bool enabled = true;
    bool isNeutral() const;
};

// Applies a correction to one display-referred RGB colour (0..1).
Rgb applyCorrection(const ColorCorrection& c, Rgb in);
// Precomputed for whole frames (curve LUT).
class ColorCorrector {
public:
    explicit ColorCorrector(const ColorCorrection& c);
    Rgb apply(Rgb in) const;
    void applyToFrame(uint8_t* pixels, int width, int height, int stride, int threads = 0) const;
    bool neutral() const { return neutral_; }

private:
    ColorCorrection c_;
    float curve_[1024];
    bool neutral_;
};

enum class VideoClipKind { Photo, Visualizer, Title, Gradient, Movie };
const char* videoClipKindId(VideoClipKind k);

struct CameraMove {  // start and end framing (zoom 1 = fill the frame; x/y = offset fraction)
    float startZoom = 1.05f, endZoom = 1.15f;
    float startX = 0, startY = 0, endX = 0, endY = 0;
};

struct VideoClip {
    std::string id;
    VideoClipKind kind = VideoClipKind::Photo;
    std::string media;       // photo file name in the song folder's video/ folder
    std::string text, subtext;  // titles
    int style = 0;           // visualizer style (0 bars, 1 wave, 2 circle, 3+ a scene: visual_scenes.hpp) / title style
    int lane = 0;            // 0 = primary storyline, >= 1 connected above
    double start = 0;        // seconds on the timeline (storyline clips: kept contiguous)
    double duration = 2;
    CameraMove move;
    ColorCorrection color;
    std::string transition = "cut";  // into this clip: "cut", "cross", "flash", "zoom", "dip"
    double transitionSec = 0.3;
    float opacity = 1;
    // Movie clips (imported video): where in the movie the clip starts, or, once synced to
    // the song by its sound, the song time at the movie's first frame (lip sync stays locked
    // however the clip is moved or trimmed).
    double sourceIn = 0;
    bool synced = false;
    double syncSongTime = 0;
    // Movie time shown at timeline time `t` (the clip covers t).
    double movieTimeAt(double t, double songStart) const {
        return synced ? songStart + t - syncSongTime : sourceIn + (t - start);
    }
};

// Captions (lyrics on screen), timed to the song word by word.
struct CaptionWord {
    std::string text;
    double start = 0, end = 0;  // seconds on the video timeline
};
struct CaptionLine {
    std::vector<CaptionWord> words;
    double start() const { return words.empty() ? 0 : words.front().start; }
    double end() const { return words.empty() ? 0 : words.back().end; }
    std::string text() const;
};
enum class CaptionAnimation { Karaoke, WordPop, LineFade, Typewriter, Bounce };
const char* captionAnimationName(CaptionAnimation a);
struct CaptionStyle {
    std::string font = "Avenir Next";  // any font installed on the computer
    bool bold = true;
    CaptionAnimation animation = CaptionAnimation::Karaoke;
    float size = 0.065f;               // text height as a fraction of the frame's short side
    uint32_t color = 0xFFFFFFFFu;      // words not yet sung
    uint32_t highlight = 0xFFFFD23Fu;  // the word being sung (and sung words, for karaoke)
    int position = 0;                  // 0 lower third, 1 middle, 2 top
    bool uppercase = false;
    bool box = false;                  // a soft dark pill behind the line
    bool outline = true;               // thin dark outline / shadow for legibility
};

struct VideoEdit {
    std::string lookId = "cinematic";
    int width = 1080, height = 1920;
    int fps = 30;
    double songStart = 0;    // where the video starts in the song (seconds)
    double duration = 30;    // <= kMaxVideoSeconds
    std::string title, artist;
    bool visualizerOverlay = true;  // spectrum along the bottom over everything
    // Cut sync for auto edit: beats per shot (1 = every beat, 4 = every bar in 4/4...);
    // 0 = the look's own pace. Cuts snap to the detected beats.
    int beatsPerCut = 0;
    std::vector<VideoClip> clips;
    std::vector<CaptionLine> captions;
    CaptionStyle captionStyle;
    bool showCaptions = true;
    // Visualizer scenes (Visualizer Studio): how they sync to the music (VisualSync) and their
    // colours (0xRRGGBB; all 0 = from the song's key).
    int visualSync = 0;
    std::array<uint32_t, 3> visualColours{};

    std::vector<const VideoClip*> storyline() const;  // lane 0, in time order
    double storylineEnd() const;
    const VideoClip* storylineClipAt(double t) const;
    VideoClip* find(const std::string& id);
};

Json videoEditToJson(const VideoEdit& e);
VideoEdit videoEditFromJson(const Json& j);

// ---- Editing (all keep the storyline closed up, like a magnetic timeline)
void closeUpStoryline(VideoEdit& e);  // re-packs lane 0 back to back from 0, in order
// Splits the storyline clip under `t` (blade). Returns the new right-hand clip's id.
std::optional<std::string> bladeAt(VideoEdit& e, double t);
bool rippleDelete(VideoEdit& e, const std::string& clipId);  // storyline closes the gap
bool setClipDuration(VideoEdit& e, const std::string& clipId, double seconds);  // ripple trim
bool moveStorylineClip(VideoEdit& e, const std::string& clipId, int newIndex);
std::string appendClip(VideoEdit& e, VideoClip c);               // end of the storyline (E)
std::string insertClip(VideoEdit& e, VideoClip c, double atTime);  // at the playhead, splitting (W)
std::string connectClip(VideoEdit& e, VideoClip c, double atTime); // above the storyline (Q)

// ---- Captions
// Lyrics text -> lines of words (blank lines and [Chorus]-style section labels skipped). Untimed.
std::vector<CaptionLine> captionsFromLyrics(const std::string& lyrics);
// Times a line's words between start and end, longer words getting more time.
void spreadWords(CaptionLine& line, double start, double end);
// Tap sync, line by line: taps[i] = when line i starts. Each line runs to the next tap (or
// `maxLineSeconds`), and its words are spread across it. Extra lines keep their old times.
void applyLineTaps(std::vector<CaptionLine>& lines, const std::vector<double>& taps, double maxLineSeconds = 6);
// Tap sync, word by word: taps go through the words in order across all lines.
void applyWordTaps(std::vector<CaptionLine>& lines, const std::vector<double>& taps);
// A starting point without tapping: one line per bar (or two for long lines) from `start`.
void spreadLinesOverBars(std::vector<CaptionLine>& lines, double start, double barSeconds, double end);
// Moves a line (and its words) by dt seconds.
void nudgeLine(CaptionLine& line, double dt);
// What's on screen at t: the line index (or -1), and within it the word index (or -1).
std::pair<int, int> activeCaption(const std::vector<CaptionLine>& lines, double t);

// Finds where `clip` (e.g. a phone video's sound of someone singing along) lines up with
// `song`: the song time, in seconds, at the clip's first sample. Uses the loudness envelope
// (robust to the phone mic, room echo and level), searching +-maxOffset around `guess`.
// confidence (0..1) says how clearly one alignment won.
struct AudioSyncResult {
    double songTime = 0;
    double confidence = 0;
};
AudioSyncResult findAudioSync(const AudioBuffer& clip, const AudioBuffer& song, double maxSeconds = 600);

// Builds a first cut to the music: shots change on the bar (how often depends on the look),
// photos cycle with alternating camera moves, a title opens the video. With no photos the
// storyline is visualizer and gradient generators.
VideoEdit autoEdit(const std::vector<std::string>& photos, const VisualAnalysis& a, double barSeconds,
                   const VideoLook& look, VideoEdit base);

}  // namespace ynot
