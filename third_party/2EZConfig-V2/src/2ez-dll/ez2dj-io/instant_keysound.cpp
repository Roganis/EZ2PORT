/**
 * Instant keysound for the EZ2AC keys engine.
 *
 * WHAT IT DOES
 *   Stock, a press is only noticed when the game's frame loop next samples input,
 *   so the keysound fires 0-16.7 ms (mean ~8 ms) after the button actually moved.
 *   The I/O poll thread in this DLL already sees the edge within ~1 ms, so it can
 *   play the sound itself and let the frame loop catch up.
 *
 * HOW IT WORKS (nothing is reimplemented)
 *   The engine's sound object (KEZPlayer, the "player" the main-game director owns
 *   at director+0x14c) has ONE self-contained trigger method:
 *
 *     vtable slot 32  __thiscall playLaneKeysound(int lane)
 *
 *   It resolves the lane's nearest chart record to the current song clock, binds
 *   that record's sample to one of the lane's two round-robin DirectSound voices,
 *   applies the record's volume/pan, and plays it. It never consults the judge:
 *   a press always sounds the lane's keysound, hit or miss. So calling it ~8 ms
 *   early is behaviourally the same thing, only sooner.
 *
 *   We patch that one vtable slot. The detour gives us (a) the live player pointer
 *   and (b) the lane number the game associates with each press, which is all the
 *   calibration we need. On a button edge the poll thread calls the ORIGINAL
 *   function directly; the game's own call for that lane a frame later is swallowed
 *   so the sound does not double-trigger.
 *
 * BUTTON -> LANE CALIBRATION
 *   Lane indices are per mode (5-key, 7-key, Club, Space, ...), so rather than
 *   shipping a table per mode we learn it: a button edge is left "pending", and
 *   when the game's own trigger arrives ~a frame later with a lane, the pending
 *   button is bound to it. One press per button per mode; everything after that
 *   is instant. Ambiguous cases (two edges in the same window, a lane already
 *   claimed) are skipped rather than guessed.
 *
 * THREAD SAFETY
 *   The engine already drives this exact path from two threads: its own sound pump
 *   thread plays auto/BGM keysounds through the same bind/volume/pan/play helpers
 *   while the main thread handles presses. The pump holds the player's lock
 *   (a Win32 auto-reset event at player+0x7250, waited with WaitForSingleObject and
 *   released with SetEvent) while it does so, and we take the same lock - with a
 *   short timeout, so a busy engine can never stall the poll thread.
 *
 * ADDRESSES are for EZ2AC FINAL EX (game id "ez2ac_fn_ex"), image base 0x400000.
 * Other builds need their own row in kBuilds below.
 */

#include "instant_keysound.h"

#include <windows.h>
#include <mmsystem.h>   // timeGetTime; not pulled in by windows.h on every mingw
#include <atomic>
#include <string>

#include "game_defs.h"
#include "hooks.h"
#include "logger.h"
#include "settings.h"

