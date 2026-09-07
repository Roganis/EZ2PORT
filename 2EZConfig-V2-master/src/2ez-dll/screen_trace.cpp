/**
 * Screen lifecycle trace (diagnostic, opt-in via "trace_screens").
 *
 * Every screen in the engine is pumped by one driver, Obj401780::run @0x401930:
 * it initialises the screen, calls its setup slots, then loops slot 1 until the
 * screen clears its run flag, and tears down. So hooking that single function
 * yields the whole screen sequence of a play session - which screen ran, in what
 * order, for how long, and what it returned.
 *
 * That is exactly what is needed to tell "the screen never ran" from "the screen
 * ran and immediately decided it had nothing to do": the former shows no line at
 * all, the latter shows a line with a duration of a few milliseconds next to the
 * same screen taking seconds in the working case.
 *
 * The screen's identity is its vftable pointer (first dword of the object), which
 * maps directly onto the disassembly - e.g. 0x0048D3F0 is the ranking screen.
 */

#include "screen_trace.h"

#include <windows.h>
#include <mmsystem.h>
#include <cstdio>

#include "hooks.h"
#include "logger.h"
#include "settings.h"

namespace {

// Obj401780::run(KProfile *) - __thiscall, returns the screen's exit code.
typedef int (__attribute__((thiscall)) *PFN_Run)(void* screen, void* profile);
PFN_Run g_origRun = nullptr;

/*  The engine's player counter @0x418310 - walks the active-player list and
    returns its length. Every 1P-vs-2P decision in the game keys off it, so
    logging it beside each screen removes any doubt about what a session was. */
typedef int (*PFN_PlayerCount)(void);
PFN_PlayerCount g_playerCount = nullptr;

uintptr_t g_base = 0;
int       g_depth = 0;

// EZ2DECOMP addition (2026-09-08): the screen oracle listens to the same
// hook - a screen stack so the current screen survives a nested one.
ScreenTrace::Observer g_observer = nullptr;
unsigned g_stack[16];

// Names for the screens we have identified, so the log reads in English.
const char* screenName(unsigned vft) {
    switch (vft) {
        case 0x0048D3F0: return "Ranking";
        case 0x0048D40C: return "FirstRound";
        case 0x0048D348: return "Round";
        case 0x0048D310: return "TestMenu";
        case 0x0048D428: return "Continue";
        case 0x0048D3D4: return "Attract";
        case 0x0048D444: return "ModeIntro";
        default:         return "";
    }
}

int __attribute__((thiscall)) HookedRun(void* screen, void* profile) {
    const unsigned vft = screen ? *reinterpret_cast<unsigned*>(screen) : 0;
    const DWORD t0 = timeGetTime();
    const int depth = g_depth++;
    if (depth < 16) g_stack[depth] = vft;
    if (g_observer) g_observer(vft, 1, depth);

    char buf[192];
    _snprintf(buf, sizeof(buf), "[Screen] %*s> enter vft=0x%08X %s players=%d",
              depth * 2, "", vft, screenName(vft),
              g_playerCount ? g_playerCount() : -1);
    buf[sizeof(buf) - 1] = 0;
    Logger::info(buf);

    const int rc = g_origRun(screen, profile);

    --g_depth;
    if (g_observer) g_observer(vft, 0, depth);
    _snprintf(buf, sizeof(buf), "[Screen] %*s< exit  vft=0x%08X %s  rc=%d  %lu ms",
              depth * 2, "", vft, screenName(vft), rc,
              static_cast<unsigned long>(timeGetTime() - t0));
    buf[sizeof(buf) - 1] = 0;
    Logger::info(buf);

    return rc;
}

}  // namespace

namespace ScreenTrace {

void setObserver(Observer fn) { g_observer = fn; }

unsigned currentVft() {
    return g_depth > 0 && g_depth <= 16 ? g_stack[g_depth - 1] : 0;
}

void install(SettingsManager* settings, const std::string& gameId) {
    if (!settings) return;
    // EZ2DECOMP: the screen oracle needs this hook whether or not the log
    // wants the lifecycle lines.
    if (!settings->gameSettings().value("trace_screens", false) &&
        !settings->gameSettings().value("oracle_screen", false)) {
        return;
    }
    if (gameId != "ez2ac_fn_ex") {
        Logger::warn("[Screen] no offsets for '" + gameId + "', trace disabled");
        return;
    }

    g_base = reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
    if (!g_base) return;

    if (!hook_create(reinterpret_cast<void*>(g_base + 0x1930),   // Obj401780::run
                     reinterpret_cast<void*>(&HookedRun),
                     reinterpret_cast<void**>(&g_origRun))) {
        Logger::error("[Screen] hook on the screen driver failed");
        return;
    }
    g_playerCount = reinterpret_cast<PFN_PlayerCount>(g_base + 0x18310);
    Logger::info("[Screen] lifecycle trace armed");
}

}  // namespace ScreenTrace
