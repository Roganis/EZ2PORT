// Modified 2026-09-08 by the EZ2DECOMP project (GPL-3.0-or-later): adds the
// SCRIPTED port state the screen oracle drives (oracle_screen.cpp) - when a
// script is running the poll thread stops writing the port cache and the
// script's button levels, coin pulses and turntable position are what the
// game's IN reads. Marked blocks; see port/ATTRIBUTION.md.
#include "ez2dj_io_input.h"
#include "instant_keysound.h"
#include "bindings.h"
#include "input_manager.h"
#include "game_defs.h"
#include "logger.h"
#include "utilities.h"

#include <windows.h>
#include <atomic>
#include <functional>
#include <vector>

static std::atomic<uint8_t> s_portCache[7] = { 0xFF, 0xFF, 0xFF, 0x80, 0x80, 0xFF, 0xFF };

static bool s_coinWasHeld = false;
static std::atomic<bool> s_coinPending{false};

// EZ2DECOMP addition: the scripted state (see the file header). Levels are
// written by the game thread (from the present hook) and read by the poll
// thread, hence the atomics; a turntable is the 8-bit position the port
// carries, moved by the script's per-frame units.
static std::atomic<bool>    s_scripted{false};
static std::atomic<uint8_t> s_scriptHeld[static_cast<int>(DJButton::COUNT)];
static std::atomic<uint8_t> s_scriptTT[2] = { 0x80, 0x80 };

struct BoundDevice {
    std::string path;
    std::string name;
};

static std::vector<BoundDevice> s_boundDevices;

enum DjPort {
    DJ_SYSTEM   = 1,  // 0x101
    DJ_P1_KEYS  = 2,  // 0x102
    DJ_P1_TT    = 3,  // 0x103
    DJ_P2_TT    = 4,  // 0x104
    DJ_COIN     = 5,  // 0x105
    DJ_P2_KEYS  = 6,  // 0x106
};

struct ButtonBit {
    int button;
    uint16_t mask;
};

static const ButtonBit djSystemButtons[] = {
    { (int)DJButton::P1_START,   0x01 },
    { (int)DJButton::P2_START,   0x02 },
    { (int)DJButton::EFFECTOR_1, 0x04 },
    { (int)DJButton::EFFECTOR_2, 0x08 },
    { (int)DJButton::EFFECTOR_3, 0x10 },
    { (int)DJButton::EFFECTOR_4, 0x20 },
    { (int)DJButton::SERVICE,    0x40 },
    { (int)DJButton::TEST,       0x80 },
};

static const ButtonBit djCoinButtons[] = {
    { (int)DJButton::COIN, 0x01 },
};

static const ButtonBit djP1Buttons[] = {
    { (int)DJButton::P1_1,     0x01 },
    { (int)DJButton::P1_2,     0x02 },
    { (int)DJButton::P1_3,     0x04 },
    { (int)DJButton::P1_4,     0x08 },
    { (int)DJButton::P1_5,     0x10 },
    { (int)DJButton::P1_PEDAL, 0x80 },
};

static const ButtonBit djP2Buttons[] = {
    { (int)DJButton::P2_1,     0x01 },
    { (int)DJButton::P2_2,     0x02 },
    { (int)DJButton::P2_3,     0x04 },
    { (int)DJButton::P2_4,     0x08 },
    { (int)DJButton::P2_5,     0x10 },
    { (int)DJButton::P2_PEDAL, 0x80 },
};

using IsHeldFn = std::function<bool(int button)>;

static uint16_t computePort(uint16_t initialValue, const ButtonBit* table, size_t count, IsHeldFn isHeld) {
    uint16_t portValue = initialValue;
    for (size_t i = 0; i < count; i++) {
        if (isHeld(table[i].button)) {
            portValue &= ~table[i].mask;
        }
    }
    return portValue;
}

