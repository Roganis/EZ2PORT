#pragma once
#include <string>

class SettingsManager;

// Late input sampling: idle at the START of each frame so the game samples input
// as late as possible before rendering, cutting input->photon latency without
// changing the frame rate. See documentation/late-input-sampling.md.
namespace FramePacing {

// Hook the frame-end/present choke point. Call after the early patches (image
// must be decrypted). No-op unless enabled in settings and the build is known.
void install(SettingsManager* settings, const std::string& gameId);

}  // namespace FramePacing
