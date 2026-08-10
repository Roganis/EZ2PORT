/**
 * Late input sampling ("sleep first, sample last").
 *
 * THE PROBLEM
 *   The engine's frame is: sample input -> update -> draw -> present, and the
 *   present blocks on vblank. So the loop naturally runs
 *
 *       vblank -> sample input immediately -> render (~2-3 ms, the game is light)
 *              -> idle ~14 ms inside the present -> scan out
 *
 *   The frame that reaches the panel was built from input read at the START of a
 *   16.7 ms window. Input is therefore ~17 ms stale by the time you see the
 *   result, and most of the frame is spent idling with it.
 *
 * THE FIX
 *   Move the idle from the END of the frame to the BEGINNING. If the frame's work
 *   takes W and the refresh period is B, sleeping (B - W - margin) right after the
 *   vblank means input is sampled with just enough time left to render before the
 *   next deadline. The frame lands on exactly the same vblank as before - the
 *   frame rate does not change, nothing is skipped - but it carries input that is
 *   only a few ms old instead of a full period.
 *
 *   Hook point: KGraphics::endFrame, the tail of every screen's frame (it ends
 *   EndScene and tail-jumps into the presenting Flip/Blt). Sleeping after the
 *   original returns puts the idle exactly between the vblank and the next
 *   frame's input sampling.
 *
 * WHY IT IS ADAPTIVE
 *   Sleeping too long means the render misses its vblank, and a missed vblank
 *   costs a whole extra period of latency - worse than doing nothing. So the
 *   sleep is sized from the SLOWEST recent frame rather than the average, keeps a
 *   configurable margin, watches for missed deadlines, and backs off when it sees
 *   one. It only starts pacing after it has watched enough frames to know both
 *   the refresh period and the work time.
 *
 * ADDRESSES are for EZ2AC FINAL EX (game id "ez2ac_fn_ex"), image base 0x400000.
 */

#include "frame_pacing.h"

#include <windows.h>
#include <string>

#include "hooks.h"
#include "logger.h"
#include "settings.h"

