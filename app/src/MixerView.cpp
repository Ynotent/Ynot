#include "MixerView.h"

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

private:
    const Theme& theme_;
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
            route_.setTooltip("Output and sends (reverb, delay, groups)");
            route_.onClick = [this] {
                const auto* t = session_.project().findTrack(id_);
                if (!t) return;
                juce::PopupMenu m;
                if (t->kind == ynot::TrackKind::Bus) {
                    m.addSectionHeader("This bus goes to the Master");
                    m.addItem("Add Ynot Reverb here", [this] {
                        session_.edit([&](ynot::Project& p) { ynot::addInsert(p, id_, ynot::makeBuiltin(ynot::kBuiltinReverb, "Ynot Reverb")); });
                    });
                    m.addItem("Add Ynot Delay here", [this] {
                        session_.edit([&](ynot::Project& p) { ynot::addInsert(p, id_, ynot::makeBuiltin(ynot::kBuiltinDelay, "Ynot Delay")); });
                    });
                } else {
                    addRoutingItems(m, session_, *t);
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
                m.addItem("Mix Assistant: master it for me...", [this] { if (onOpenAssistant) onOpenAssistant(); });
                m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(route_));
            };
            route_.setMouseClickGrabsKeyboardFocus(false);
            addAndMakeVisible(route_);
        }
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
    std::vector<SlotInfo> chain() const {
        std::vector<SlotInfo> v;
        if (id_.empty()) {
            for (const auto& fx : session_.project().masterInserts) v.push_back({fx.id, fx.name, fx.bypassed, false});
        } else if (const auto* t = session_.project().findTrack(id_)) {
            if (t->kind == ynot::TrackKind::Instrument)
                v.push_back({t->instrument ? t->instrument->id : "", t->instrument ? juce::String(t->instrument->name) : "",
                             t->instrument && t->instrument->bypassed, true});
            for (const auto& fx : t->inserts) v.push_back({fx.id, fx.name, fx.bypassed, false});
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
                return;
            }
            safe->editChain([&](auto& fx) {
                if (replaceIndex >= 0 && replaceIndex < static_cast<int>(fx.size())) fx[static_cast<size_t>(replaceIndex)] = pl;
                else fx.push_back(pl);
            });
        });
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&where));
    }

    void rebuildSlots() {
        const auto c = chain();
        juce::String sig;
        for (const auto& x : c) sig << x.pluginId << x.name << (x.bypassed ? "1" : "0") << ";";
        if (sig == slotSignature_ && !slots_.empty()) return;
        slotSignature_ = sig;
        slots_.clear();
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
                if (!safe->session_.pluginHost().openEditor(pid)) safe->slotMenu(*raw, pid, inst, idx);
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

    void slotMenu(juce::Component& where, const std::string& pid, bool instrument, int index) {
        juce::PopupMenu m;
        juce::Component::SafePointer<Strip> safe(this);
        const auto c = chain();
        bool bypassed = false;
        for (const auto& x : c)
            if (x.pluginId == pid) bypassed = x.bypassed;
        m.addItem("Open", [safe, pid] { if (safe) safe->session_.pluginHost().openEditor(pid); });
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
            name_.setText("Master", juce::dontSendNotification);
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
            if (t->kind == ynot::TrackKind::Bus) route_.setButtonText("BUS");
            else route_.setButtonText(juce::String(juce::CharPointer_UTF8("\xe2\x86\x92 ")) + outputName(session_, *t) +
                                      (t->sends.empty() ? juce::String() : " +" + juce::String(static_cast<int>(t->sends.size()))));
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
        // Plugin slots: as many as fit while leaving the fader usable; the rest are reached
        // from the track menu.
        const int slotH = 18;
        const int room = std::max(2, (getHeight() - 250) / slotH);  // keeps ~80 px of fader travel
        const int shown = std::min(static_cast<int>(slots_.size()), room);
        for (int i = 0; i < static_cast<int>(slots_.size()); ++i) {
            // Always keep the empty "add" slot visible.
            const bool isAdd = i == static_cast<int>(slots_.size()) - 1;
            const bool visible = i < shown - 1 || isAdd;
            slots_[static_cast<size_t>(i)]->setVisible(visible);
            if (visible) slots_[static_cast<size_t>(i)]->setBounds(r.removeFromTop(slotH));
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

private:
    Session& session_;
    const Theme& theme_;
    std::string id_;
    juce::Label name_, panText_;
    LearnableSlider fader_, pan_;
    juce::TextButton mute_{"M"}, solo_{"S"}, route_;
    Meter meter_;
    juce::Colour color_;
    juce::String autoLabel_;
    bool updating_ = false, gesture_ = false, panGesture_ = false;
    std::vector<std::unique_ptr<InsertSlot>> slots_;
    juce::String slotSignature_;
};

// ------------------------------------------------------------------ view

MixerView::MixerView(Session& session, const Theme& theme) : session_(session), theme_(theme) {
    viewport_.setViewedComponent(&content_, false);
    viewport_.setScrollBarsShown(false, true);
    addAndMakeVisible(viewport_);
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
    viewport_.setBounds(r);
    const int h = r.getHeight() - (static_cast<int>(strips_.size()) * kStripWidth > r.getWidth() ? 10 : 0);
    content_.setSize(static_cast<int>(strips_.size()) * kStripWidth, h);
    for (size_t i = 0; i < strips_.size(); ++i)
        strips_[i]->setBounds(static_cast<int>(i) * kStripWidth, 0, kStripWidth, h);
}

}  // namespace ynotapp
