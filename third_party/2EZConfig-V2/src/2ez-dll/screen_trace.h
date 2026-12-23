#pragma once
#include <string>

class SettingsManager;

// Diagnostic: log every screen the engine runs, with duration and exit code.
// Opt-in via the "trace_screens" game setting.
namespace ScreenTrace {
void install(SettingsManager* settings, const std::string& gameId);

// EZ2DECOMP addition (2026-09-08): the screen oracle (oracle_screen.cpp)
// rides the same hook. `entering` is 1 on entry, 0 on exit; `depth` is the
// nesting (a test menu opened from a screen runs inside it).
typedef void (*Observer)(unsigned vft, int entering, int depth);
void setObserver(Observer fn);
unsigned currentVft();   // the innermost running screen's vftable, 0 if none
}
