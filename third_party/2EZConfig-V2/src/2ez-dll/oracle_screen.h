/**
 * Screen oracle (opt-in via "oracle_screen") - EZ2DECOMP addition, 2026-09-08.
 *
 * Records what the running original DRAWS - every DrawPrimitive with its
 * texture, blend and vertices, every present with the screen it belongs to,
 * and the back buffer's pixels - and DRIVES it from an input script
 * (port/ez2/oscript.h), so a session runs with nobody at the cabinet. The
 * port records the same things from the same script and the two are diffed
 * offline. Design: port/tools/oracle/README.md.
 *
 * Game settings:
 *   "oracle_screen":         true
 *   "oracle_screen_out":     "S:\\ez2oracle\\run\\orig"   output folder (made)
 *   "oracle_screen_script":  "S:\\ez2oracle\\run\\session.osc"
 *   "oracle_screen_pixels":  1     dump the back buffer every N frames, 0 = never
 *   "oracle_screen_max_frames": 36000   safety stop
 *   "oracle_screen_fps":     60    the present hook holds this rate (0 = free)
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <string>
#include <windows.h>

class SettingsManager;
struct IDirect3DDevice7;

namespace OracleScreen {

void install(SettingsManager* settings, const std::string& gameId);

// Called by the DrawPrimitive hook in ddraw/ddraw7_fix.cpp, before the draw.
void onDrawPrimitive(IDirect3DDevice7* device, DWORD type, DWORD fvf,
                     const void* vertices, DWORD vertCount);

// Flush and close. Called from DllMain on process detach.
void shutdown();

}  // namespace OracleScreen