namespace {

// ---------------------------------------------------------------- build table

struct BuildOffsets {
    const char* gameId;
    uintptr_t   endFrameRva;   // KGraphics::endFrame - EndScene + tail-jump to present
};

// KGraphics::endFrame @0x00405E30 (tail-jumps to the present @0x00405D80).
const BuildOffsets kBuilds[] = {
    { "ez2ac_fn_ex", 0x5E30 },
};

// ------------------------------------------------------------------ constants

constexpr int    kWorkHistory   = 16;    // frames of work time we size the sleep from
constexpr int    kPeriodHistory = 32;    // frames of vblank period we infer the refresh from
constexpr int    kWarmupFrames  = 60;    // watch before pacing, so the estimates are real
constexpr double kSpinMs        = 0.6;   // final approach is a spin, timers are not exact
constexpr double kMinBudgetMs   = 4.0;   // sanity clamp on the inferred refresh period
constexpr double kMaxBudgetMs   = 34.0;
constexpr double kMissFactor    = 1.4;   // period beyond this * budget = a missed vblank
constexpr double kStallFactor   = 2.5;   // beyond this it is a stall, not our doing
constexpr double kMissPenaltyMs = 1.0;   // added to the margin on every miss
constexpr double kMaxPenaltyMs  = 6.0;
constexpr double kPenaltyDecay  = 0.02;  // bled off per clean frame
constexpr long   kStatsEvery    = 1800;  // ~30 s at 60 Hz
constexpr double kMaxSleepFrac  = 0.80;  // hard cap: never sleep most of a frame
constexpr double kPaceFloorMs   = 8.0;   // below ~125 Hz of headroom, don't bother
constexpr double kShortFrac     = 0.60;  // a period below this * budget is a sub-frame call
constexpr int    kShortLimit    = 8;     // this many of 32 => we are called >1x per frame

// -------------------------------------------------------------- hook plumbing

typedef int (__attribute__((thiscall)) *PFN_EndFrame)(void* graphics);

PFN_EndFrame g_origEndFrame = nullptr;
bool         g_enabled = false;
double       g_marginMs = 2.0;

LARGE_INTEGER g_qpf = {};
HANDLE        g_timer = nullptr;

double g_work[kWorkHistory] = {};
int    g_workCount = 0, g_workIdx = 0;
double g_period[kPeriodHistory] = {};
int    g_periodCount = 0, g_periodIdx = 0;

double g_prevReturn = 0.0;   // when we handed control back = frame start
double g_prevVblank = 0.0;
double g_penaltyMs = 0.0;
bool   g_skipNext = false;
long   g_frames = 0, g_misses = 0;
double g_sleepAccum = 0.0;
double g_overrideBudgetMs = 0.0;  // late_input_budget_ms, 0 = auto
double g_lastBudget = 0.0;
long   g_pacingFrom = 0;          // frame number pacing may resume at
double g_lastChangeLog = 0.0;     // rate limit: logging is file I/O on the frame thread
bool   g_multiCall = false;       // hook fires more than once per displayed frame

inline double nowMs() {
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return static_cast<double>(c.QuadPart) * 1000.0 / static_cast<double>(g_qpf.QuadPart);
}

// Slowest recent frame: the sleep has to leave room for a bad frame, not a typical
// one, or every slow frame becomes a missed vblank.
double worstWork() {
    double worst = 0.0;
    for (int i = 0; i < g_workCount; ++i) {
        if (g_work[i] > worst) worst = g_work[i];
    }
    return worst;
}

// The refresh period, as a LOW PERCENTILE of recent intervals.
//
// The minimum looks like the obvious choice - a missed vblank shows up as a
// multiple of the refresh, so the smallest sample should be the refresh itself -
// but it is far too fragile in practice: one anomalously short interval (a screen
// transition, a loading burst, a swapchain rebuild - all of which present without
// waiting) drags the estimate down and starves the sleep for the next 32 frames.
// Observed in the field: the estimate collapsing from 15 ms to 5 ms mid-session.
//
// The 20th percentile keeps the conservative bias we want - underestimating the
// budget only costs a little latency, overestimating costs missed frames - while
// tolerating up to a fifth of the window being garbage.
// Returns 0 when there is not enough history to have an opinion. It must NOT
// invent a default: a synthetic value here reads as a real timing change to the
// caller, which resets the history, which brings us back here - an oscillation
// that logs every frame and whose log I/O then causes the missed frames it is
// supposedly detecting. (Observed in the field as 34 <-> 17 ms, forever.)
double budgetMs() {
    if (g_periodCount == 0) return 0.0;

    double sorted[kPeriodHistory];
    for (int i = 0; i < g_periodCount; ++i) sorted[i] = g_period[i];
    for (int i = 1; i < g_periodCount; ++i) {          // insertion sort, n <= 32
        double v = sorted[i];
        int j = i - 1;
        while (j >= 0 && sorted[j] > v) { sorted[j + 1] = sorted[j]; --j; }
        sorted[j + 1] = v;
    }

    double best = (g_overrideBudgetMs > 0.0) ? g_overrideBudgetMs
                                             : sorted[g_periodCount / 5];
    if (best < kMinBudgetMs) best = kMinBudgetMs;
    if (best > kMaxBudgetMs) best = kMaxBudgetMs;
    return best;
}

void preciseSleep(double ms) {
    if (ms <= 0.05) return;

    const double target = nowMs() + ms;
    const double coarse = ms - kSpinMs;

    if (coarse > 0.5) {
        bool slept = false;
        if (g_timer) {
            LARGE_INTEGER due;   // negative = relative, in 100 ns units
            due.QuadPart = -static_cast<LONGLONG>(coarse * 10000.0);
            if (SetWaitableTimer(g_timer, &due, 0, nullptr, nullptr, FALSE)) {
                WaitForSingleObject(g_timer, static_cast<DWORD>(coarse) + 5);
                slept = true;
            }
        }
        if (!slept) {
            Sleep(static_cast<DWORD>(coarse));   // timeBeginPeriod(1) is already set
        }
    }

    // Timers overshoot and undershoot; close the last fraction of a ms by spinning.
    while (nowMs() < target) {
        YieldProcessor();
    }
}

int __attribute__((thiscall)) HookedEndFrame(void* graphics) {
    const double entry = nowMs();

    // Work done by the frame we are ending, measured from when we released it.
    if (g_prevReturn > 0.0) {
        const double work = entry - g_prevReturn;
        if (work >= 0.0 && work < kMaxBudgetMs * 4.0) {
            g_work[g_workIdx] = work;
            g_workIdx = (g_workIdx + 1) % kWorkHistory;
            if (g_workCount < kWorkHistory) ++g_workCount;
        }
    }

    // EndScene + the presenting Flip/Blt; returns at the vblank.
    const int result = g_origEndFrame(graphics);

    const double vblank = nowMs();
    ++g_frames;

    double sleepMs = 0.0;
    if (g_prevVblank > 0.0) {
        const double period = vblank - g_prevVblank;
        const double budget = budgetMs();

        if (period > 0.0 && period < kMaxBudgetMs * 4.0) {
            g_period[g_periodIdx] = period;
            g_periodIdx = (g_periodIdx + 1) % kPeriodHistory;
            if (g_periodCount < kPeriodHistory) ++g_periodCount;
        }

        // A late frame costs a whole period of latency - much worse than the few ms
        // the sleep buys - so treat it as a hard signal and give ground immediately.
        //  A period several times the budget is a STALL - a load, a screen change,
        //  a swapchain rebuild - not a vblank we missed by sleeping too long. Those
        //  are not ours to avoid, and counting them drove the penalty to its cap
        //  and starved the sleep (12.8 ms -> 3.6 ms across a session with menus).
        //  Only a period consistent with missing ONE refresh is our fault.
        const bool stall = budget > 0.0 && period > budget * kStallFactor;

        if (g_periodCount >= kPeriodHistory && budget > 0.0 && !stall &&
            period > budget * kMissFactor) {
            ++g_misses;
            g_penaltyMs += kMissPenaltyMs;
            if (g_penaltyMs > kMaxPenaltyMs) g_penaltyMs = kMaxPenaltyMs;
            g_skipNext = true;
        } else if (g_penaltyMs > 0.0) {
            g_penaltyMs -= kPenaltyDecay;
            if (g_penaltyMs < 0.0) g_penaltyMs = 0.0;
        }

        // A real change of display mode (or of what the present is doing) makes
        // every stored estimate meaningless. Stop pacing and re-watch rather than
        // aim at a deadline that no longer exists.
        //
        // Only judged on a FULL window, and comparing against a baseline that is
        // cleared by the reset: a partially-filled ring gives a meaningless
        // estimate, and acting on it re-triggers this branch forever.
        const bool haveWindow = g_periodCount >= kPeriodHistory;

        if (haveWindow && g_lastBudget > 0.0 &&
            (budget > g_lastBudget * 1.25 || budget < g_lastBudget * 0.75)) {
            const double was = g_lastBudget;
            g_periodCount = g_periodIdx = 0;
            g_workCount = g_workIdx = 0;
            g_penaltyMs = 0.0;
            g_lastBudget = 0.0;             // no baseline until a full window again
            g_pacingFrom = g_frames + kWarmupFrames;

            // Rate-limited: this log is synchronous file I/O, and once per frame is
            // enough on its own to miss vblanks.
            if (vblank - g_lastChangeLog > 2000.0) {
                g_lastChangeLog = vblank;
                char buf[128];
                wsprintfA(buf, "[FramePacing] timing changed (%d.%02d -> %d.%02d ms), re-measuring",
                          static_cast<int>(was), static_cast<int>(was * 100) % 100,
                          static_cast<int>(budget), static_cast<int>(budget * 100) % 100);
                Logger::info(buf);
            }
        } else if (haveWindow) {
            g_lastBudget = budget;
        }

        //  SAFETY: the whole scheme assumes this hook fires exactly once per
        //  displayed frame, so that one sleep == one frame of idle. If the engine
        //  calls it several times per frame, each call sleeps and we overshoot the
        //  vblank every time - which costs latency instead of saving it, and shows
        //  up as a work time of ~0 (back-to-back calls) plus a high miss count.
        //  Detect it from the period distribution and stand down rather than fight.
        if (!g_multiCall && g_periodCount >= kPeriodHistory && budget > 0.0) {
            int shortCount = 0;
            for (int i = 0; i < g_periodCount; ++i) {
                if (g_period[i] < budget * kShortFrac) ++shortCount;
            }
            if (shortCount >= kShortLimit) {
                g_multiCall = true;
                Logger::warn("[FramePacing] the frame hook fires more than once per "
                             "displayed frame - pacing disabled (no latency change)");
            }
        }

        const bool ready = !g_multiCall &&
                           g_frames > kWarmupFrames &&
                           g_frames >= g_pacingFrom &&
                           g_workCount >= kWorkHistory &&
                           g_periodCount >= kPeriodHistory &&
                           budget >= kPaceFloorMs;

        if (ready && !g_skipNext) {
            sleepMs = budget - worstWork() - g_marginMs - g_penaltyMs;
            // Never give away most of the frame: if the numbers ever say we can,
            // something is mismeasured, and a missed vblank costs more than the
            // extra millisecond would have saved.
            const double cap = budget * kMaxSleepFrac;
            if (sleepMs > cap) sleepMs = cap;
            if (sleepMs < 0.0) sleepMs = 0.0;
        } else {
            g_skipNext = false;
        }
    }
    g_prevVblank = vblank;

    if (sleepMs > 0.0) {
        preciseSleep(sleepMs);
        g_sleepAccum += sleepMs;
    }

    if (g_frames % kStatsEvery == 0) {
        int nShort = 0, nNormal = 0, nLong = 0;
        for (int i = 0; i < g_periodCount; ++i) {
            const double b = budgetMs();
            if (g_period[i] < b * kShortFrac)      ++nShort;
            else if (g_period[i] > b * kMissFactor) ++nLong;
            else                                    ++nNormal;
        }
        char pd[160];
        wsprintfA(pd, "[FramePacing] period mix of last %d: short=%d normal=%d long=%d%s",
                  g_periodCount, nShort, nNormal, nLong,
                  g_multiCall ? " (pacing OFF: multi-call)" : "");
        Logger::info(pd);
    }

    if (g_frames % kStatsEvery == 0) {
        char buf[192];
        wsprintfA(buf,
                  "[FramePacing] %ld frames, avg sleep %d.%02d ms, worst work %d.%02d ms, "
                  "budget %d.%02d ms, misses %ld",
                  g_frames,
                  static_cast<int>(g_sleepAccum / kStatsEvery),
                  static_cast<int>(g_sleepAccum / kStatsEvery * 100) % 100,
                  static_cast<int>(worstWork()),
                  static_cast<int>(worstWork() * 100) % 100,
                  static_cast<int>(budgetMs()),
                  static_cast<int>(budgetMs() * 100) % 100,
                  g_misses);
        Logger::info(buf);
        g_sleepAccum = 0.0;
    }

    g_prevReturn = nowMs();
    return result;
}

void createTimer() {
    // High-resolution waitable timers are Win10 1803+; the project still targets
    // XP SP3, so resolve dynamically and fall back twice.
    typedef HANDLE (WINAPI *PFN_CreateWaitableTimerExW)(LPSECURITY_ATTRIBUTES, LPCWSTR,
                                                        DWORD, DWORD);
    const DWORD kHighRes = 0x00000002;   // CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
    const DWORD kTimerAllAccess = 0x1F0003;

    HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
    if (k32) {
        PFN_CreateWaitableTimerExW createEx = reinterpret_cast<PFN_CreateWaitableTimerExW>(
            reinterpret_cast<void*>(GetProcAddress(k32, "CreateWaitableTimerExW")));
        if (createEx) {
            g_timer = createEx(nullptr, nullptr, kHighRes, kTimerAllAccess);
        }
    }
    if (!g_timer) {
        g_timer = CreateWaitableTimerW(nullptr, FALSE, nullptr);
    }
    Logger::info(g_timer ? "[FramePacing] waitable timer ready"
                         : "[FramePacing] no waitable timer, using Sleep + spin");
}

}  // namespace

