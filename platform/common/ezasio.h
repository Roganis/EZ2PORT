/* Driving an ASIO driver directly.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 * ---- why this exists beside the WASAPI backend ---------------------------
 *
 * ASIO is what the people who run these cabinets already use: 2EZConfig ships
 * an ASIO output for exactly that reason, and a machine set up for EZ2AC very
 * often has a driver installed already. Where it is available it is the
 * shortest path to the DAC there is - the driver's own buffer, no mixer, no
 * resampler, and a period the interface chooses rather than the OS.
 *
 * It is the THIRD backend, never the default. It needs a driver installed - a
 * real interface's own, or a wrapper like ASIO4ALL - so a folder copied onto a
 * machine without one has to keep working, which is what WASAPI shared is for.
 * ../../ez2/portcfg.h holds the three-way setting and ../../WINDOWS.md argues
 * the ordering.
 *
 * ---- licensing, because it changed --------------------------------------
 *
 * The Steinberg ASIO SDK was proprietary and could not be shipped in a GPL-3
 * binary. Since **October 2025** Steinberg dual-licenses it under GPLv3
 * alongside the proprietary agreement, which is what makes this file possible;
 * we take the GPLv3 option. The SDK headers are already in this tree, vendored
 * inside 2EZConfig at `third_party/2EZConfig-V2/src/libs/hypersonik/asio/`, and
 * ../../ATTRIBUTION.md records them. Note that "ASIO" and its logo are
 * TRADEMARKS separate from that licence: under the GPLv3 route using them is
 * optional, and this port does not.
 *
 * ---- C, and a hand-rolled vtable -----------------------------------------
 *
 * An ASIO driver is a COM object whose interface the SDK declares as C++.
 * This is C, like the rest of the platform layer, so the vtable is declared by
 * hand - which is what PortAudio's ASIO backend does too, and for the same
 * reason: one C++ file would pull a C++ runtime into a build whose whole point
 * is a folder that needs nothing installed.
 *
 * THAT IS ONLY SAFE ON x86-64, and this port is x86-64. On 32-bit Windows an
 * ASIO driver's own methods are `__thiscall` while the IUnknown three are
 * `__stdcall`, and the mismatch is the classic reason hand-rolled 32-bit ASIO
 * bindings crash. On x64 there is one calling convention and the question does
 * not arise.
 *
 * ---- what a device name looks like ---------------------------------------
 *
 * The same vocabulary the WASAPI backend uses, deliberately: an INDEX into the
 * list `ezAsioDevices` returns ("0"), or a case-insensitive SUBSTRING of the
 * driver's name ("Focusrite", "ASIO4ALL"). Empty takes the first driver
 * registered. One vocabulary for both backends and for the lamps.
 */
#ifndef EZ2_EZASIO_H
#define EZ2_EZASIO_H

#ifdef _WIN32

#include "../platform.h"

#include <SDL3/SDL.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Mix `frames` interleaved stereo float frames into `out`. Called on the
 * driver's own callback thread. */
typedef void (*EzAsioMix)(float *out, int frames);

/* Open the driver and start it. `rate` is demanded of the hardware; ASIO does
 * not resample, so a driver that cannot do 44100 fails here rather than
 * quietly running at 48. Returns 1 on success; on failure `ezAsioError` says
 * why in words and nothing is left open. */
int ezAsioOpen(const char *device, int rate, EzAsioMix mix);

void ezAsioClose(void);

/* Frames the DRIVER reports having played, from getSamplePosition. */
Uint64 ezAsioFramesPlayed(void);

/* 1 while a driver is open and started. */
int ezAsioActive(void);

/* The registered ASIO drivers: `id` is the decimal index, `name` the driver's
 * registered name. Returns how many were written. Enumerating does NOT load
 * any driver, so this is safe to call just to show a list. */
int ezAsioDevices(EzAudioDevice *out, int max);

/* The last failure, as a sentence. Never null. */
const char *ezAsioError(void);

#ifdef __cplusplus
}
#endif

#endif /* _WIN32 */
#endif /* EZ2_EZASIO_H */
