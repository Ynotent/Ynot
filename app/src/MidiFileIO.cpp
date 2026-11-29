#include "MidiFileIO.h"

#include <cmath>

namespace ynotapp {

bool isMidiFile(const juce::File& f) {
    const auto e = f.getFileExtension().toLowerCase();
    return e == ".mid" || e == ".midi" || e == ".smf";
}

std::vector<ynot::MidiPart> readMidiFile(const juce::File& f, double& bpm, juce::String& error) {
    bpm = 0;
    std::vector<ynot::MidiPart> parts;
    juce::FileInputStream in(f);
    juce::MidiFile mf;
    if (!in.openedOk() || !mf.readFrom(in)) {
        error = "Couldn't read " + f.getFileName() + " as a MIDI file.";
        return parts;
    }
    const short fmt = mf.getTimeFormat();
    if (fmt <= 0) {  // SMPTE timing: convert through seconds at 120 BPM
        mf.convertTimestampTicksToSeconds();
    }
    const double toTicks = fmt > 0 ? static_cast<double>(ynot::kTicksPerQuarter) / fmt : ynot::kTicksPerQuarter * 2.0;
    for (int t = 0; t < mf.getNumTracks(); ++t) {
        juce::MidiMessageSequence seq(*mf.getTrack(t));
        seq.updateMatchedPairs();
        ynot::MidiPart part;
        for (int i = 0; i < seq.getNumEvents(); ++i) {
            const auto* ev = seq.getEventPointer(i);
            const auto& m = ev->message;
            const auto tick = static_cast<int64_t>(std::llround(m.getTimeStamp() * toTicks));
            if (m.isTrackNameEvent() && part.name.empty()) part.name = m.getTextFromTextMetaEvent().toStdString();
            if (m.isTempoMetaEvent() && bpm == 0) bpm = 60.0 / std::max(1e-6, m.getTempoSecondsPerQuarterNote());
            if (m.isNoteOn()) {
                int64_t len = ynot::kTicksPerQuarter / 4;
                if (ev->noteOffObject) len = std::max<int64_t>(1, static_cast<int64_t>(std::llround(ev->noteOffObject->message.getTimeStamp() * toTicks)) - tick);
                part.notes.push_back({tick, len, m.getNoteNumber(), m.getVelocity()});
            }
        }
        if (part.notes.empty()) continue;
        // Start the region at the bar of its first note (keeps where things fall in the bar).
        if (part.name.empty()) part.name = f.getFileNameWithoutExtension().toStdString() + (mf.getNumTracks() > 2 ? " " + std::to_string(t + 1) : "");
        parts.push_back(std::move(part));
    }
    if (parts.empty()) error = f.getFileName() + " has no notes.";
    return parts;
}

bool writeMidiFile(const ynot::MidiClip& clip, double bpm, const juce::File& out) {
    juce::MidiMessageSequence seq;
    seq.addEvent(juce::MidiMessage::tempoMetaEvent(static_cast<int>(60000000.0 / std::max(1.0, bpm))), 0);
    for (const auto& n : clip.notes) {
        seq.addEvent(juce::MidiMessage::noteOn(1, n.pitch, static_cast<juce::uint8>(std::clamp(n.velocity, 1, 127))), static_cast<double>(n.tick));
        seq.addEvent(juce::MidiMessage::noteOff(1, n.pitch), static_cast<double>(n.tick + n.lengthTick));
    }
    seq.updateMatchedPairs();
    juce::MidiFile mf;
    mf.setTicksPerQuarterNote(static_cast<int>(ynot::kTicksPerQuarter));
    mf.addTrack(seq);
    out.deleteFile();
    juce::FileOutputStream os(out);
    return os.openedOk() && mf.writeTo(os);
}

}  // namespace ynotapp
