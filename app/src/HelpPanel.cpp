#include "HelpPanel.h"

#include "ynot/ynot.hpp"

namespace ynotapp {

namespace {

// A simple formatted page: "# " lines are headings, "- " lines bullets, "| a | b" two columns.
class Page : public juce::Component {
public:
    Page(const Theme& theme, juce::String text) : theme_(theme), text_(std::move(text)) {}
    int layoutHeight(int width) {
        width_ = width;
        int y = 0;
        for (const auto& line : lines()) y += heightOf(line, width) + 4;
        return y + 12;
    }
    void paint(juce::Graphics& g) override {
        int y = 0;
        for (const auto& line : lines()) {
            const int h = heightOf(line, getWidth());
            draw(g, line, juce::Rectangle<int>(0, y, getWidth(), h));
            y += h + 4;
        }
    }

private:
    juce::StringArray lines() const { return juce::StringArray::fromLines(text_); }
    juce::Font fontFor(const juce::String& line) const {
        if (line.startsWith("# ")) return juce::Font(juce::FontOptions(theme_.titleSize + 2.f, juce::Font::bold));
        return juce::Font(juce::FontOptions(theme_.bodySize));
    }
    int heightOf(const juce::String& line, int width) const {
        if (line.trim().isEmpty()) return 6;
        if (line.startsWith("| ")) return 22;
        const auto f = fontFor(line);
        juce::AttributedString s;
        s.append(body(line), f);
        juce::TextLayout tl;
        tl.createLayout(s, static_cast<float>(width - (line.startsWith("- ") ? 22 : 0)));
        return static_cast<int>(std::ceil(tl.getHeight())) + (line.startsWith("# ") ? 8 : 0);
    }
    static juce::String body(const juce::String& line) {
        if (line.startsWith("# ")) return line.substring(2);
        if (line.startsWith("- ")) return line.substring(2);
        return line;
    }
    void draw(juce::Graphics& g, const juce::String& line, juce::Rectangle<int> r) const {
        if (line.trim().isEmpty()) return;
        if (line.startsWith("| ")) {
            const auto cells = juce::StringArray::fromTokens(line.substring(2), "|", "");
            g.setFont(juce::FontOptions(theme_.bodySize, juce::Font::bold));
            g.setColour(theme_.accent);
            g.drawText(cells[0].trim(), r.removeFromLeft(190), juce::Justification::centredLeft);
            g.setFont(juce::FontOptions(theme_.bodySize));
            g.setColour(theme_.text);
            g.drawText(cells[1].trim(), r, juce::Justification::centredLeft);
            return;
        }
        auto area = r.toFloat();
        if (line.startsWith("# ")) area.removeFromTop(8);
        if (line.startsWith("- ")) {
            g.setColour(theme_.primary);
            g.fillEllipse(area.getX() + 6, area.getY() + theme_.bodySize * 0.5f, 6, 6);
            area.removeFromLeft(22);
        }
        juce::AttributedString s;
        s.append(body(line), fontFor(line), line.startsWith("# ") ? theme_.text : theme_.text.withAlpha(0.9f));
        juce::TextLayout tl;
        tl.createLayout(s, area.getWidth());
        tl.draw(g, area);
    }
    const Theme& theme_;
    juce::String text_;
    int width_ = 0;
};

class Scroller : public juce::Component {
public:
    Scroller(const Theme& theme, const juce::String& text) : theme_(theme), page_(theme, text) {
        view_.setViewedComponent(&page_, false);
        view_.setScrollBarsShown(true, false);
        addAndMakeVisible(view_);
        close_.onClick = [this] {
            if (auto* w = findParentComponentOfClass<juce::DialogWindow>()) w->exitModalState(0);
        };
        addAndMakeVisible(close_);
        setSize(640, 640);
    }
    void paint(juce::Graphics& g) override { g.fillAll(theme_.surface); }
    void resized() override {
        auto r = getLocalBounds().reduced(18);
        close_.setBounds(r.removeFromBottom(30).removeFromRight(90));
        r.removeFromBottom(10);
        view_.setBounds(r);
        const int w = r.getWidth() - view_.getScrollBarThickness() - 4;
        page_.setSize(w, page_.layoutHeight(w));
    }

private:
    const Theme& theme_;
    Page page_;
    juce::Viewport view_;
    juce::TextButton close_{"Close"};
};

void launch(juce::Component* c, const juce::String& title, const Theme& theme) {
    juce::DialogWindow::LaunchOptions o;
    o.content.setOwned(c);
    o.dialogTitle = title;
    o.dialogBackgroundColour = theme.surface;
    o.escapeKeyTriggersCloseButton = true;
    o.useNativeTitleBar = true;
    o.resizable = true;
    o.launchAsync();
}

#if JUCE_MAC
const char* kCmd = "Cmd";
#else
const char* kCmd = "Ctrl";
#endif

juce::String guideText() {
    juce::String t;
    t << "# Welcome to Ynot\n"
      << "Ynot is one music studio on your Mac, PC, iPhone, iPad and Android: record, make beats, mix and "
         "master, and pick up the same song on any of them.\n\n"
      << "# 1. Start a song\n"
      << "- File > New Song gives you an audio track (for a mic or guitar) and an instrument track (for MIDI).\n"
      << "- File > New Demo Song opens a short example to explore.\n"
      << "- Songs save automatically every minute in case something goes wrong; File > Save keeps them.\n\n"
      << "# 2. Connect your gear\n"
      << "- Audio (toolbar) picks your audio interface, its inputs and outputs, and the buffer size. Smaller "
         "buffers feel more immediate; larger ones are safer for heavy projects.\n"
      << "- MIDI keyboards and pad controllers work when plugged in. Knobs: right-click a mixer fader, MIDI "
         "Learn, turn a knob. Transport > MIDI Controller sends clock for arpeggiators.\n\n"
      << "# 3. Record\n"
      << "- Press R on a track to arm it (audio: choose its input with the In button), then Record.\n"
      << "- Turn on Loop and record over and over: every pass is kept as a take (right-click the clip > Takes).\n"
      << "- Count-in, Click and Punch are in the toolbar.\n\n"
      << "# 4. Make beats and use samples\n"
      << "- Steps (B) opens the drum step sequencer on a drum track.\n"
      << "- Sampler (P): load any sound; Auto-chop puts each hit on its own pad. Or right-click a recording > "
         "Send to Sampler. File > Ynot Sound Packs has royalty-free hits and loops.\n\n"
      << "# 5. Mix\n"
      << "- Mixer (X): faders, pan, mute, solo, meters. The button under each name sets where it goes and its "
         "reverb/delay sends. + Track adds reverb and delay returns and group buses.\n"
      << "- Add effects from a track's name menu: EQ, compressor, reverb, delay, Ynot Tune (vocal tuning), or "
         "your own plugins (Plugins > Scan).\n\n"
      << "# 6. Let the AI help\n"
      << "- AI > Mix Assistant listens to your tracks and suggests levels, panning, EQ, compression and "
         "reverb; tick what you like and apply. Master it makes the song as loud as streaming services expect.\n"
      << "- AI > Detect Key & Chords; right-click a clip for Audio to MIDI or Detect Tempo.\n"
      << "- AI > Make an Original Idea from a Reference Song writes new parts in a song's style.\n\n"
      << "# 7. Share and collaborate\n"
      << "- File > Export makes WAV, MP3, M4A, FLAC and more.\n"
      << "- File > Send Song as a File makes one .ynotsong with everything, for AirDrop or email.\n"
      << "- Collaborate (toolbar) works on a song live with other people, here or anywhere (see the guide in "
         "the window). File > Sample Clearance keeps track of samples you'll need permission for.\n\n"
      << "# Tips\n"
      << "- Suno songs: File > Suno Folder watches the folder your Suno downloads go into; add songs, "
         "stems (each on its own track) or send them to the Sampler.\n"
      << "- Help > Keyboard Shortcuts lists every shortcut.\n"
      << "- Right-click (or long-press on touch screens) almost anything for more options.\n"
      << "- Undo (" << kCmd << "+Z) undoes almost everything.\n";
    return t;
}

juce::String shortcutsText() {
    juce::String c = kCmd;
#if JUCE_MAC
    const juce::String alt = "Option", ctrlM = "Ctrl+M";
#else
    const juce::String alt = "Alt", ctrlM = "Ctrl+Shift+M";
#endif
    juce::String t;
    t << "Ynot follows the key commands of the big studio apps, so your fingers already know them.\n"
      << "# Transport\n"
      << "| Space | Play / stop\n"
      << "| Return | Go to the start\n"
      << "| R | Record (again to stop)\n"
      << "| C (or L) | Cycle (loop) on / off\n"
      << "| U | Set the cycle to the selected regions\n"
      << "| K | Metronome click\n"
      << "| , and . | Back / forward one bar\n"
      << "# Song\n"
      << "| " << c << "+N | New song\n"
      << "| " << c << "+O | Open\n"
      << "| " << c << "+S | Save\n"
      << "| Shift+" << c << "+S | Save As\n"
      << "| " << c << "+B or " << c << "+E | Bounce / export\n"
      << "| " << c << "+I | Import audio\n"
      << "| " << alt << "+" << c << "+A | New audio track\n"
      << "| " << alt << "+" << c << "+S | New instrument track\n"
      << "# Tracks\n"
      << "| Up / Down | Select the track above / below\n"
      << "| M | Mute the selected track\n"
      << "| S | Solo the selected track\n"
      << "# Regions\n"
      << "| Left / Right | Select the previous / next region\n"
      << "| " << c << "+Z / Shift+" << c << "+Z | Undo / redo\n"
      << "| " << c << "+A | Select all\n"
      << "| " << c << "+C / X / V | Copy / cut / paste at the playhead\n"
      << "| " << c << "+R (or " << c << "+D) | Repeat (duplicate after itself)\n"
      << "| " << c << "+T | Split at the playhead\n"
      << "| " << c << "+J | Join the selected regions\n"
      << "| " << ctrlM << " | Mute / unmute the selected regions\n"
      << "| " << alt << "+Left / Right | Nudge by the grid\n"
      << "| Q | Quantize MIDI regions (1/16)\n"
      << "| Delete | Delete\n"
      << "| Esc | Pointer tool, then clear the selection\n"
      << "# Select (like Logic)\n"
      << "| Shift+F | All following\n"
      << "| Shift+I | Inside the cycle\n"
      << "| Shift+E | Equal regions (Piano Roll: notes of the same pitch)\n"
      << "| Shift+M | Muted regions\n"
      << "| Shift+T | Invert the selection\n"
      << "| Shift+V (Piano Roll) | Notes at or above the selection's velocity\n"
      << "# Audio File Editor\n"
      << "| Drag / Shift-click | Select / extend, down to single samples (Cmd+wheel zooms)\n"
      << "| Space | Play the selection\n"
      << "| Delete | Silence the selection\n"
      << "# Tools\n"
      << "| T | Tool menu\n"
      << "| 1 to 7 | Pointer, Pencil, Eraser, Scissors, Glue, Mute, Fade\n"
      << "| " << alt << "-click with Scissors | Cut into equal parts\n"
      << "# Views\n"
      << "| Z | Zoom to the selection (or the whole song)\n"
      << "| " << c << "+Left / Right, " << c << "+ - / = | Zoom out / in\n"
      << "| A | Automation lanes\n"
      << "| X | Mixer\n"
      << "| E | Editor for the selected region: Piano Roll (MIDI) or Audio File Editor (audio)\n"
      << "| P | Piano Roll\n"
      << "| D | Event List (every note, controller and bend, editable)\n"
      << "| F | Project Audio (every recording, where it's used, delete unused)\n"
      << "| B | Step sequencer\n"
      << "| Shift+P | Sampler\n"
      << "| I | Inspector\n"
      << "| " << c << "+K | Musical typing (on-screen keyboard)\n"
      << "# Musical typing\n"
      << "| A W S E D F T G... | Play notes (one octave from middle C)\n"
      << "# Automation (A)\n"
      << "| Click a lane | Add a point\n"
      << "| Drag a point | Move it (Shift: off the grid)\n"
      << "| " << alt << "-click a point | Delete it\n"
      << "| Right-click a lane | Volume, Pan or a plugin setting\n"
      << "# Mixer\n"
      << "| Click an insert slot | Open the plugin\n"
      << "| " << alt << "-click a slot | Bypass it\n"
      << "| Right-click a slot | Bypass, replace, move, remove\n"
      << "| Click the empty slot | Plugin selector (by category or maker, and Recent)\n"
      << "# Timeline\n"
      << "| Click the ruler | Move the playhead\n"
      << "| Alt-drag the ruler | Draw the cycle\n"
      << "| Shift-drag the ruler | Draw the punch-in range\n"
      << "| Alt-drag a clip's edge | Time-stretch it\n";
    return t;
}

juce::File welcomeFlag() {
    return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory).getChildFile("Ynot").getChildFile("welcome-shown");
}

}  // namespace

