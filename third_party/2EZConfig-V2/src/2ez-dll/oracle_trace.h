/**
 * Oracle trace capture (opt-in via "oracle_trace") - EZ2DECOMP addition.
 *
 * Records every call into the judgement sink `PlayerSlot::commit` @0x42e620
 * to an `oracle-*.trace` file beside the game, in the wire format of
 * port/ez2/trace.h, for replay through port/tools/ez2trace. Design:
 * EZ2DECOMP docs/oracle-trace.md.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <string>

class SettingsManager;

namespace OracleTrace {

void install(SettingsManager* settings, const std::string& gameId);

// Flush and close the trace file. Called from DllMain on process detach.
void shutdown();

}  // namespace OracleTrace