bool handleDJIn(uint16_t port, uint8_t& out) {
    switch (port) {
        case 0x101: out = s_portCache[DJ_SYSTEM].load();  return true;
        case 0x102: out = s_portCache[DJ_P1_KEYS].load(); return true;
        case 0x103: out = s_portCache[DJ_P1_TT].load();   return true;
        case 0x104: out = s_portCache[DJ_P2_TT].load();   return true;
        case 0x105:
            if (s_coinPending.exchange(false)) {
                out = 0xFE; // bit 0 low = coin inserted
            } else {
                out = 0xFF;
            }
            return true;
        case 0x106: out = s_portCache[DJ_P2_KEYS].load(); return true;
        default:
            Logger::warnOnce("[IO] Unexpected DJ port read: 0x" + toHexString(port));
            out = 0xFF;
            return false;
    }
}

// EZ2DECOMP addition: the port cache from the script's levels alone.
static void updatePortCacheScripted() {
    auto isHeld = [](int button) {
        return s_scriptHeld[button].load() != 0;
    };
    s_portCache[DJ_SYSTEM].store(computePort(0xFF, djSystemButtons, std::size(djSystemButtons), isHeld));
    s_portCache[DJ_P1_KEYS].store(computePort(0xFF, djP1Buttons, std::size(djP1Buttons), isHeld));
    s_portCache[DJ_P2_KEYS].store(computePort(0xFF, djP2Buttons, std::size(djP2Buttons), isHeld));
    s_portCache[DJ_P1_TT].store(s_scriptTT[0].load());
    s_portCache[DJ_P2_TT].store(s_scriptTT[1].load());
}

void EZ2DJIO::scriptEnable(bool on) {
    for (auto& h : s_scriptHeld) h.store(0);
    s_scriptTT[0].store(0x80);
    s_scriptTT[1].store(0x80);
    s_scripted.store(on);
    if (on) updatePortCacheScripted();
}

void EZ2DJIO::scriptButton(int djButton, bool down) {
    if (djButton < 0 || djButton >= static_cast<int>(DJButton::COUNT)) return;
    if (djButton == static_cast<int>(DJButton::COIN)) {
        if (down) s_coinPending.store(true);
        return;
    }
    s_scriptHeld[djButton].store(down ? 1 : 0);
    updatePortCacheScripted();
}

void EZ2DJIO::scriptCoin() {
    s_coinPending.store(true);
}

void EZ2DJIO::scriptTurntable(int side, int units) {
    if (side < 0 || side > 1) return;
    s_scriptTT[side].store(static_cast<uint8_t>((s_scriptTT[side].load() + units) & 0xFF));
    updatePortCacheScripted();
}

