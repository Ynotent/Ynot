#include "MixerView.h"

#include "PreampPanel.h"

#include "PluginWindow.h"

#include "PluginSelector.h"
#include "RoutingMenu.h"

#include <cmath>

namespace ynotapp {

namespace {
constexpr int kStripWidth = 92;
constexpr double kMinDb = -60.0, kMaxDb = 12.0;

juce::String dbText(double db) {
    if (db <= kMinDb + 0.05) return "-inf";
    return (db > 0.05 ? "+" : "") + juce::String(db, 1);
}
}  // namespace

float MixerView::meterPosition(float linearPeak) {
    if (linearPeak <= 0.f) return 0.f;
    const float db = 20.f * std::log10(linearPeak);
    return juce::jlimit(0.f, 1.f, (db + 60.f) / 66.f);
}

// ------------------------------------------------------------------ meter

class MixerView::Meter : public juce::Component {
public:
    explicit Meter(const Theme& theme) : theme_(theme) {}

    // Called ~30 times a second with the peaks since the previous call.
    void push(float left, float right) {
        const float in[2] = {left, right};
        for (int c = 0; c < 2; ++c) {
            // Instant attack, ~20 dB/s fall: readable, and short peaks still register.
            level_[c] = std::max(in[c], level_[c] * 0.86f);
            if (in[c] >= hold_[c]) {
                hold_[c] = in[c];
                holdFrames_[c] = 45;  // ~1.5 s
            } else if (--holdFrames_[c] <= 0) {
                hold_[c] = std::max(level_[c], hold_[c] * 0.9f);
            }
            clipped_ = clipped_ || in[c] >= 1.f;
        }
        repaint();
    }
    void mouseDown(const juce::MouseEvent&) override {  // click to reset the clip light
        clipped_ = false;
        repaint();
    }
    void paint(juce::Graphics& g) override {
        auto r = getLocalBounds().toFloat();
        auto clip = r.removeFromTop(6.f);
        g.setColour(clipped_ ? theme_.record : theme_.border);
        g.fillRoundedRectangle(clip, 2.f);
        r.removeFromTop(3.f);
        const float w = (r.getWidth() - 2.f) / 2.f;
        for (int c = 0; c < 2; ++c) {
            auto bar = juce::Rectangle<float>(r.getX() + static_cast<float>(c) * (w + 2.f), r.getY(), w, r.getHeight());
            g.setColour(theme_.background);
            g.fillRect(bar);
            const float pos = meterPosition(level_[c]);
            auto lit = bar.withTop(bar.getBottom() - bar.getHeight() * pos);
            juce::ColourGradient grad(theme_.secondary, bar.getBottomLeft(), theme_.record, bar.getTopLeft(), false);
            grad.addColour(48.0 / 66.0, theme_.accent);  // -12 dB
            g.setGradientFill(grad);
            g.fillRect(lit);
            const float holdY = bar.getBottom() - bar.getHeight() * meterPosition(hold_[c]);
            if (hold_[c] > 0.f) {
                g.setColour(theme_.text);
                g.fillRect(juce::Rectangle<float>(bar.getX(), holdY - 1.f, w, 2.f));
            }
        }
        // 0 dB line
        g.setColour(theme_.textMuted.withAlpha(0.6f));
        const float zero = r.getBottom() - r.getHeight() * (60.f / 66.f);
        g.drawHorizontalLine(static_cast<int>(zero), r.getX(), r.getRight());
    }

private:
    const Theme& theme_;
    float level_[2] = {0, 0}, hold_[2] = {0, 0};
    int holdFrames_[2] = {0, 0};
    bool clipped_ = false;
};

// ------------------------------------------------------------------ strip

// A slider whose right-click opens a menu (MIDI Learn) instead of moving it.
class LearnableSlider : public juce::Slider {
public:
    std::function<void()> onRightClick;
    void mouseDown(const juce::MouseEvent& e) override {
        if (e.mods.isPopupMenu() && onRightClick) {
            popup_ = true;
            onRightClick();
            return;
        }
        popup_ = false;
        juce::Slider::mouseDown(e);
    }
    void mouseDrag(const juce::MouseEvent& e) override { if (!popup_) juce::Slider::mouseDrag(e); }
    void mouseUp(const juce::MouseEvent& e) override { if (!popup_) juce::Slider::mouseUp(e); popup_ = false; }

private:
    bool popup_ = false;
};

// ------------------------------------------------------------------ insert slot

// One plugin slot on a channel strip. Click: open the plugin. Option/Alt-click: bypass.
// Right-click (or the arrow at the right): bypass, replace, move, remove. The empty slot at
// the end of the list opens the plugin selector.
class InsertSlot : public juce::Component, public juce::SettableTooltipClient {
public:
    InsertSlot(const Theme& theme) : theme_(theme) { setMouseClickGrabsKeyboardFocus(false); }
    juce::String text;
    bool empty = true, bypassed = false, instrument = false;
    std::function<void()> onOpen, onMenu, onBypass, onAdd;