namespace {

// ---------------------------------------------------------------- build table

struct BuildOffsets {
    const char* gameId;
    uintptr_t   vtableRva;      // KEZPlayer vtable
    int         triggerSlot;    // slot index of playLaneKeysound(lane)
    uintptr_t   dtorRva;        // KEZPlayer::~KEZPlayer, to drop a stale pointer
    uintptr_t   lockOffset;     // player + N -> HANDLE (auto-reset event)
    uintptr_t   playingOffset;  // player + N -> nonzero while playing
    int         maxLane;        // sanity bound on the lane argument
};

// KEZPlayer vtable @0x4887D0 (35 slots); slot 32 (+0x80) = 0x0040FFA0.
// ~KEZPlayer @0x00410390. player+0x7250 = lock event, player+0x7274 = playing.
const BuildOffsets kBuilds[] = {
    { "ez2ac_fn_ex", 0x887D0, 32, 0x10390, 0x7250, 0x7274, 127 },
};

// ------------------------------------------------------------------ constants

// A lane the poll thread already played is muted for the game's own trigger this
// long. One frame at 60 Hz is 16.7 ms; 30 ms covers a dropped frame without
// swallowing a genuine fast retrigger (a 30 ms repeat is 2000 BPM 16ths).
constexpr DWORD kDedupeMs = 30;

// How long a button edge stays eligible to be bound to an incoming lane.
constexpr DWORD kLearnWindowMs = 60;

// Never block the poll thread on the engine's lock.
constexpr DWORD kLockTimeoutMs = 4;

constexpr int kButtonCount = static_cast<int>(DJButton::COUNT);
constexpr int kMaxLanes    = 128;

// First N game triggers are logged with their lane, so an unknown build's lane
// numbering can be read straight out of the log.
constexpr long kTraceTriggers = 24;

// Buttons that can carry a keysound. Start/effector/test/service/coin never do.
bool isPlayableButton(int b) {
    switch (static_cast<DJButton>(b)) {
        case DJButton::P1_1: case DJButton::P1_2: case DJButton::P1_3:
        case DJButton::P1_4: case DJButton::P1_5: case DJButton::P1_PEDAL:
        case DJButton::P2_1: case DJButton::P2_2: case DJButton::P2_3:
        case DJButton::P2_4: case DJButton::P2_5: case DJButton::P2_PEDAL:
            return true;
        default:
            return false;
    }
}

// -------------------------------------------------------------- hook plumbing

// x86-32: `this` in ecx, the lane on the stack, callee cleans up. GCC's thiscall
// attribute expresses exactly that with `this` as the first parameter.
typedef void (__attribute__((thiscall)) *PFN_Trigger)(void* player, int lane);
typedef void (__attribute__((thiscall)) *PFN_Dtor)(void* player);

const BuildOffsets* g_build = nullptr;
uintptr_t   g_imageBase = 0;
PFN_Trigger g_origTrigger = nullptr;
PFN_Dtor    g_origDtor = nullptr;
void**      g_vtableSlot = nullptr;

// The live player, published by the game's own trigger calls. Cleared by the
// destructor hook, so we never call into a freed object.
std::atomic<void*> g_player{nullptr};

std::atomic<DWORD> g_lanePlayedAt[kMaxLanes];       // poll thread -> detour
std::atomic<DWORD> g_buttonEdgeAt[kButtonCount];    // pending, awaiting a lane
std::atomic<int>   g_buttonLane[kButtonCount];      // learned map, -1 = unknown
std::atomic<bool>  g_laneClaimed[kMaxLanes];
std::atomic<bool>  g_enabled{false};
std::atomic<long>  g_earlyCount{0};
std::atomic<long>  g_triggerCount{0};

bool laneInRange(int lane) {
    return lane >= 0 && lane < kMaxLanes && lane <= g_build->maxLane;
}

// Lane numbering is per MODE (5-key, 7-key, Club, Space...) and the engine builds
// a fresh player per stage, so a learned map is only valid for the player object
// it was learned on. Anything else would fire the wrong lane's sample after a
// mode change.
void resetCalibration() {
    for (int b = 0; b < kButtonCount; ++b) {
        g_buttonEdgeAt[b].store(0, std::memory_order_relaxed);
        g_buttonLane[b].store(-1, std::memory_order_relaxed);
    }
    for (int i = 0; i < kMaxLanes; ++i) {
        g_lanePlayedAt[i].store(0, std::memory_order_relaxed);
        g_laneClaimed[i].store(false, std::memory_order_relaxed);
    }
}

// Bind whichever single button is waiting to the lane the game just triggered.
void learnFromGameTrigger(int lane, DWORD now) {
    if (!laneInRange(lane) || g_laneClaimed[lane].load(std::memory_order_relaxed)) {
        return;
    }

    int candidate = -1;
    for (int b = 0; b < kButtonCount; ++b) {
        if (g_buttonLane[b].load(std::memory_order_relaxed) != -1) continue;
        DWORD edge = g_buttonEdgeAt[b].load(std::memory_order_relaxed);
        if (edge == 0 || now - edge > kLearnWindowMs) continue;
        if (candidate != -1) return;   // ambiguous (chord) - wait for a clean press
        candidate = b;
    }
    if (candidate == -1) return;

    g_buttonLane[candidate].store(lane, std::memory_order_relaxed);
    g_laneClaimed[lane].store(true, std::memory_order_relaxed);
    g_buttonEdgeAt[candidate].store(0, std::memory_order_relaxed);
    Logger::info(std::string("[InstantKeysound] learned ") +
                 djButtonNames[candidate] + " -> lane " + std::to_string(lane));
}

void __attribute__((thiscall)) HookedTrigger(void* player, int lane) {
    // A different player object means a new stage, and possibly a new mode with
    // different lane numbering - throw the old map away before using it.
    if (g_player.exchange(player, std::memory_order_relaxed) != player) {
        resetCalibration();
        Logger::info("[InstantKeysound] new player object, recalibrating");
    }

    const DWORD now = timeGetTime();

    const long seen = g_triggerCount.fetch_add(1, std::memory_order_relaxed);
    if (seen < kTraceTriggers) {
        Logger::info("[InstantKeysound] game trigger lane=" + std::to_string(lane));
    }

    if (laneInRange(lane)) {
        // Already sounded by the poll thread? Swallow the game's copy.
        DWORD played = g_lanePlayedAt[lane].load(std::memory_order_relaxed);
        if (played != 0 && now - played < kDedupeMs) {
            g_lanePlayedAt[lane].store(0, std::memory_order_relaxed);
            return;
        }
        learnFromGameTrigger(lane, now);
    } else {
        Logger::warnOnce("[InstantKeysound] lane " + std::to_string(lane) +
                         " out of range - raise maxLane for this build");
    }

    g_origTrigger(player, lane);
}

void __attribute__((thiscall)) HookedDtor(void* player) {
    void* expected = player;
    g_player.compare_exchange_strong(expected, nullptr, std::memory_order_relaxed);
    g_origDtor(player);
}

bool patchVtableSlot() {
    void** slot = reinterpret_cast<void**>(
        g_imageBase + g_build->vtableRva + g_build->triggerSlot * sizeof(void*));

    DWORD oldProtect = 0;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &oldProtect)) {
        Logger::error("[InstantKeysound] VirtualProtect failed on the vtable slot");
        return false;
    }
    g_origTrigger = reinterpret_cast<PFN_Trigger>(*slot);
    *slot = reinterpret_cast<void*>(&HookedTrigger);
    VirtualProtect(slot, sizeof(void*), oldProtect, &oldProtect);
    FlushInstructionCache(GetCurrentProcess(), slot, sizeof(void*));

    g_vtableSlot = slot;
    return true;
}

}  // namespace