static void updatePortCache(BindingStore& bindings) {
    if (s_scripted.load()) {   // EZ2DECOMP addition: the script owns the ports
        updatePortCacheScripted();
        return;
    }
    BindingStore::DeviceSnapshotMap deviceSnapshots;
    for (const auto& device : s_boundDevices) {
        DeviceSnapshot snapshot;
        if (bindings.mgr->snapshotDevice(device.path, snapshot)) {
            deviceSnapshots[device.path] = std::move(snapshot);
        }
    }

    auto isHeld = [&](int button) {
        return bindings.isHeldSnapshot(bindings.buttons[button], deviceSnapshots);
    };

    s_portCache[DJ_SYSTEM].store(computePort(0xFF, djSystemButtons, std::size(djSystemButtons), isHeld));

    // Coin is edge-triggered: set pending on press, consumed on first port read.
    bool coinHeld = isHeld((int)DJButton::COIN);
    if (coinHeld && !s_coinWasHeld) {
        s_coinPending.store(true);
    }
    s_coinWasHeld = coinHeld;

    s_portCache[DJ_P1_KEYS].store(computePort(0xFF, djP1Buttons, std::size(djP1Buttons), isHeld));
    s_portCache[DJ_P2_KEYS].store(computePort(0xFF, djP2Buttons, std::size(djP2Buttons), isHeld));

    // Instant keysound: report press edges the moment we see them (~1 ms) so the
    // lane's sound can fire without waiting for the game's next frame to sample
    // input. No-op unless the feature is enabled and calibrated. Same
    // single-writer assumption as s_coinWasHeld above.
    {
        static bool wasHeld[static_cast<int>(DJButton::COUNT)] = {};
        auto reportEdges = [&](const ButtonBit* table, size_t count) {
            for (size_t i = 0; i < count; i++) {
                const int button = table[i].button;
                const bool held = isHeld(button);
                if (held && !wasHeld[button]) {
                    InstantKeysound::onButtonEdge(button);
                }
                wasHeld[button] = held;
            }
        };
        reportEdges(djP1Buttons, std::size(djP1Buttons));
        reportEdges(djP2Buttons, std::size(djP2Buttons));
    }

    s_portCache[DJ_P1_TT].store(bindings.getPositionSnapshot(bindings.analogs[(int)Analog::P1_TURNTABLE], bindings.getVttPosition((int)Analog::P1_TURNTABLE), bindings.mgr->getMousePosition((int)Analog::P1_TURNTABLE), deviceSnapshots));
    s_portCache[DJ_P2_TT].store(bindings.getPositionSnapshot(bindings.analogs[(int)Analog::P2_TURNTABLE], bindings.getVttPosition((int)Analog::P2_TURNTABLE), bindings.mgr->getMousePosition((int)Analog::P2_TURNTABLE), deviceSnapshots));
}

static void addUnique(const std::string& devicePath, const std::string& deviceName) {
    if (devicePath.empty()) return;
    for (const auto& device : s_boundDevices) {
        if (device.path == devicePath) return;
    }
    s_boundDevices.push_back({ devicePath, deviceName });
}

static void initPortCache(BindingStore& bindings) {
    for (auto& binding : bindings.buttons) {
        if (binding.isSet() && !binding.isKeyboard()) {
            addUnique(binding.devicePath, binding.deviceName);
        }
    }
    for (auto& analogBinding : bindings.analogs) {
        if (analogBinding.isSet()) {
            addUnique(analogBinding.devicePath, analogBinding.deviceName);
        }
        if (analogBinding.vttPlus.isSet() && !analogBinding.vttPlus.isKeyboard()) {
            addUnique(analogBinding.vttPlus.devicePath, analogBinding.vttPlus.deviceName);
        }
        if (analogBinding.vttMinus.isSet() && !analogBinding.vttMinus.isKeyboard()) {
            addUnique(analogBinding.vttMinus.devicePath, analogBinding.vttMinus.deviceName);
        }
    }

    std::vector<Device> connectedDevices = bindings.mgr->getDevices();
    Logger::info("[DJ Input] " + std::to_string(s_boundDevices.size()) + " bound device(s)");
    for (const auto& device : s_boundDevices) {
        bool connected = false;
        for (const auto& cd : connectedDevices) {
            if (cd.path == device.path) { connected = true; break; }
        }
        if (connected) {
            Logger::info("[DJ Input]   " + device.name + " (" + device.path + ")");
        } else {
            Logger::warn("[DJ Input] (Disconnected) " + device.name);
        }
    }

    bindings.mgr->setInputCallback([](void* userData) {
        updatePortCache(*static_cast<BindingStore*>(userData));
    }, &bindings);
}

static DWORD WINAPI inputPollThread(void* bindingsPtr) {
    BindingStore& bindings = *static_cast<BindingStore*>(bindingsPtr);
    initPortCache(bindings);
    while (true) {
        Sleep(1);
        updatePortCache(bindings);
    }
    return 0;
}

void startDJInputPollThread(BindingStore& bindings) {
    Logger::info("[DJ Input] Poll thread started");
    CreateThread(nullptr, 0, inputPollThread, &bindings, 0, nullptr);
}