    void paint(juce::Graphics& g) override {
        auto r = getLocalBounds().toFloat().reduced(1.f, 1.f);
        g.setColour(empty ? theme_.background : instrument ? theme_.secondary.withAlpha(0.35f)
                                                           : theme_.primary.withAlpha(bypassed ? 0.12f : 0.35f));
        g.fillRoundedRectangle(r, 3.f);
        g.setColour(theme_.border);
        g.drawRoundedRectangle(r, 3.f, 1.f);
        g.setFont(juce::FontOptions(theme_.bodySize - 3.f));
        g.setColour(empty ? theme_.textMuted : bypassed ? theme_.textMuted : theme_.text);
        auto t = r.reduced(4.f, 0.f);
        if (!empty) {  // the menu arrow
            auto arrow = t.removeFromRight(9.f);
            juce::Path p;
            p.addTriangle(arrow.getX(), arrow.getCentreY() - 2.f, arrow.getRight(), arrow.getCentreY() - 2.f,
                          arrow.getCentreX(), arrow.getCentreY() + 3.f);
            g.fillPath(p);
        }
        g.drawText(empty ? juce::String("+") : text, t, empty ? juce::Justification::centred : juce::Justification::centredLeft, true);
        if (bypassed && !empty) {
            g.setColour(theme_.textMuted);
            g.drawLine(t.getX(), t.getCentreY(), t.getRight(), t.getCentreY(), 1.f);
        }
    }
    void mouseUp(const juce::MouseEvent& e) override {
        if (!getLocalBounds().contains(e.getPosition())) return;
        if (empty) {
            if (onAdd) onAdd();
        } else if (e.mods.isPopupMenu() || e.x > getWidth() - 16) {
            if (onMenu) onMenu();
        } else if (e.mods.isAltDown()) {
            if (onBypass) onBypass();
        } else if (onOpen) {
            onOpen();
        }
    }
    void mouseDoubleClick(const juce::MouseEvent& e) override {  // double-click: open the plugin window
        if (!empty && !e.mods.isPopupMenu() && e.x <= getWidth() - 16 && onOpen) onOpen();
    }

private:
    const Theme& theme_;
};

// ------------------------------------------------------------------ send slot

// One send on a channel strip: the bus it feeds and a level knob (drag up/down; double-click
// for -12 dB). Click the name for the menu: other bus, pre/post fader, remove. The empty
// slot adds a send.
class SendSlot : public juce::Component, public juce::SettableTooltipClient {
public:
    explicit SendSlot(const Theme& theme) : theme_(theme) { setMouseClickGrabsKeyboardFocus(false); }
    juce::String bus;
    double levelDb = -12;
    bool preFader = false, empty = true;
    std::function<void()> onMenu, onAdd, onDragStart;
    std::function<void(double)> onLevel;

