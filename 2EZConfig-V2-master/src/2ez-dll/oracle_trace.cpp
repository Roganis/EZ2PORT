/**
 * Oracle trace capture (opt-in via "oracle_trace") - EZ2DECOMP addition.
 *
 * The port's scoring (`port/ez2/score.c`) is verified against the matched
 * sink synthetically; what no synthetic sweep can supply is which sequences
 * of `(grade, count, flag)` a REAL play produces - the sink's callers are
 * mostly unreconstructed. So: detour the sink, record its inputs and the
 * slot's state before and after each call, and replay the file through the
 * port offline (`ez2trace`). Design and scope: EZ2DECOMP
 * docs/oracle-trace.md; wire format: port/ez2/trace.h (the file this
 * feature writes is read by port/tools/ez2trace verbatim).
 *
 * Two functions are hooked, both matched at 100% in the decomp so their
 * signatures and side effects are known rather than guessed:
 *
 *   0x42e620  PlayerSlot::commit(int grade, int count, int flag)  __thiscall
 *             - the judgement sink; every judged event in the keys modes.
 *   0x42e360  EZ2DJSlotObject::release()                          __thiscall
 *             - the stage teardown; ends the slot's stage, so the next sink
 *               call on that slot begins a new one (and we flush there,
 *               off the hot path).
 *
 * Field offsets are from EZ2DECOMP include/sink-view.h (the view structs the
 * matched reconstruction reads through); the six globals are the model
 * selectors src/sink.cpp documents. This build targets the UNPACKED exe
 * (game-settings.json exe_name), so there is no packer to wait for and every
 * address is literal at the module base.
 *
 * The game thread does no file I/O here: records go into a large stdio
 * buffer (setvbuf) and are flushed at the teardown hook and on detach.
 *
 * A TRACE IS GAME-DERIVED DATA (it carries the director's parsed gauge
 * rates). It is written beside the game, never into the repository;
 * port/.gitignore covers *.trace regardless.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "oracle_trace.h"

#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "hooks.h"
#include "logger.h"
#include "settings.h"

extern "C" {
#include "trace.h"   /* port/ez2/trace.h - the wire format */
}

