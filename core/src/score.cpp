#include "ynot/score.hpp"

#include <algorithm>
#include <map>

namespace ynot {

namespace {
constexpr int64_t kSixteenth = kTicksPerQuarter / 4;

// Note values that can be written in one symbol, longest first: {sixteenths, value, dotted}.
struct Written { int len, value; bool dotted; };
constexpr Written kValues[] = {{16, 1, false}, {12, 2, true}, {8, 2, false}, {6, 4, true}, {4, 4, false},
                               {3, 8, true},   {2, 8, false}, {1, 16, false}};

// Splits a span inside one bar into written values, each starting where it should.
std::vector<Written> split(int len) {
    std::vector<Written> out;
    while (len > 0) {
        for (const auto& w : kValues)
            if (w.len <= len) {
                out.push_back(w);
                len -= w.len;
                break;
            }
    }
    return out;
}
}  // namespace

bool keyUsesFlats(int tonic, bool minor) {
    // Major keys with flats: F Bb Eb Ab Db Gb; minor: D G C F Bb Eb.
    const int t = ((tonic % 12) + 12) % 12;
    if (!minor) return t == 5 || t == 10 || t == 3 || t == 8 || t == 1 || t == 6;
    return t == 2 || t == 7 || t == 0 || t == 5 || t == 10 || t == 3;
}

ScoreNote spellPitch(int pitch, bool flats) {
    static const int sharpLetter[12] = {0, 0, 1, 1, 2, 3, 3, 4, 4, 5, 5, 6};
    static const int flatLetter[12] = {0, 1, 1, 2, 2, 3, 4, 4, 5, 5, 6, 6};
    static const bool black[12] = {false, true, false, true, false, false, true, false, true, false, true, false};
    ScoreNote n;
    n.pitch = pitch;
    const int pc = ((pitch % 12) + 12) % 12, octave = pitch / 12 - 1;  // MIDI 60 = C4
    n.step = (octave + 1) * 7 + (flats ? flatLetter[pc] : sharpLetter[pc]);
    n.accidental = black[pc] ? (flats ? -1 : 1) : 0;
    return n;
}

std::vector<ScoreBar> layoutScore(const MidiClip& clip, const Project& p, bool flats) {
    std::vector<ScoreBar> bars;
    const int barLen = static_cast<int>(std::max<int64_t>(1, p.barTicks() / kSixteenth));
    const int64_t total16 = std::max<int64_t>(barLen, (clip.lengthTick + kSixteenth - 1) / kSixteenth);
    const int barCount = static_cast<int>((total16 + barLen - 1) / barLen);
    for (int b = 0; b < barCount; ++b) {
        ScoreBar bar;
        bar.startTick = static_cast<int64_t>(b) * barLen * kSixteenth;
        bar.sixteenths = barLen;
        bars.push_back(bar);
    }
    // Quantized notes per staff: start -> (end, notes) chords.
    struct Chord { int64_t end = 0; std::vector<int> pitches; int velocity = 0; };
    for (int staff = 0; staff < 2; ++staff) {
        std::map<int64_t, Chord> chords;  // in sixteenths
        for (const auto& n : clip.notes) {
            if (n.tick < 0 || n.tick >= clip.lengthTick) continue;
            const bool treble = n.pitch >= 60;
            if ((staff == 0) != treble) continue;
            const int64_t s = (n.tick + kSixteenth / 2) / kSixteenth;
            const int64_t e = std::max(s + 1, (std::min(n.tick + n.lengthTick, clip.lengthTick) + kSixteenth / 2) / kSixteenth);
            auto& c = chords[s];
            c.end = std::max(c.end, std::min<int64_t>(e, total16));
            c.velocity = std::max(c.velocity, n.velocity);
            if (std::find(c.pitches.begin(), c.pitches.end(), n.pitch) == c.pitches.end()) c.pitches.push_back(n.pitch);
        }
        // One voice per staff: a chord lasts until it ends or the next one starts.
        std::vector<std::pair<int64_t, Chord>> seq(chords.begin(), chords.end());
        for (size_t i = 0; i + 1 < seq.size(); ++i) seq[i].second.end = std::min(seq[i].second.end, seq[i + 1].first);
        // Walk the timeline: chords and the rests between them, cut at bar lines.
        auto emit = [&](int64_t from, int64_t to, const Chord* c) {
            while (from < to) {
                const int b = static_cast<int>(from / barLen);
                if (b >= barCount) break;
                const int64_t barEnd = static_cast<int64_t>(b + 1) * barLen;
                const int64_t segEnd = std::min(to, barEnd);
                int64_t at = from;
                const auto parts = split(static_cast<int>(segEnd - from));
                for (size_t k = 0; k < parts.size(); ++k) {
                    ScoreEvent ev;
                    ev.tick = at * kSixteenth;
                    ev.sixteenths = parts[k].len;
                    ev.value = parts[k].value;
                    ev.dotted = parts[k].dotted;
                    ev.rest = c == nullptr;
                    if (c) {
                        ev.velocity = c->velocity;
                        auto ps = c->pitches;
                        std::sort(ps.begin(), ps.end());
                        for (int pitch : ps) ev.notes.push_back(spellPitch(pitch, flats));
                        ev.tiedToNext = k + 1 < parts.size() || segEnd < to;
                    }
                    (staff == 0 ? bars[static_cast<size_t>(b)].treble : bars[static_cast<size_t>(b)].bass).push_back(ev);
                    at += parts[k].len;
                }
                from = segEnd;
            }
        };
        int64_t pos = 0;
        for (const auto& [start, c] : seq) {
            if (start > pos) emit(pos, start, nullptr);
            emit(start, c.end, &c);
            pos = std::max(pos, c.end);
        }
        if (pos < static_cast<int64_t>(barCount) * barLen) emit(pos, static_cast<int64_t>(barCount) * barLen, nullptr);
    }
    // A bar that is all rest shows one whole-bar rest.
    for (auto& bar : bars)
        for (auto* staff : {&bar.treble, &bar.bass}) {
            const bool allRest = std::all_of(staff->begin(), staff->end(), [](const ScoreEvent& e) { return e.rest; });
            if (allRest) {
                ScoreEvent r;
                r.tick = bar.startTick;
                r.sixteenths = bar.sixteenths;
                r.value = 1;
                staff->assign(1, r);
            }
        }
    return bars;
}

}  // namespace ynot