namespace FramePacing {

void install(SettingsManager* settings, const std::string& gameId) {
    if (!settings || !settings->gameSettings().value("late_input_sampling", false)) {
        return;
    }

    const BuildOffsets* build = nullptr;
    for (const auto& b : kBuilds) {
        if (gameId == b.gameId) { build = &b; break; }
    }
    if (!build) {
        Logger::warn("[FramePacing] no offsets for game id '" + gameId + "', disabled");
        return;
    }

    if (!QueryPerformanceFrequency(&g_qpf) || g_qpf.QuadPart == 0) {
        Logger::error("[FramePacing] no performance counter, disabled");
        return;
    }

    // Bigger margin = safer but less latency saved. 2 ms suits a light 2D game on
    // a quiet machine; raise it if the log reports misses.
    g_marginMs = settings->gameSettings().value("late_input_margin_ms", 2.0);
    if (g_marginMs < 0.5) g_marginMs = 0.5;
    if (g_marginMs > 12.0) g_marginMs = 12.0;

    // Optional manual refresh period, for when auto-detection is fighting an
    // unstable present (0 = auto).
    g_overrideBudgetMs = settings->gameSettings().value("late_input_budget_ms", 0.0);
    if (g_overrideBudgetMs != 0.0 &&
        (g_overrideBudgetMs < kMinBudgetMs || g_overrideBudgetMs > kMaxBudgetMs)) {
        g_overrideBudgetMs = 0.0;
    }

    // Resolution matters: at 1 ms granularity every measurement is quantised and
    // the margin should be bigger, so make it visible rather than a mystery.
    {
        const double tickMs = 1000.0 / static_cast<double>(g_qpf.QuadPart);
        char buf[160];
        wsprintfA(buf, "[FramePacing] QPC %d Hz (%d.%03d ms resolution)%s",
                  static_cast<int>(g_qpf.QuadPart),
                  static_cast<int>(tickMs), static_cast<int>(tickMs * 1000) % 1000,
                  (tickMs > 0.2) ? " - COARSE, consider a larger margin" : "");
        Logger::info(buf);
    }

    createTimer();

    uintptr_t base = reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
    if (!base) return;

    if (!hook_create(reinterpret_cast<void*>(base + build->endFrameRva),
                     reinterpret_cast<void*>(&HookedEndFrame),
                     reinterpret_cast<void**>(&g_origEndFrame))) {
        Logger::error("[FramePacing] endFrame hook failed, disabled");
        return;
    }

    g_enabled = true;
    char buf[128];
    wsprintfA(buf, "[FramePacing] late input sampling armed (margin %d.%02d ms, warmup %d frames)",
              static_cast<int>(g_marginMs), static_cast<int>(g_marginMs * 100) % 100,
              kWarmupFrames);
    Logger::info(buf);
}

}  // namespace FramePacing