    void paint(juce::Graphics& g) override {
        auto r = getLocalBounds().toFloat().reduced(1.f, 1.f);
        g.setColour(empty ? theme_.background : theme_.secondary.withAlpha(0.28f));
        g.fillRoundedRectangle(r, 3.f);
        g.setColour(theme_.border);
        g.drawRoundedRectangle(r, 3.f, 1.f);
        g.setFont(juce::FontOptions(theme_.bodySize - 3.f));
        if (empty) {
            g.setColour(theme_.textMuted);
            g.drawText("+ send", r, juce::Justification::centred);
            return;
        }
        auto knob = r.removeFromRight(r.getHeight()).reduced(1.5f);
        // Level knob: an arc from -60 to +6 dB.
        const float a0 = juce::MathConstants<float>::pi * 1.2f, a1 = juce::MathConstants<float>::pi * 2.8f;
        const float pos = static_cast<float>(std::clamp((levelDb + 60.0) / 66.0, 0.0, 1.0));
        juce::Path bg, fg;
        bg.addCentredArc(knob.getCentreX(), knob.getCentreY(), knob.getWidth() / 2, knob.getHeight() / 2, 0, a0, a1, true);
        fg.addCentredArc(knob.getCentreX(), knob.getCentreY(), knob.getWidth() / 2, knob.getHeight() / 2, 0, a0, a0 + (a1 - a0) * pos, true);
        g.setColour(theme_.background);
        g.strokePath(bg, juce::PathStrokeType(2.f));
        g.setColour(theme_.secondary);
        g.strokePath(fg, juce::PathStrokeType(2.f));
        g.setColour(theme_.text);
        g.drawText((preFader ? "pre " : "") + bus, r.reduced(3.f, 0), juce::Justification::centredLeft, true);
    }
    void mouseDown(const juce::MouseEvent& e) override {
        dragging_ = false;
        startDb_ = levelDb;
        onKnob_ = !empty && e.x > getWidth() - getHeight() - 2;
        if (onKnob_ && onDragStart) onDragStart();
    }
    void mouseDrag(const juce::MouseEvent& e) override {
        if (!onKnob_) return;
        dragging_ = true;
        levelDb = std::clamp(startDb_ - e.getDistanceFromDragStartY() * 0.4, -60.0, 6.0);
        setTooltip(bus + ": " + juce::String(levelDb, 1) + " dB");
        repaint();
        if (onLevel) onLevel(levelDb);
    }
    void mouseUp(const juce::MouseEvent& e) override {
        if (dragging_ || !getLocalBounds().contains(e.getPosition())) return;
        if (empty) {
            if (onAdd) onAdd();
        } else if (!onKnob_ || e.mods.isPopupMenu()) {
            if (onMenu) onMenu();
        }
    }
    void mouseDoubleClick(const juce::MouseEvent&) override {
        if (empty || !onKnob_) return;
        if (onDragStart) onDragStart();
        levelDb = -12;
        repaint();
        if (onLevel) onLevel(levelDb);
    }

private:
    const Theme& theme_;
    bool dragging_ = false, onKnob_ = false;
    double startDb_ = 0;
};

class MixerView::Strip : public juce::Component {
public:
    // trackId empty = master.
    Strip(Session& session, const Theme& theme, std::string trackId)
        : session_(session), theme_(theme), id_(std::move(trackId)), meter_(theme) {
        name_.setJustificationType(juce::Justification::centred);
        name_.setFont(juce::FontOptions(theme.bodySize, juce::Font::bold));
        addAndMakeVisible(name_);
        fader_.setSliderStyle(juce::Slider::LinearVertical);
        fader_.setRange(kMinDb, kMaxDb, 0.1);
        fader_.setSkewFactorFromMidPoint(-12.0);  // more travel around 0 dB, like a console
        fader_.setDoubleClickReturnValue(true, 0.0);
        fader_.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 72, 20);
        fader_.textFromValueFunction = [](double v) { return dbText(v) + " dB"; };
        fader_.updateText();
        fader_.valueFromTextFunction = [](const juce::String& t) { return t.retainCharacters("-+0123456789.").getDoubleValue(); };
        fader_.setColour(juce::Slider::thumbColourId, theme.text);
        fader_.setColour(juce::Slider::trackColourId, theme.primary);
        fader_.setColour(juce::Slider::backgroundColourId, theme.background);
        fader_.setTooltip("Volume. Double-click for 0 dB.");
        fader_.onDragStart = [this] { gesture_ = true; session_.beginMixChange(); };
        fader_.onDragEnd = [this] { gesture_ = false; };
        fader_.onValueChange = [this] {
            if (updating_) return;
            if (!gesture_) session_.beginMixChange();  // typed value or double-click: one undo step
            if (id_.empty()) session_.setMasterGain(fader_.getValue());
            else session_.setTrackGain(id_, fader_.getValue() <= kMinDb + 0.05 ? -96.0 : fader_.getValue());
        };
        addAndMakeVisible(fader_);
        addAndMakeVisible(meter_);
        if (!id_.empty()) {
            pan_.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
            pan_.setRange(-1.0, 1.0, 0.01);
            pan_.setDoubleClickReturnValue(true, 0.0);
            pan_.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
            pan_.setColour(juce::Slider::rotarySliderFillColourId, theme.primary);
            pan_.setColour(juce::Slider::rotarySliderOutlineColourId, theme.background);
            pan_.setTooltip("Pan. Double-click for centre.");
            pan_.onDragStart = [this] { panGesture_ = true; session_.beginMixChange(); };
            pan_.onDragEnd = [this] { panGesture_ = false; };
            pan_.onValueChange = [this] {
                if (updating_) return;
                if (!panGesture_) session_.beginMixChange();
                session_.setTrackPan(id_, pan_.getValue());
                panText_.setText(panLabel(pan_.getValue()), juce::dontSendNotification);
            };
            addAndMakeVisible(pan_);
            panText_.setJustificationType(juce::Justification::centred);
            panText_.setFont(juce::FontOptions(theme.bodySize - 2.f));
            panText_.setColour(juce::Label::textColourId, theme.textMuted);
            addAndMakeVisible(panText_);
            for (auto* b : {&mute_, &solo_}) {
                b->setClickingTogglesState(false);
                b->setMouseClickGrabsKeyboardFocus(false);
                addAndMakeVisible(*b);
            }
            mute_.setColour(juce::TextButton::buttonOnColourId, theme.accent);
            solo_.setColour(juce::TextButton::buttonOnColourId, theme.secondary);
            mute_.onClick = [this] {
                if (auto* t = session_.project().findTrack(id_)) session_.setTrackMute(id_, !t->mute);
            };
            solo_.onClick = [this] {
                if (auto* t = session_.project().findTrack(id_)) session_.setTrackSolo(id_, !t->solo);
            };
        }
        fader_.setMouseClickGrabsKeyboardFocus(false);
        pan_.setMouseClickGrabsKeyboardFocus(false);
        if (!id_.empty()) {
            // Routing: where this channel goes (master or a group) and its sends.
            route_.setTooltip("Output: where this channel goes (Stereo Out or a bus)");
            route_.onClick = [this] {
                const auto* t = session_.project().findTrack(id_);
                if (!t) return;
                juce::PopupMenu m;
                {
                    // Output, like a console's output slot: the stereo out, a bus, or a new group.
                    m.addSectionHeader("Output");
                    m.addItem("Stereo Out (Master)", true, t->outputBusId.empty(), [this] {
                        session_.edit([&](ynot::Project& p) { ynot::setTrackOutput(p, id_, {}); });
                    });
                    for (const auto* b : session_.project().orderedTracks())
                        if (b->kind == ynot::TrackKind::Bus && !ynot::wouldLoop(session_.project(), id_, b->id))
                            m.addItem(b->name, true, t->outputBusId == b->id, [this, bid = b->id] {
                                session_.edit([&](ynot::Project& p) { ynot::setTrackOutput(p, id_, bid); });
                            });
                    if (session_.numOutputPairs() > 1) {
                        juce::PopupMenu hw;
                        for (int pair = 0; pair < session_.numOutputPairs(); ++pair) {
                            const auto oid = ynot::hardwareOutputId(pair);
                            hw.addItem(juce::String(session_.outputPairName(pair)), true, t->outputBusId == oid, [this, oid] {
                                session_.edit([&](ynot::Project& p) { ynot::setTrackOutput(p, id_, oid); });
                            });
                        }
                        m.addSubMenu("Interface outputs (direct)", hw);
                    }
                    m.addSeparator();
                    m.addItem("New Group Bus", [this] {
                        session_.edit([&](ynot::Project& p) { ynot::setTrackOutput(p, id_, ynot::addBus(p, "Group")); });
                    });
                }
                m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(route_));
            };
            route_.setMouseClickGrabsKeyboardFocus(false);
            addAndMakeVisible(route_);
        } else {
            // Master effects (mastering chain): see, bypass, remove, add.
            route_.setTooltip("Effects on the whole mix (mastering)");
            route_.onClick = [this] {
                juce::PopupMenu m;
                const auto chain = session_.project().masterInserts;
                if (chain.empty()) m.addSectionHeader("No master effects yet");
                for (const auto& fx : chain) {
                    juce::PopupMenu sub;
                    sub.addItem("Bypass", true, fx.bypassed, [this, id = fx.id, b = fx.bypassed] {
                        session_.edit([&](ynot::Project& p) {
                            for (auto& x : p.masterInserts)
                                if (x.id == id) x.bypassed = !b;
                        });
                    });
                    sub.addItem("Remove", [this, id = fx.id] {
                        session_.edit([&](ynot::Project& p) {
                            p.masterInserts.erase(std::remove_if(p.masterInserts.begin(), p.masterInserts.end(),
                                                                 [&](const ynot::PluginInstance& x) { return x.id == id; }),
                                                  p.masterInserts.end());
                        });
                    });
                    m.addSubMenu(juce::String(fx.name) + (fx.bypassed ? " (off)" : ""), sub);
                }
                m.addSeparator();
                auto add = [this](const char* uid, const char* name) {
                    session_.edit([&](ynot::Project& p) { p.masterInserts.push_back(ynot::makeBuiltin(uid, name)); });
                };
                m.addItem("Add Ynot EQ", [add] { add(ynot::kBuiltinEq, "Ynot EQ"); });
                m.addItem("Add Ynot Compressor", [add] { add(ynot::kBuiltinCompressor, "Ynot Compressor"); });
                m.addItem("Add Ynot Limiter", [add] { add(ynot::kBuiltinLimiter, "Ynot Limiter"); });
                m.addItem("Master Suite (master it, live)...", [this] { if (onOpenAssistant) onOpenAssistant(); });
                m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(route_));
            };
            route_.setMouseClickGrabsKeyboardFocus(false);
            addAndMakeVisible(route_);
        }
        // Input slot (top of the strip): the interface input on audio tracks; on an aux, what
        // feeds it (the tracks sending to it or routed into it).
        input_.setMouseClickGrabsKeyboardFocus(false);
        input_.onClick = [this] {
            const auto* t = session_.project().findTrack(id_);
            if (!t) return;
            juce::PopupMenu m;
            if (t->kind == ynot::TrackKind::Audio) {
                m.addSectionHeader("Input");
                const auto current = session_.inputFor(id_);
                for (const auto& c : session_.inputChoices())
                    m.addItem(c.label, !session_.isRecording(), c.channels == current,
                              [this, ch = c.channels] { session_.setInput(id_, ch); update(); });
                m.addSeparator();
                const int first = current.empty() ? 0 : current.front();
                m.addItem(juce::String("Input Pre (mic preamp)") + (session_.preampOn(first) ? ": on" : "") + "...",
                          [this, first] { PreampPanel::show(session_, theme_, first); });
            } else if (t->kind == ynot::TrackKind::Bus) {
                m.addSectionHeader("Fed by");
                bool any = false;
                for (const auto* x : session_.project().orderedTracks()) {
                    bool feeds = x->outputBusId == id_;
                    for (const auto& snd : x->sends) feeds = feeds || snd.busId == id_;
                    if (feeds) {
                        m.addItem(x->name, false, false, [] {});
                        any = true;
                    }
                }
                if (!any) m.addItem("Nothing yet: add a send on a track", false, false, [] {});
            }
            m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(input_));
        };
        if (!id_.empty()) addAndMakeVisible(input_);
        fader_.onRightClick = [this] {
            showLearnMenu(id_.empty() ? MidiTarget::MasterVolume : MidiTarget::TrackVolume, fader_);
        };
        pan_.onRightClick = [this] { showLearnMenu(MidiTarget::TrackPan, pan_); };
        update();
    }

    int trackIndex() const {
        const auto& tracks = session_.project().tracks;
        for (size_t i = 0; i < tracks.size(); ++i)
            if (tracks[i].id == id_) return static_cast<int>(i);
        return 0;
    }

    // MIDI Learn: right-click a fader or pan knob, choose MIDI Learn, then move a knob.
    void showLearnMenu(MidiTarget target, juce::Component& where) {
        auto& mc = session_.midiControls();
        const int idx = trackIndex();
        const auto mapped = mc.mappingFor(target, idx);
        juce::PopupMenu m;
        m.addSectionHeader(mapped ? "Controlled by CC " + juce::String(mapped->cc) + " (channel " +
                                        juce::String(mapped->channel) + ")"
                                  : juce::String("Not assigned to a controller"));
        juce::Component::SafePointer<Strip> safe(this);
        if (mc.isLearning(target, idx))
            m.addItem("Cancel MIDI Learn", [safe] { if (safe) { safe->session_.midiControls().cancelLearning(); safe->repaint(); } });
        else
            m.addItem("MIDI Learn (then turn a knob on your controller)", [safe, target, idx] {
                if (!safe) return;
                safe->session_.midiControls().startLearning(target, idx);
                safe->repaint();
            });
        m.addItem("Forget MIDI Assignment", mapped.has_value(), false, [safe, target, idx] {
            if (!safe) return;
            safe->session_.midiControls().forget(target, idx);
            safe->repaint();
        });
        m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&where));
    }

    void paintOverChildren(juce::Graphics& g) override {
        auto& mc = session_.midiControls();
        const int idx = trackIndex();
        auto badge = [&](MidiTarget t, juce::Rectangle<int> area) {
            const bool learning = mc.isLearning(t, idx);
            if (!learning && !mc.mappingFor(t, idx)) return;
            g.setColour(learning ? theme_.record : theme_.accent);
            g.setFont(juce::FontOptions(theme_.bodySize - 4.f, juce::Font::bold));
            g.drawText(learning ? "LEARN" : "MIDI", area.removeFromTop(12), juce::Justification::centredRight);
        };
        badge(id_.empty() ? MidiTarget::MasterVolume : MidiTarget::TrackVolume, fader_.getBounds());
        if (!id_.empty()) badge(MidiTarget::TrackPan, pan_.getBounds());
    }

    const std::string& trackId() const { return id_; }

    // The plugin chain shown in the slots: instrument (instrument tracks), then the inserts.
    struct SlotInfo {
        std::string pluginId;
        juce::String name;
        bool bypassed, instrument;
    };
    static juce::String slotName(const ynot::PluginInstance& fx) {
        juce::String n(fx.name);
        if (fx.channels == 1) n << " (mono)";
        if (fx.channels == 2) n << juce::String(juce::CharPointer_UTF8(" (m\xe2\x86\x92s)"));
        return n;
    }
    std::vector<SlotInfo> chain() const {
        std::vector<SlotInfo> v;
        if (id_.empty()) {
            for (const auto& fx : session_.project().masterInserts) v.push_back({fx.id, slotName(fx), fx.bypassed, false});
        } else if (const auto* t = session_.project().findTrack(id_)) {
            if (t->kind == ynot::TrackKind::Instrument)
                v.push_back({t->instrument ? t->instrument->id : "", t->instrument ? juce::String(t->instrument->name) : "",
                             t->instrument && t->instrument->bypassed, true});
            for (const auto& fx : t->inserts) v.push_back({fx.id, slotName(fx), fx.bypassed, false});
        }
        return v;
    }

    void editChain(const std::function<void(std::vector<ynot::PluginInstance>&)>& fn) {
        session_.edit([&](ynot::Project& p) {
            if (id_.empty()) fn(p.masterInserts);
            else if (auto* t = p.findTrack(id_)) fn(t->inserts);
        });
    }

    void showSelector(juce::Component& where, bool instrument, int replaceIndex) {
        PluginSelectorOptions o;
        o.instruments = instrument;
        o.offerNone = replaceIndex >= 0 || (instrument && !chain().empty() && !chain()[0].pluginId.empty());
        juce::Component::SafePointer<Strip> safe(this);
        o.onNone = [safe, instrument, replaceIndex] {
            if (!safe) return;
            if (instrument) {
                safe->session_.edit([&](ynot::Project& p) {
                    if (auto* t = p.findTrack(safe->id_)) t->instrument.reset();
                });
            } else {
                safe->editChain([&](auto& fx) {
                    if (replaceIndex < static_cast<int>(fx.size())) fx.erase(fx.begin() + replaceIndex);
                });
            }
        };
        auto menu = pluginSelectorMenu(session_.pluginHost(), o, [safe, instrument, replaceIndex](const ynot::PluginInstance& pl) {
            if (!safe) return;
            if (instrument) {
                safe->session_.edit([&](ynot::Project& p) { ynot::setInstrument(p, safe->id_, pl); });
            } else {
                safe->editChain([&](auto& fx) {
                    if (replaceIndex >= 0 && replaceIndex < static_cast<int>(fx.size())) fx[static_cast<size_t>(replaceIndex)] = pl;
                    else fx.push_back(pl);
                });
            }
            openPluginWindowSoon(safe->session_, safe->theme_, pl.id);  // like a pro DAW: the new plugin's window opens
        });
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&where));
    }

    void rebuildSlots() {
        const auto c = chain();
        juce::String sig;
        for (const auto& x : c) sig << x.pluginId << x.name << (x.bypassed ? "1" : "0") << ";";
        const auto* tr = id_.empty() ? nullptr : session_.project().findTrack(id_);
        const bool hasSends = tr != nullptr;  // every channel, auxes too
        if (hasSends)
            for (const auto& snd : tr->sends) sig << "S" << snd.busId << ":" << juce::roundToInt(snd.levelDb * 10) << (snd.preFader ? "p" : "") << ";";
        if (sig == slotSignature_ && !slots_.empty()) return;
        slotSignature_ = sig;
        slots_.clear();
        sendSlots_.clear();
        if (hasSends) buildSendSlots(*tr);
        juce::Component::SafePointer<Strip> safe(this);
        int insertIndex = 0;
        for (const auto& x : c) {
            auto slot = std::make_unique<InsertSlot>(theme_);
            slot->instrument = x.instrument;
            slot->empty = x.pluginId.empty();
            slot->text = x.name;
            slot->bypassed = x.bypassed;
            auto* raw = slot.get();
            const int idx = x.instrument ? -1 : insertIndex++;
            const std::string pid = x.pluginId;
            const bool inst = x.instrument;
            slot->onAdd = [safe, raw, inst] { if (safe) safe->showSelector(*raw, inst, -1); };
            slot->onOpen = [safe, raw, pid, inst, idx] {
                if (!safe) return;
                if (!openPluginWindow(safe->session_, safe->theme_, pid)) safe->slotMenu(*raw, pid, inst, idx);
            };
            slot->onBypass = [safe, pid] {
                if (!safe) return;
                safe->session_.edit([&](ynot::Project& p) {
                    for (auto* list : {&p.masterInserts})
                        for (auto& fx : *list)
                            if (fx.id == pid) fx.bypassed = !fx.bypassed;
                    for (auto& t : p.tracks) {
                        if (t.instrument && t.instrument->id == pid) t.instrument->bypassed = !t.instrument->bypassed;
                        for (auto& fx : t.inserts)
                            if (fx.id == pid) fx.bypassed = !fx.bypassed;
                    }
                });
            };
            slot->onMenu = [safe, raw, pid, inst, idx] { if (safe) safe->slotMenu(*raw, pid, inst, idx); };
            addAndMakeVisible(*slot);
            slots_.push_back(std::move(slot));
        }
        // The empty slot at the end adds an effect.
        auto add = std::make_unique<InsertSlot>(theme_);
        auto* raw = add.get();
        add->onAdd = [safe, raw] { if (safe) safe->showSelector(*raw, false, -1); };
        add->setTooltip("Add an effect");
        addAndMakeVisible(*add);
        slots_.push_back(std::move(add));
        resized();
    }

    void buildSendSlots(const ynot::Track& tr) {
        juce::Component::SafePointer<Strip> safe(this);
        for (const auto& snd : tr.sends) {
            const auto* b = session_.project().findTrack(snd.busId);
            if (!b) continue;
            auto slot = std::make_unique<SendSlot>(theme_);
            slot->empty = false;
            slot->bus = b->name;
            slot->levelDb = snd.levelDb;
            slot->preFader = snd.preFader;
            slot->setTooltip(juce::String(b->name) + ": " + juce::String(snd.levelDb, 1) + " dB" + (snd.preFader ? " (pre-fader)" : "") +
                             ". Drag the knob; click the name for options.");
            const auto busId = snd.busId;
            const bool pre = snd.preFader;
            slot->onDragStart = [safe] { if (safe) safe->session_.recordUndoStep(); };
            slot->onLevel = [safe, busId, pre](double db) {
                if (safe) safe->session_.edit([&](ynot::Project& p) { ynot::setSend(p, safe->id_, busId, db, pre); }, false);
            };
            auto* raw = slot.get();
            slot->onMenu = [safe, raw, busId] {
                if (!safe) return;
                if (safe->onSendClicked) safe->onSendClicked(busId);
                safe->sendMenu(*raw, busId);
            };
            addAndMakeVisible(*slot);
            sendSlots_.push_back(std::move(slot));
        }
        auto add = std::make_unique<SendSlot>(theme_);
        auto* raw = add.get();
        add->setTooltip("Add a send to a bus (reverb, delay, parallel compression...)");
        add->onAdd = [safe, raw] { if (safe) safe->sendMenu(*raw, {}); };
        addAndMakeVisible(*add);
        sendSlots_.push_back(std::move(add));
    }

    // Send slot menu: the bus to send to (or a new return), pre/post fader, remove.
    void sendMenu(juce::Component& where, const std::string& currentBus) {
        const auto* t = session_.project().findTrack(id_);
        if (!t) return;
        juce::PopupMenu m;
        juce::Component::SafePointer<Strip> safe(this);
        const ynot::Send* cur = nullptr;
        for (const auto& snd : t->sends)
            if (snd.busId == currentBus) cur = &snd;
        const double level = cur ? cur->levelDb : -12.0;
        const bool pre = cur && cur->preFader;
        m.addSectionHeader(cur ? "Send to" : "Add a send to");
        for (const auto* b : session_.project().orderedTracks()) {
            if (b->kind != ynot::TrackKind::Bus || b->id == t->outputBusId || ynot::wouldLoop(session_.project(), id_, b->id)) continue;
            m.addItem(b->name, true, b->id == currentBus, [safe, currentBus, bid = b->id, level, pre] {
                if (!safe) return;
                safe->session_.edit([&](ynot::Project& p) {
                    if (!currentBus.empty() && currentBus != bid) ynot::removeSend(p, safe->id_, currentBus);
                    ynot::setSend(p, safe->id_, bid, level, pre);
                });
            });
        }
        m.addSeparator();
        m.addSectionHeader("New Aux");
        for (auto preset : {ynot::AuxPreset::Reverb, ynot::AuxPreset::Delay, ynot::AuxPreset::ParallelCompression,
                            ynot::AuxPreset::ParallelSaturation, ynot::AuxPreset::Empty}) {
            const char* label = preset == ynot::AuxPreset::Reverb ? "Reverb Aux"
                                : preset == ynot::AuxPreset::Delay ? "Delay Aux"
                                : preset == ynot::AuxPreset::ParallelCompression ? "Parallel Compression Aux (punch, keeps transients)"
                                : preset == ynot::AuxPreset::ParallelSaturation ? "Parallel Saturation Aux (warmth)"
                                                                                : "Empty Aux (add any effects)";
            m.addItem(label, [safe, currentBus, level, pre, preset] {
                if (!safe) return;
                safe->session_.edit([&](ynot::Project& p) {
                    if (!currentBus.empty()) ynot::removeSend(p, safe->id_, currentBus);
                    ynot::setSend(p, safe->id_, ynot::addAux(p, preset), level, pre);
                });
            });
        }
        if (cur) {
            m.addSeparator();
            m.addItem("Post Fader (follows the volume fader)", true, !pre, [safe, currentBus, level] {
                if (safe) safe->session_.edit([&](ynot::Project& p) { ynot::setSend(p, safe->id_, currentBus, level, false); });
            });
            m.addItem("Pre Fader (independent of the fader: headphone mixes)", true, pre, [safe, currentBus, level] {
                if (safe) safe->session_.edit([&](ynot::Project& p) { ynot::setSend(p, safe->id_, currentBus, level, true); });
            });
            m.addSeparator();
            m.addItem("Remove Send", [safe, currentBus] {
                if (safe) safe->session_.edit([&](ynot::Project& p) { ynot::removeSend(p, safe->id_, currentBus); });
            });
        }
        m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&where));
    }

    void slotMenu(juce::Component& where, const std::string& pid, bool instrument, int index) {
        juce::PopupMenu m;
        juce::Component::SafePointer<Strip> safe(this);
        const auto c = chain();
        bool bypassed = false;
        for (const auto& x : c)
            if (x.pluginId == pid) bypassed = x.bypassed;
        m.addItem("Open (or double-click)", [safe, pid] { if (safe) openPluginWindow(safe->session_, safe->theme_, pid); });
        m.addItem("Bypass", true, bypassed, [safe, pid] {
            if (!safe) return;
            safe->session_.edit([&](ynot::Project& p) {
                for (auto& fx : p.masterInserts)
                    if (fx.id == pid) fx.bypassed = !fx.bypassed;
                for (auto& t : p.tracks) {
                    if (t.instrument && t.instrument->id == pid) t.instrument->bypassed = !t.instrument->bypassed;
                    for (auto& fx : t.inserts)
                        if (fx.id == pid) fx.bypassed = !fx.bypassed;
                }
            });
        });
        if (!instrument) m.addSubMenu("Channels", pluginChannelsMenu(session_, pid));
        m.addItem(instrument ? "Change instrument..." : "Replace...",
                  [safe, w = juce::Component::SafePointer<juce::Component>(&where), instrument, index] {
                      if (safe) safe->showSelector(w ? *w.getComponent() : *safe.getComponent(), instrument,
                                                   instrument ? -1 : index);
                  });
        if (!instrument) {
            const int n = static_cast<int>(c.size()) - (c.empty() || !c[0].instrument ? 0 : 1);
            m.addItem("Move up", index > 0, false, [safe, index] {
                if (safe) safe->editChain([&](auto& fx) { std::swap(fx[static_cast<size_t>(index)], fx[static_cast<size_t>(index - 1)]); });
            });
            m.addItem("Move down", index + 1 < n, false, [safe, index] {
                if (safe) safe->editChain([&](auto& fx) { std::swap(fx[static_cast<size_t>(index)], fx[static_cast<size_t>(index + 1)]); });
            });
        }
        m.addSeparator();
        m.addItem("Remove", [safe, pid, instrument] {
            if (!safe) return;
            if (instrument) safe->session_.edit([&](ynot::Project& p) { if (auto* t = p.findTrack(safe->id_)) t->instrument.reset(); });
            else safe->editChain([&](auto& fx) {
                fx.erase(std::remove_if(fx.begin(), fx.end(), [&](const ynot::PluginInstance& x) { return x.id == pid; }), fx.end());
            });
        });
        m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&where));
    }

    void update() {
        rebuildSlots();
        updating_ = true;
        if (id_.empty()) {
            name_.setText("Stereo Out", juce::dontSendNotification);
            const auto n = static_cast<int>(session_.project().masterInserts.size());
            route_.setButtonText(n ? "FX (" + juce::String(n) + ")" : juce::String("FX"));
            color_ = theme_.text;
            fader_.setValue(std::max(kMinDb, session_.project().masterGainDb), juce::dontSendNotification);
        } else if (const auto* t = session_.project().findTrack(id_)) {
            name_.setText(t->name, juce::dontSendNotification);
            color_ = Theme::hex(t->color);
            if (!fader_.isMouseButtonDown()) fader_.setValue(std::max(kMinDb, t->gainDb), juce::dontSendNotification);
            if (!pan_.isMouseButtonDown()) pan_.setValue(t->pan, juce::dontSendNotification);
            panText_.setText(panLabel(t->pan), juce::dontSendNotification);
            // Automation, when present, drives the fader (it reads the automation, like a console).
            const bool gainAuto = t->lane("track.gainDb") != nullptr, panAuto = t->lane("track.pan") != nullptr;
            fader_.setEnabled(!gainAuto);
            fader_.setTooltip(gainAuto ? "Volume follows this track's automation." : "Volume. Double-click for 0 dB.");
            pan_.setEnabled(!panAuto);
            if (panAuto) panText_.setText("auto", juce::dontSendNotification);
            autoLabel_ = gainAuto ? "AUTO" : "";
            mute_.setToggleState(t->mute, juce::dontSendNotification);
            solo_.setToggleState(t->solo, juce::dontSendNotification);
            input_.setVisible(t->kind != ynot::TrackKind::Instrument);  // instruments: the instrument slot is the input
            if (t->kind == ynot::TrackKind::Audio) {
                input_.setButtonText(juce::String(session_.inputLabel(id_)));
                input_.setTooltip("Input: which audio interface input this track records");
            } else {
                input_.setButtonText("Aux in");
                input_.setTooltip("This aux is fed by sends and tracks routed to it (click to see which)");
            }
            route_.setButtonText(t->outputBusId.empty() ? juce::String("Stereo Out") : outputName(session_, *t));
        }
        fader_.updateText();
        updating_ = false;
        repaint();
    }

    void pollMeter() {
        const auto m = session_.takeMeter(id_);
        meter_.push(m.left, m.right);
    }

    void paint(juce::Graphics& g) override {
        auto r = getLocalBounds().toFloat().reduced(2.f);
        g.setColour(theme_.surface);
        g.fillRoundedRectangle(r, 6.f);
        g.setColour(color_);
        g.fillRoundedRectangle(r.removeFromTop(4.f), 2.f);
        g.setFont(juce::FontOptions(theme_.bodySize - 4.f, juce::Font::bold));
        g.setColour(theme_.textMuted);
        if (!fxHeading_.isEmpty()) {
            const auto* t = id_.empty() ? nullptr : session_.project().findTrack(id_);
            g.drawText(t && t->kind == ynot::TrackKind::Instrument ? "INSTRUMENT / FX" : "AUDIO FX", fxHeading_.toFloat(),
                       juce::Justification::centredLeft);
        }
        if (!sendHeading_.isEmpty()) g.drawText("SENDS", sendHeading_.toFloat(), juce::Justification::centredLeft);
        if (autoLabel_.isNotEmpty()) {
            g.setColour(theme_.accent);
            g.setFont(juce::FontOptions(theme_.bodySize - 3.f, juce::Font::bold));
            // Under the fader's value, clear of the pan readout.
            g.drawText(autoLabel_, fader_.getBounds().removeFromBottom(36).withHeight(12).translated(0, -2),
                       juce::Justification::centred);
        }
    }

    void resized() override {
        auto r = getLocalBounds().reduced(6);
        r.removeFromTop(4);
        name_.setBounds(r.removeFromTop(20));
        if (input_.isVisible()) {
            input_.setBounds(r.removeFromTop(18).reduced(1, 0));
            r.removeFromTop(2);
        }
        fxHeading_ = r.removeFromTop(12);
        // Plugin slots: as many as fit while leaving the fader usable; the rest are reached
        // from the track menu.
        const int slotH = 18;
        int room = std::max(2, (getHeight() - 250 - 44) / slotH);  // keeps ~80 px of fader travel
        // Sends get up to half the room when there are any (each list always shows its "+").
        const int sendRoom = sendSlots_.empty() ? 0 : std::clamp(static_cast<int>(sendSlots_.size()), 1, std::max(1, room / 2));
        room = std::max(1, room - sendRoom);
        auto layoutList = [&](auto& list, int shown) {
            for (int i = 0; i < static_cast<int>(list.size()); ++i) {
                const bool isAdd = i == static_cast<int>(list.size()) - 1;
                const bool visible = i < shown - 1 || isAdd;
                list[static_cast<size_t>(i)]->setVisible(visible);
                if (visible) list[static_cast<size_t>(i)]->setBounds(r.removeFromTop(slotH));
            }
        };
        layoutList(slots_, std::min(static_cast<int>(slots_.size()), room));
        sendHeading_ = {};
        if (!sendSlots_.empty()) {
            r.removeFromTop(2);
            sendHeading_ = r.removeFromTop(12);
            layoutList(sendSlots_, sendRoom);
        }
        r.removeFromTop(4);
        if (id_.empty()) {
            route_.setBounds(r.removeFromTop(22).reduced(2, 0));
            r.removeFromTop(2);
        }
        if (!id_.empty()) {
            route_.setBounds(r.removeFromTop(22).reduced(2, 0));
            r.removeFromTop(2);
            auto panRow = r.removeFromTop(52);
            pan_.setBounds(panRow.withSizeKeepingCentre(52, 52));
            panText_.setBounds(r.removeFromTop(14));
            auto buttons = r.removeFromBottom(26);
            mute_.setBounds(buttons.removeFromLeft(buttons.getWidth() / 2).reduced(1, 0));
            solo_.setBounds(buttons.reduced(1, 0));
            r.removeFromBottom(4);
        }
        r.removeFromTop(4);
        meter_.setBounds(r.removeFromRight(16).withTrimmedBottom(24));
        r.removeFromRight(2);
        fader_.setBounds(r);
    }

