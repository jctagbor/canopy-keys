// Canopy Keys - settings that belong to this computer rather than to a session or DAW project.
// Copyright (c) 2026 John Carl Tagbor (Tagbor Audio). MIT License.

#pragma once
#include <JuceHeader.h>

namespace canopy
{
juce::PropertiesFile& appSettings();
juce::File appDataFolder();      // for things like speech models
} // namespace canopy