// ----------------------------------------------------------------- public API

namespace InstantKeysound {

void install(SettingsManager* settings, const std::string& gameId) {
    if (!settings || !settings->gameSettings().value("instant_keysound", false)) {
        return;
    }

    for (const auto& build : kBuilds) {
        if (gameId == build.gameId) { g_build = &build; break; }
    }
    if (!g_build) {
        Logger::warn("[InstantKeysound] no offsets for game id '" + gameId + "', disabled");
        return;
    }

    g_imageBase = reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
    if (!g_imageBase) return;

    resetCalibration();

    if (!patchVtableSlot()) return;

    // The destructor hook is what stops the poll thread calling into a player the
    // game has already freed (song end / screen change), so it is NOT optional:
    // without it, stay disabled rather than risk a use-after-free. The vtable slot
    // stays patched, which is harmless on its own - the detour only records state.
    if (!hook_create(reinterpret_cast<void*>(g_imageBase + g_build->dtorRva),
                     reinterpret_cast<void*>(&HookedDtor),
                     reinterpret_cast<void**>(&g_origDtor))) {
        Logger::error("[InstantKeysound] destructor hook failed - staying disabled");
        g_origDtor = nullptr;
        return;
    }

    g_enabled.store(true, std::memory_order_release);
    Logger::info("[InstantKeysound] armed; calibrating on first press per lane");
}

void onButtonEdge(int djButton) {
    if (!g_enabled.load(std::memory_order_acquire)) return;
    if (djButton < 0 || djButton >= kButtonCount) return;
    if (!isPlayableButton(djButton)) return;

    const DWORD now = timeGetTime();
    const int lane = g_buttonLane[djButton].load(std::memory_order_relaxed);

    if (lane < 0) {
        // Not calibrated yet: leave the edge pending and let the game's own
        // trigger name the lane for us.
        g_buttonEdgeAt[djButton].store(now ? now : 1, std::memory_order_relaxed);
        return;
    }

    void* player = g_player.load(std::memory_order_relaxed);
    if (!player) {
        Logger::warnOnce("[InstantKeysound] skipped: no live player object");
        return;
    }

    // Only while the engine is actually playing a chart.
    if (*reinterpret_cast<volatile int*>(
            reinterpret_cast<uintptr_t>(player) + g_build->playingOffset) == 0) {
        Logger::warnOnce("[InstantKeysound] skipped: player not playing");
        return;
    }

    HANDLE lock = *reinterpret_cast<HANDLE*>(
        reinterpret_cast<uintptr_t>(player) + g_build->lockOffset);
    if (!lock) {
        Logger::warnOnce("[InstantKeysound] skipped: no lock handle");
        return;
    }

    // Same discipline as the engine's own pump thread, but never blocking:
    // if the engine is mid-update we simply let this press take the stock path.
    if (WaitForSingleObject(lock, kLockTimeoutMs) != WAIT_OBJECT_0) {
        Logger::warnOnce("[InstantKeysound] skipped: lock busy (at least once)");
        return;
    }

    // Publish BEFORE playing: the game's frame can land between the two, and a
    // swallowed duplicate is strictly better than a doubled sound.
    g_lanePlayedAt[lane].store(now ? now : 1, std::memory_order_relaxed);
    g_origTrigger(player, lane);

    SetEvent(lock);

    const long fired = g_earlyCount.fetch_add(1, std::memory_order_relaxed);
    if (fired == 0 || fired == 99 || fired == 999) {
        Logger::info("[InstantKeysound] early triggers fired: " +
                     std::to_string(fired + 1));
    }
}

}  // namespace InstantKeysound
