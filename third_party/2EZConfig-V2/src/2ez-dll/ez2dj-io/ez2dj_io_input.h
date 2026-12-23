#pragma once
#include <cstdint>
struct BindingStore;

bool handleDJIn(uint16_t port, uint8_t& out);
void startDJInputPollThread(BindingStore& bs);

// EZ2DECOMP addition (2026-09-08): scripted input for the screen oracle.
// See ez2dj_io_input.cpp's header. `djButton` is a DJButton value.
namespace EZ2DJIO {
void scriptEnable(bool on);
void scriptButton(int djButton, bool down);
void scriptCoin();
void scriptTurntable(int side, int units);
}
