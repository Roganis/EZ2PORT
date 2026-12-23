#pragma once

// Crash logger: on a fatal exception, write the faulting address as an RVA of the
// game module (so it can be looked up directly in a disassembly/decomp), the
// registers, and a scan of the stack for return addresses inside the game. Always
// on - it costs nothing until something goes wrong.
namespace CrashLog {

void install();

}  // namespace CrashLog