private:
    static juce::String panLabel(double pan) {
        if (std::abs(pan) < 0.005) return "C";
        return juce::String(static_cast<int>(std::lround(std::abs(pan) * 100))) + (pan < 0 ? " L" : " R");
    }

public:
    std::function<void()> onOpenAssistant;
    std::function<void(const std::string& busId)> onSendClicked;

private:
    Session& session_;
    const Theme& theme_;
    std::string id_;
    juce::Label name_, panText_;
    LearnableSlider fader_, pan_;
    juce::TextButton mute_{"M"}, solo_{"S"}, route_, input_;
    juce::Rectangle<int> fxHeading_, sendHeading_;
    Meter meter_;
    juce::Colour color_;
    juce::String autoLabel_;
    bool updating_ = false, gesture_ = false, panGesture_ = false;
    std::vector<std::unique_ptr<InsertSlot>> slots_;
    std::vector<std::unique_ptr<SendSlot>> sendSlots_;
    juce::String slotSignature_;
};

// ------------------------------------------------------------------ view

MixerView::MixerView(Session& session, const Theme& theme) : session_(session), theme_(theme) {
    viewport_.setViewedComponent(&content_, false);
    viewport_.setScrollBarsShown(false, true);
    addAndMakeVisible(viewport_);
    auto page = [this](int dir) {
        const auto pos = viewport_.getViewPosition();
        const int step = std::max(kStripWidth, viewport_.getWidth() - kStripWidth);
        viewport_.setViewPosition(std::max(0, pos.x + dir * step), pos.y);
    };
    left_.onClick = [page] { page(-1); };
    right_.onClick = [page] { page(1); };
    left_.setTooltip("Earlier channels");
    right_.setTooltip("More channels");
    addAndMakeVisible(left_);
    addAndMakeVisible(right_);
    master_ = std::make_unique<Strip>(session_, theme_, std::string());
    master_->onOpenAssistant = [this] { if (onOpenAssistant) onOpenAssistant(); };
    addAndMakeVisible(*master_);
    refresh();
    startTimerHz(30);
}

