#include <cmath>

#include "test.hpp"
#include "ynot/loop_library.hpp"

using namespace ynot;

TEST("loop library: tempo, key and kind from common loop file names") {
    auto a = parseLoopName("/Users/me/Loops/Dusty Keys 92bpm Am.wav");
    CHECK(a.name == "Dusty Keys 92bpm Am");
    CHECK(a.bpm == 92);
    CHECK(a.key == "A minor");
    CHECK(a.category == "Keys");
    auto b = parseLoopName("trap_hat_140_F#m.wav");
    CHECK(b.bpm == 140 && b.key == "F# minor" && b.category == "Drums");
    auto c = parseLoopName("Bass Loop - 120 BPM - C.aif");
    CHECK(c.bpm == 120 && c.key == "C major" && c.category == "Bass");
    auto d = parseLoopName("a nice riser.wav");
    CHECK(d.bpm == 0 && d.key.empty() && d.category == "FX");
    auto e = parseLoopName("Lofi Vox Chop Ebmaj 85 bpm.flac");
    CHECK(e.bpm == 85 && e.key == "Eb major" && e.category == "Vocals");
    auto f = parseLoopName("Pad 2.wav");  // "2" isn't a tempo
    CHECK(f.bpm == 0 && f.category == "Synth");
    CHECK(isLoopFileName("x.AIFF") && isLoopFileName("y.m4a") && !isLoopFileName("notes.txt"));
}

TEST("loop library: tempo from length, bars, filtering, and the stretch to the song's tempo") {
    CHECK(std::abs(bpmFromLength(8.0) - 120) < 0.01);       // 4 bars at 120
    CHECK(std::abs(bpmFromLength(60.0 / 90 * 16) - 90) < 0.01);
    CHECK(bpmFromLength(0.1) == 0);
    LoopInfo l = parseLoopName("Funk Guitar.wav");
    l.seconds = 8.0;
    completeLoopInfo(l);
    CHECK(l.bpm == 120 && l.bars == 4 && l.category == "Guitar");
    LoopInfo t = parseLoopName("Beat 90 bpm.wav");
    t.seconds = 60.0 / 90 * 8;  // 2 bars
    completeLoopInfo(t);
    CHECK(t.bars == 2);
    std::vector<LoopInfo> all{l, t, parseLoopName("Dusty Keys 92bpm Am.wav")};
    CHECK(filterLoops(all, "", "All").size() == 3);
    CHECK(filterLoops(all, "", "Drums").size() == 1);
    CHECK(filterLoops(all, "dusty minor", "").size() == 1);
    CHECK(filterLoops(all, "92", "").size() == 1);
    CHECK(filterLoops(all, "nothing", "").empty());
    CHECK(std::abs(loopStretchRatio(90, 120) - 0.75) < 1e-9);  // faster song: shorter loop
    CHECK(loopStretchRatio(0, 120) == 1.0);
    CHECK(loopCategories().front() == "All");
}
