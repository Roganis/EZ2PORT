/* The keysound voices - which buffer a track's sound plays on, at what level.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * KEZPlayer's own bookkeeping, as bytes say it, with no audio in it: the
 * caller owns the voices and does what the returned actions say. Read from
 * the disassembly where the decomp's C was unsure:
 *
 *   A VOICE BELONGS TO A SAMPLE, NOT TO A LANE. createSamples @0x40f800 gives
 *   every static sample TWO buffers - the loader's own and a clone
 *   (_CreateSample @0x40eb80) - and m40f650 @0x40f650 hands them out round
 *   robin. A track ENTRY (the SoundParam, 0x30 bytes, one per chart track)
 *   points at whichever buffer it last bound (+0x24) and remembers the sample
 *   id (+0x0c).
 *
 *   BINDING (m40fbf0 @0x40fbf0). The same id again: nothing - the entry keeps
 *   its buffer. A different id: the next buffer of the NEW sample's pair is
 *   installed and the old one is simply let go, STILL PLAYING - it is stopped
 *   first only when the note's byte 9 (+0x12 of the event) is 0x14, 22 of
 *   27.1M shipped notes. A sample that is not loaded leaves the entry as it
 *   was, and the retrigger below then replays the OLD buffer.
 *
 *   THEN setVolume @0x40f4a0 / setPan @0x40f550 on that buffer, and m40f520
 *   @0x40f520 stops, rewinds and plays it. The level takes the entry's
 *   +0x18, which the chart's VOLUME records write (applyEvent @0x40fc50,
 *   kind 4 = disk type 2) - on the player's tracks too, since only kind 1 is
 *   gated on them - and which a record does NOT push to a buffer already
 *   playing: it takes effect at that track's next trigger.
 *
 *   A RELEASE (PlayerSlot::handleEvent @0x430970, 0x430a12) grades the lane's
 *   live hold's TAIL; when that comes out 2 - the FAIL band, or no window at
 *   all - vtable slot 33 (0x4100d0) stops the entry's buffer.
 *
 * One thing is NOT read: which samples the loader STREAMS (bit 0 of the
 * sample's +0x04, which gets one buffer instead of two). Keysounds are static
 * .ssf buffers, so every sample here gets the pair.
 */
#ifndef EZ2_KEZVOICE_H
#define EZ2_KEZVOICE_H

#ifdef __cplusplus
extern "C" {
#endif

#define EZ2_KEZ_IDS      0x10000   /* sample ids, as EZ2_EZI_SLOTS */
#define EZ2_KEZ_ENTRIES  128       /* 64 chart tracks, and room over */
#define EZ2_KEZ_NONE     (-1)

/* A voice is `id * 2 + k`, k the buffer of the pair (0 the loader's own, 1
 * the clone). */
#define EZ2_KEZ_VOICE(id, k)   ((id) * 2 + (k))
#define EZ2_KEZ_VOICE_ID(v)    ((v) / 2)

/* The byte that makes a sample change cut the old buffer (0x40fc23). */
#define EZ2_KEZ_CUT_FLAG 0x14

typedef struct ez2_kez_entry {
    int sample;      /* +0x0c: the bound sample id, EZ2_KEZ_NONE when none */
    int voice;       /* +0x24: the bound buffer, EZ2_KEZ_NONE when none */
    int track_vol;   /* +0x18: 127 until a volume record says otherwise */
    int pan_pos;     /* +0x20: 64 (centre) unless the lane sits off it */
} ez2_kez_entry;

typedef struct ez2_kez {
    ez2_kez_entry entries[EZ2_KEZ_ENTRIES];
    unsigned char cursor[EZ2_KEZ_IDS];     /* m_scratch: the round robin */
} ez2_kez;

/* What one trigger asks of the caller, in this order: stop `stop` (a voice
 * the sample change cut, or NONE); set `level` (DirectSound hundredths of a
 * dB) and `pan` on `voice`; stop, rewind and play `voice`. `voice` NONE means
 * the entry has never had anything to play. */
typedef struct ez2_kez_play {
    int stop;
    int voice;
    int level;
    int pan;
} ez2_kez_play;

/* The stage's reset: every entry unbound at 127 / centre, every round robin
 * back to its start (kezplayertable.cpp: f18 = f1c = 0x7f, f20 = 0x40). */
void ez2_kez_reset(ez2_kez *k);

/* An entry's lane position, setEntryPan @0x40fb70 (+0x20). */
void ez2_kez_set_pan_pos(ez2_kez *k, int entry, int pan_pos);

/* A VOLUME record reached on `entry`'s track (kind 4, +0x18). */
void ez2_kez_track_volume(ez2_kez *k, int entry, int value);

/* m40f650 @0x40f650: the next buffer of sample `id`'s pair. */
int  ez2_kez_pick(ez2_kez *k, int id);

/* A note sounds on `entry`: the event's sample `id`, its volume and pan bytes
 * and its byte 9 (`flag`). `loaded` is 0 when the sample is missing. */
ez2_kez_play ez2_kez_trigger(ez2_kez *k, int entry, int id, int loaded,
                             int vol, int pan, int flag);

/* Slot 33 (0x4100d0): the voice a failed release stops, or NONE. */
int  ez2_kez_release(const ez2_kez *k, int entry);

/* Whether a release whose tail graded `tail_grade` (an ez2_judgement, 0 for
 * no window at all) cuts the sound: the grader's result 2 - the FAIL band,
 * or no window, which it turns into 2 - does; GOOD and better do not. */
int  ez2_kez_release_cuts(int tail_grade);

/* THE WALK'S END - m40fd20 @0x40fd20, called by drainQueue @0x40fd70 in the
 * same step that applies the chart's LAST record: slot 5 (stop and rewind,
 * REQUESTS' m40f520 answer) on every entry's CURRENT buffer. A buffer an
 * entry let go of when its sample changed is not an entry's any more and
 * keeps ringing. Fills `out` with those voices (each once) and returns how
 * many. */
int  ez2_kez_walk_end(const ez2_kez *k, int *out, int max);

/* ---- one file on two keys at once (a BMS song) ------------------------------
 *
 * NOT THE GAME'S. A BMS player gives a sound file ONE voice, so a converter
 * that thickens a chord by putting the same file on a second key costs
 * nothing there; here each lane has a voice of its own and the two add up,
 * +6 dB on that hit alone. A "moment" is the notes of one player that carry
 * one sample on one tick: the first of its lanes to sound speaks for all. */
#define EZ2_KEZ_MOMENT_MS 150.0

typedef struct ez2_kez_moment {
    int    lane;      /* the lane that sounded it, EZ2_KEZ_NONE until one did */
    double ms;        /* and when */
} ez2_kez_moment;

void ez2_kez_moment_reset(ez2_kez_moment *m);

/* `lane` is about to sound this moment at `now_ms`: 1 when it should, 0 when
 * another of its lanes did within EZ2_KEZ_MOMENT_MS. The lane that sounded
 * may always sound it again - a press never goes unanswered twice. */
int  ez2_kez_moment_sounds(ez2_kez_moment *m, int lane, double now_ms);

#ifdef __cplusplus
}
#endif

#endif /* EZ2_KEZVOICE_H */