MixerView::~MixerView() { stopTimer(); }

void MixerView::refresh() {
    std::vector<std::string> ids;
    if (session_.hasProject())
        for (const auto* t : session_.project().orderedTracks()) ids.push_back(t->id);
    bool same = ids.size() == strips_.size();
    for (size_t i = 0; same && i < ids.size(); ++i) same = strips_[i]->trackId() == ids[i];
    if (!same) {  // tracks added, removed or reordered: rebuild the strips
        strips_.clear();
        for (const auto& id : ids) {
            strips_.push_back(std::make_unique<Strip>(session_, theme_, id));
            content_.addAndMakeVisible(*strips_.back());
        }
        resized();
    }
    for (auto& s : strips_) s->update();
    master_->update();
}

void MixerView::timerCallback() {
    if (!isShowing()) return;
    for (auto& s : strips_) s->pollMeter();
    master_->pollMeter();
}

void MixerView::paint(juce::Graphics& g) {
    g.setColour(theme_.background.brighter(0.04f));
    g.fillRoundedRectangle(getLocalBounds().toFloat(), 8.f);
}

void MixerView::resized() {
    auto r = getLocalBounds().reduced(6);
    master_->setBounds(r.removeFromRight(kStripWidth));
    r.removeFromRight(8);
    left_.setBounds(r.removeFromLeft(22).withSizeKeepingCentre(22, 40));
    right_.setBounds(r.removeFromRight(22).withSizeKeepingCentre(22, 40));
    viewport_.setBounds(r);
    const int h = r.getHeight() - (static_cast<int>(strips_.size()) * kStripWidth > r.getWidth() ? 10 : 0);
    content_.setSize(static_cast<int>(strips_.size()) * kStripWidth, h);
    for (size_t i = 0; i < strips_.size(); ++i)
        strips_[i]->setBounds(static_cast<int>(i) * kStripWidth, 0, kStripWidth, h);
}

// ------------------------------------------------------------------ standalone strip

ChannelStrip::ChannelStrip(Session& session, const Theme& theme) : session_(session), theme_(theme) { startTimerHz(30); }
ChannelStrip::~ChannelStrip() { stopTimer(); }

void ChannelStrip::setTrack(const std::string& trackId) {
    if (trackId != id_ || !strip_) {
        id_ = trackId;
        strip_.reset();
        if (session_.hasProject() && (id_.empty() || session_.project().findTrack(id_))) {
            strip_ = std::make_unique<MixerView::Strip>(session_, theme_, id_);
            strip_->onOpenAssistant = [this] { if (onOpenAssistant) onOpenAssistant(); };
            strip_->onSendClicked = [this](const std::string& bus) { if (onSendClicked) onSendClicked(bus); };
            addAndMakeVisible(*strip_);
            resized();
        }
    }
    update();
}

void ChannelStrip::update() {
    if (strip_) strip_->update();
}

void ChannelStrip::resized() {
    if (strip_) strip_->setBounds(getLocalBounds());
}

void ChannelStrip::timerCallback() {
    if (strip_ && isShowing()) strip_->pollMeter();
}

}  // namespace ynotapp
