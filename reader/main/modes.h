/* SPDX-License-Identifier: GPL-3.0-or-later
 * Part of EZ2PORT. See ../../LICENSE. */
#pragma once
/* The game's modes: its own name for each, a short one for the screen, and how many
 * panel skins it has. */
struct Mode { const char *file, *name; int count; };
inline constexpr Mode MODES[] = {
    { "5KeyMix", "5KEY", 21 }, { "RubyMix", "RUBY", 12 }, { "StreetMix", "STREET", 22 }, { "7StreetMix", "7STREET", 18 },
    { "ClubMix", "CLUB", 15 }, { "SpaceMix", "SPACE", 14 }, { "ScratchMix", "SCRATCH", 9 }, { "5RadioMix", "5RADIO", 22 },
    { "RadioMix", "RADIO", 18 }, { "10RadioMix", "10RADIO", 15 }, { "14RadioMix", "14RADIO", 14 },
};