std::function<void()> HelpPanel::onFirstRun;

void HelpPanel::showGettingStarted(const Theme& theme) { launch(new Scroller(theme, guideText()), "Getting Started with Ynot", theme); }

void HelpPanel::showShortcuts(const Theme& theme) { launch(new Scroller(theme, shortcutsText()), "Keyboard Shortcuts", theme); }

void HelpPanel::showAbout(const Theme& theme) {
    juce::String t;
    t << "# Ynot " << ynot::kCoreVersion << "\n"
      << "One music studio for macOS, Windows, iOS and Android.\n\n"
      << "- This is a test build: not yet signed by Apple or Microsoft.\n"
      << "- Built with JUCE. Ynot's instruments, effects, sound packs and AI features are original and run on "
         "your device.\n"
      << "- Your songs are folders ending in .ynot (in Documents/Ynot unless you chose elsewhere).\n";
    launch(new Scroller(theme, t), "About Ynot", theme);
}

void HelpPanel::showWelcomeIfFirstRun(const Theme& theme) {
    if (welcomeFlag().existsAsFile()) return;
    welcomeFlag().getParentDirectory().createDirectory();
    welcomeFlag().replaceWithText("1");
    if (onFirstRun) onFirstRun();
    else showGettingStarted(theme);
}

juce::Component* HelpPanel::makeGuideForTesting(const Theme& theme) { return new Scroller(theme, guideText()); }

}  // namespace ynotapp