namespace {

// ---- the game's layout, from the matched reconstruction --------------------

// PlayerSlot / SinkSlot fields (include/sink-view.h).
const uint32_t OFF_F1C0      = 0x1c0;      // CV2's combo latch
const uint32_t OFF_COUNTS    = 0x1c4;      // + grade*4, grades 1..5
const uint32_t OFF_COMBO     = 0x1dc;
const uint32_t OFF_MAXCOMBO  = 0x1e0;
const uint32_t OFF_SCORE     = 0x1e4;
const uint32_t OFF_GAUGE     = 0x1f4;      // float
const uint32_t OFF_AUDIENCE  = 0x21c;      // float
const uint32_t OFF_DIR       = 0x3d0;      // SinkDirector *
const uint32_t OFF_NOTECOUNT = 0xe105bc;

// SinkDirector fields.
const uint32_t DIR_GAUGERATE = 0x308;      // + grade*4 - as the sink indexes it
const uint32_t DIR_AUDRATE   = 0x32c;      // + grade*4
const uint32_t DIR_F794      = 0x794;
const uint32_t DIR_FD18      = 0xd18;

// Function and global RVAs (VA - 0x400000; src/sink.cpp lines 179-186).
const uint32_t RVA_SINK          = 0x2e620;
const uint32_t RVA_TEARDOWN      = 0x2e360;
const uint32_t RVA_CV2_FLAG      = 0x172eb6c;  // g_1b2eb6c
const uint32_t RVA_MODE_INDEX    = 0x172e548;  // g_modeIndex
const uint32_t RVA_ALT_VALUES    = 0x172ea20;  // g_1b2ea20
const uint32_t RVA_ELEM_COUNT    = 0x172e718;  // g_elemCount
const uint32_t RVA_USE_AUDIENCE  = 0x172eb48;  // g_useAudiencePanel
const uint32_t RVA_G_1B2E7D4     = 0x172e7d4;

inline int32_t rdI32(const void* base, uint32_t off) {
    return *reinterpret_cast<const int32_t*>(
        reinterpret_cast<const uint8_t*>(base) + off);
}
inline float rdF32(const void* base, uint32_t off) {
    return *reinterpret_cast<const float*>(
        reinterpret_cast<const uint8_t*>(base) + off);
}

// ---- state ------------------------------------------------------------------

typedef void (__attribute__((thiscall)) *PFN_Commit)(void* self, int grade,
                                                     int count, int flag);
typedef void (__attribute__((thiscall)) *PFN_Release)(void* self);

PFN_Commit  g_origCommit  = nullptr;
PFN_Release g_origRelease = nullptr;

uintptr_t g_base = 0;
FILE*     g_file = nullptr;
CRITICAL_SECTION g_lock;

// stdio buffering: one big buffer so the game thread's fwrite is a memcpy
// and the flush happens at the teardown hook, not mid-stage.
char g_iobuf[4 << 20];

unsigned long g_seq = 0;
unsigned long g_stageCounter = 0;
unsigned long g_writeFailures = 0;

// slot -> stage bookkeeping. A cabinet has two slots; leave headroom.
struct SlotStage {
    void*         slot;
    unsigned long stage_id;
    int           active;
};
SlotStage g_slots[8];

SlotStage* slotEntry(void* self) {
    for (auto& s : g_slots)
        if (s.slot == self) return &s;
    for (auto& s : g_slots)
        if (!s.slot) { s.slot = self; return &s; }
    return nullptr;
}

// ---- recording --------------------------------------------------------------

void readState(void* self, ez2_trace_state* out) {
    out->combo     = rdI32(self, OFF_COMBO);
    out->max_combo = rdI32(self, OFF_MAXCOMBO);
    out->score     = rdI32(self, OFF_SCORE);
    out->gauge     = rdF32(self, OFF_GAUGE);
    out->counts[0] = 0;
    for (int g = 1; g <= 5; g++)
        out->counts[g] = rdI32(self, OFF_COUNTS + 4u * g);
    out->f1c0     = rdI32(self, OFF_F1C0);
    out->audience = rdF32(self, OFF_AUDIENCE);
}

void snapshotStage(void* self, SlotStage* entry) {
    ez2_trace_stage st;
    memset(&st, 0, sizeof(st));

    entry->stage_id = ++g_stageCounter;
    entry->active = 1;

    st.stage_id = entry->stage_id;
    st.slot     = reinterpret_cast<unsigned long>(self);

    const uint8_t* dir =
        *reinterpret_cast<const uint8_t* const*>(
            reinterpret_cast<uint8_t*>(self) + OFF_DIR);
    if (dir) {
        for (int g = 1; g <= 5; g++) {
            st.rate[g]          = rdF32(dir, DIR_GAUGERATE + 4u * g);
            st.audience_rate[g] = rdF32(dir, DIR_AUDRATE + 4u * g);
        }
        st.f794 = rdF32(dir, DIR_F794);
        st.fd18 = static_cast<unsigned long>(rdI32(dir, DIR_FD18));
    }
    st.note_count   = static_cast<unsigned long>(rdI32(self, OFF_NOTECOUNT));
    st.cv2_flag     = *reinterpret_cast<uint32_t*>(g_base + RVA_CV2_FLAG);
    st.mode         = *reinterpret_cast<uint32_t*>(g_base + RVA_MODE_INDEX);
    st.alt_values   = *reinterpret_cast<uint32_t*>(g_base + RVA_ALT_VALUES);
    st.use_audience = *reinterpret_cast<uint32_t*>(g_base + RVA_USE_AUDIENCE);
    st.g_1b2e7d4    = *reinterpret_cast<uint32_t*>(g_base + RVA_G_1B2E7D4);
    st.elem_count   = *reinterpret_cast<uint32_t*>(g_base + RVA_ELEM_COUNT);

    if (ez2_trace_write_stage(g_file, &st) != 0)
        g_writeFailures++;
}

void __attribute__((thiscall)) HookedCommit(void* self, int grade, int count,
                                            int flag) {
    // The caller's own return address - the attribution field. Taken before
    // anything else so no code path can clobber the frame.
    void* ret = __builtin_return_address(0);

    ez2_trace_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.slot     = reinterpret_cast<unsigned long>(self);
    ev.ret_addr = reinterpret_cast<unsigned long>(ret);
    ev.grade    = grade;
    ev.count    = count;
    ev.flag     = flag;

    EnterCriticalSection(&g_lock);
    SlotStage* entry = g_file ? slotEntry(self) : nullptr;
    if (entry) {
        if (!entry->active)
            snapshotStage(self, entry);
        ev.seq      = g_seq++;
        ev.stage_id = entry->stage_id;
        readState(self, &ev.before);
    }
    LeaveCriticalSection(&g_lock);

    g_origCommit(self, grade, count, flag);

    if (entry) {
        EnterCriticalSection(&g_lock);
        // g_file can be gone if shutdown() ran between the two sections.
        if (g_file) {
            readState(self, &ev.after);
            if (ez2_trace_write_event(g_file, &ev) != 0)
                g_writeFailures++;
        }
        LeaveCriticalSection(&g_lock);
    }
}

void __attribute__((thiscall)) HookedRelease(void* self) {
    g_origRelease(self);

    EnterCriticalSection(&g_lock);
    if (g_file) {
        // End this slot's stage: the next sink call on it snapshots anew.
        for (auto& s : g_slots)
            if (s.slot == self) { s.active = 0; break; }
        // Off the hot path - this is the flush point the design names.
        fflush(g_file);
    }
    LeaveCriticalSection(&g_lock);
}

}  // namespace

