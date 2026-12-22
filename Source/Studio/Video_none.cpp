// Canopy Keys - platforms without a camera studio yet.
// Copyright (c) 2026 John Carl Tagbor (Tagbor Audio). MIT License.

#include "Video.h"
#if ! (JUCE_MAC || JUCE_WINDOWS)
namespace canopy
{
// CANOPY_STUDIO_PREVIEW=1 shows the tab anyway, for looking at its layout.
bool Camera::supported() { return juce::SystemStats::getEnvironmentVariable ("CANOPY_STUDIO_PREVIEW", {}).isNotEmpty(); }
juce::Array<CameraInfo> Camera::list() { return {}; }
void Camera::askPermission (std::function<void (bool)> done) { done (supported()); }
std::unique_ptr<Camera> Camera::open (const juce::String&, FrameFn, juce::String& error) { error = "Cameras aren't supported on this device yet."; return {}; }
std::unique_ptr<VideoWriter> VideoWriter::create (const juce::File&, int, int, int, int, juce::String& error) { error = "Video isn't supported on this device yet."; return {}; }
} // namespace canopy
#endif
