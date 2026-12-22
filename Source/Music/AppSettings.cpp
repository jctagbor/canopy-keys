// Canopy Keys - settings that belong to this computer rather than to a session or DAW project.
// Copyright (c) 2026 John Carl Tagbor (Tagbor Audio). MIT License.

#include "AppSettings.h"

namespace canopy
{
juce::File appDataFolder()
{
    const auto base = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
   #if JUCE_ANDROID || JUCE_IOS
    return base;
   #elif JUCE_MAC
    return base.getChildFile ("Application Support/Canopy Keys");
   #else
    return base.getChildFile ("Tagbor Audio/Canopy Keys");
   #endif
}

juce::PropertiesFile& appSettings()
{
    static juce::PropertiesFile file (appDataFolder().getChildFile ("settings.xml"), []
    {
        juce::PropertiesFile::Options o;
        o.millisecondsBeforeSaving = 500;
        return o;
    }());
    return file;
}
} // namespace canopy