namespace OracleTrace {

void install(SettingsManager* settings, const std::string& gameId) {
    if (!settings || !settings->gameSettings().value("oracle_trace", false)) {
        return;
    }
    if (gameId != "ez2ac_fn_ex") {
        Logger::warn("[Oracle] no offsets for '" + gameId + "', trace disabled");
        return;
    }

    g_base = reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
    if (!g_base) return;

    // One file per process run, beside the executable.
    char path[MAX_PATH];
    GetModuleFileNameA(nullptr, path, MAX_PATH);
    char* slash = strrchr(path, '\\');
    if (slash) slash[1] = '\0';
    char name[64];
    _snprintf(name, sizeof(name), "oracle-%lu.trace",
              static_cast<unsigned long>(GetTickCount()));
    name[sizeof(name) - 1] = 0;
    if (strlen(path) + strlen(name) + 1 >= sizeof(path)) return;
    strcat(path, name);

    FILE* f = fopen(path, "wb");
    if (!f) {
        Logger::error("[Oracle] cannot open trace file: " + std::string(path));
        return;
    }
    setvbuf(f, g_iobuf, _IOFBF, sizeof(g_iobuf));
    if (ez2_trace_write_header(f) != 0) {
        Logger::error("[Oracle] cannot write trace header");
        fclose(f);
        return;
    }

    InitializeCriticalSection(&g_lock);
    g_file = f;

    if (!hook_create(reinterpret_cast<void*>(g_base + RVA_SINK),
                     reinterpret_cast<void*>(&HookedCommit),
                     reinterpret_cast<void**>(&g_origCommit))) {
        Logger::error("[Oracle] hook on the judgement sink failed");
        g_file = nullptr;
        fclose(f);
        return;
    }
    if (!hook_create(reinterpret_cast<void*>(g_base + RVA_TEARDOWN),
                     reinterpret_cast<void*>(&HookedRelease),
                     reinterpret_cast<void**>(&g_origRelease))) {
        // Without the teardown we lose the stage boundary and the flush
        // point, but events still record and detach still flushes.
        Logger::warn("[Oracle] teardown hook failed; flushing on detach only");
    }
    Logger::info("[Oracle] judgement-sink trace armed -> " + std::string(path));
}

void shutdown() {
    if (!g_file) return;
    EnterCriticalSection(&g_lock);
    FILE* f = g_file;
    g_file = nullptr;
    if (g_writeFailures)
        Logger::warn("[Oracle] trace had write failures");
    fclose(f);
    LeaveCriticalSection(&g_lock);
    Logger::info("[Oracle] trace closed");
}

}  // namespace OracleTrace
