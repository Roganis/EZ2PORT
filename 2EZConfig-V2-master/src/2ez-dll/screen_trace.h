#pragma once
#include <string>

class SettingsManager;

// Diagnostic: log every screen the engine runs, with duration and exit code.
// Opt-in via the "trace_screens" game setting.
namespace ScreenTrace {
void install(SettingsManager* settings, const std::string& gameId);
}
