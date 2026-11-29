// Draws the generative visualizer scenes (ynot/visual_scenes.hpp): Aurora Particles, Silk
// Ribbons, Tunnel, Hyperspace, Halo, Liquid Waves. Stateless: everything comes from the frame's
// features and the sync drive, so export frames can be drawn in any order (and in parallel).
#pragma once

#include <juce_graphics/juce_graphics.h>

#include <array>

#include "ynot/visual_scenes.hpp"

namespace ynotapp {

using SceneColours = std::array<juce::Colour, 3>;
SceneColours sceneColours(const std::array<uint32_t, 3>& rgb);

// Fills `area` with the scene (including its own dark background).
void drawScene(juce::Graphics& g, juce::Rectangle<float> area, ynot::VisualScene scene, const ynot::VisualFrame& f,
               const ynot::SceneDrive& d, const SceneColours& colours, float alpha = 1.f);

}  // namespace ynotapp
