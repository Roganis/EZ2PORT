#pragma once
#include <cstdint>
#include <string>

class SettingsManager;

// Instant keysound: fire a lane's keysound from the ~1 kHz input poll thread the
// moment a button edge is seen, instead of waiting for the game's next frame to
// notice the press. Removes 0-16.7 ms (mean ~8 ms) of frame-quantisation from the
// press -> sound path. Judgement, visuals and frame pacing are untouched.
namespace InstantKeysound {

// Patch the game's keysound-trigger vtable slot. Call AFTER the early patches
// have run (the image must be decrypted). No-op unless enabled in settings and
// the game id is supported.
void install(SettingsManager* settings, const std::string& gameId);

// Called from the DJ input poll thread on a button PRESS edge (DJButton value).
// Cheap and safe to call when disabled/uncalibrated.
void onButtonEdge(int djButton);

}  // namespace InstantKeysound
