/* beatmania III BGA - the scene format and its animation VM.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * A beatmania III (Konami Firebeat, GCC01) background is NOT a movie and not a
 * layer-keyframe clip like the EZ2 `.str` this port already plays. It is a
 * bytecode program driving a sprite compositor:
 *
 *   <set>/N.GCZ      1024-wide sprite atlas pages (LZSS + K057714 ARGB1555)
 *   <set>/INDEX.IDX  a header, four data tables, and the program
 *
 * The program runs on 26 cooperative threads in three groups against a 60 Hz
 * clock and the song's bar counter, creating and animating objects. This
 * module is the reader plus the interpreter; it draws nothing, so it lives in
 * ez2core. `../scene/bm3bga.c` turns its object list into pixels.
 *
 * Everything here was established by reverse-engineering HIKARU.EXE (PowerPC,
 * base 0x80000000) and verified against all 498 shipped scenes. The full
 * write-up, including the measurements, is ../BM3-BGA.md.
 *
 * THE ONE FACT THAT MAKES IT DECODE: every data section begins with a 4-byte
 * lead word, so records start at `section[n] + 4`. Measured across the whole
 * library, cell records are in-bounds rectangles 100% of the time at +4 and
 * 29.3% at +0; anim records 100% at +4 and 11.8% at +0.
 */
#ifndef EZ2_BM3_H
#define EZ2_BM3_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define EZ2_BM3_PAGES    16
#define EZ2_BM3_NVARS    0x23   /* var[0..0x21]; index 0x22 reads the variant */
#define EZ2_BM3_NTHREAD  0x1a   /* group1 ids 0..11, group2 12..19, group3 20..25 */
#define EZ2_BM3_NSLOT    0x40   /* object handle slots, per kind */
#define EZ2_BM3_STACK    8      /* per-thread call stack depth */
#define EZ2_BM3_MAXOBJ   256

/* A sprite rectangle on the stacked VRAM: `y` is an absolute row in the
 * concatenation of the pages, so the page is the one whose row range holds it. */
typedef struct ez2_bm3_cell {
    unsigned short x, y, w, h;
} ez2_bm3_cell;

/* One member of an anim run. A run is consecutive records ending at one whose
 * `type` is negative; `type == -2` ends the table. A member draws while the
 * object's frame counter is inside [start, end). */
typedef struct ez2_bm3_anim {
    short type;          /* 0 = plain cell blit; 2,3 = nested anim; <0 ends a run */
    short cell;
    short dur;           /* duration divisor, when > 0 */
    short start, end;    /* the member's frame window */
    short bias;
    short p6, p7;        /* pivot / blit params */
    int   tpos, tscale, talpha;   /* keyframe track offsets - see track_base */
} ez2_bm3_anim;

typedef struct ez2_bm3 {
    unsigned char *data;
    size_t         size;
    unsigned int   script;          /* the SCRIPT section; segments at +8 */
    unsigned int   npages;
    unsigned int   sec[4];          /* cells, parts, tracks+strips, anims */
    char           page[EZ2_BM3_PAGES][32];
    int            npage_names;

    ez2_bm3_cell  *cells;
    int            ncells;

    unsigned int   anim_base;       /* sec[3] + 4 */
    int            nanims;
    unsigned int   track_base;      /* the bias a track offset is read at:
                                     * file-absolute + 4, NOT section[2]. 100%
                                     * of the library reads cleanly this way and
                                     * 9.6% at 0, measured per track. */

    int           *run_start;       /* run number -> record index */
    int            nruns;
} ez2_bm3;

/* Parse a whole INDEX.IDX. Takes ownership of nothing; `data` must outlive the
 * struct (it is not copied). Returns 1 on success. */
int  ez2_bm3_parse(unsigned char *data, size_t size, ez2_bm3 *out);
void ez2_bm3_free(ez2_bm3 *b);

/* Is this buffer a BM3 scene index? Cheap enough for an open-time probe. */
int  ez2_bm3_looks_like(const unsigned char *data, size_t size);

/* One anim record by absolute record index. */
int  ez2_bm3_anim_at(const ez2_bm3 *b, int index, ez2_bm3_anim *out);

/* AN ANIM REFERENCE IS A RECORD INDEX, NOT A RUN NUMBER. FUN_80006144 packs
 * the low 16 bits of the operand straight into the create as the record to
 * start at, and FUN_800083b0 walks from there to the run's terminator.
 * FUN_80008248, which does convert a run number, is not reached from any
 * opcode. The helpers below are still here because run_frames is the
 * endframe source; run_index is what the RUN-NUMBER reading would have used. */
int  ez2_bm3_run_index(const ez2_bm3 *b, int run_id);
/* The run's total frame count - the terminator's `end` field (FUN_800083b0). */
int  ez2_bm3_run_frames(const ez2_bm3 *b, int start_index);
/* The record one past the end of the run starting at `start_index`. */
int  ez2_bm3_run_end(const ez2_bm3 *b, int start_index);

/* Sample a keyframe track at `t`. Position and scale keys are 8 bytes
 * `{s16 time, s16 a, s16 b, s16 pad}`; alpha keys are 4 bytes
 * `{s16 time, u8 a0, u8 a1}`. A track ends at `time < 0`, sampled exactly as
 * FUN_80008a9c walks one: two cursors and three cases - the cursor never moved
 * (hold the FIRST key), the cursor ran onto the terminator (hold the LAST
 * key), otherwise interpolate. There is NO "stop where the times stop
 * increasing" rule; that was a guess and it truncated tracks that share the
 * pool with their neighbours.
 * Returns 1 when the track had any key, leaving `a`/`b` untouched otherwise. */
int  ez2_bm3_track8(const ez2_bm3 *b, int offset, int t, int *a, int *b_out);
int  ez2_bm3_track4(const ez2_bm3 *b, int offset, int t, int *a, int *b_out);

/* ---- the GCZ sprite page ------------------------------------------------ */

/* Decode one .GCZ to RGBA8 (top-down, w*h*4 bytes, malloc'd - caller frees).
 * Bit 15 of each source pixel is the opacity flag. Returns 1 on success. */
int ez2_bm3_gcz_decode(const unsigned char *in, size_t n,
                       unsigned char **rgba, int *w, int *h);

/* ---- the VM ------------------------------------------------------------- */

typedef enum ez2_bm3_kind {
    EZ2_BM3_ANIM = 0,
    EZ2_BM3_CELL,
    EZ2_BM3_SEQ            /* draws through the PARTS table, which is 20 zero
                            * bytes in 489 of the 498 scenes - a no-op here */
} ez2_bm3_kind;

typedef struct ez2_bm3_obj {
    int kind;
    int index;             /* anim: a record index; cell: a cell index */
    int x, y;
    int sx, sy;            /* 6.6 fixed scale; 0x40 is 1:1 */
    int frame, frac, speed;
    /* THE FRAME THE OBJECT IS DRAWN AT, which is not `frame`. FUN_80009340
     * takes a copy BEFORE it advances the counter and hands that to the
     * compositor, so the stored value always runs one ahead of the picture.
     * A reversed object is stranger still: the counter counts UP and the drawn
     * index is `endframe - frame - 1`. */
    int draw_frame;
    int endframe;
    int alpha;             /* 0..16 */
    int flags;             /* 1 loop, 2 ping-pong, 4 hidden, 8 finished, 0x10 hold */
    int layer;
    int alive;
    int seq;               /* creation order, for a stable draw sort */
} ez2_bm3_obj;

typedef struct ez2_bm3_thread {
    unsigned int a, b;     /* main and exit entries, offsets from script+8 */
    unsigned int pc;
    int depth;
    unsigned int stack[EZ2_BM3_STACK];
} ez2_bm3_thread;

typedef struct ez2_bm3_vm {
    const ez2_bm3 *sc;
    int  variant;
    int  var[EZ2_BM3_NVARS];
    ez2_bm3_thread thread[EZ2_BM3_NTHREAD];
    int  wait[EZ2_BM3_NTHREAD];
    unsigned int running, masked, saved_mask;
    int  gid[3][EZ2_BM3_NTHREAD];   /* per-group thread ids */
    int  ngid[3];
    int  anim[EZ2_BM3_NSLOT];       /* slot -> object index, -1 empty */
    int  cell[EZ2_BM3_NSLOT];
    int  seqs[EZ2_BM3_NSLOT];
    ez2_bm3_obj obj[EZ2_BM3_MAXOBJ];
    int  nobj;
    unsigned int base;              /* script + 8 */
    unsigned int cursor;            /* segment playlist cursor */
    unsigned int until;             /* advance when the bar counter reaches this */
    int  measure;
    /* OPCODE 0x19's BAR WAIT (FUN_80045bcc / FUN_80043968): -1 means none is
     * armed, anything else is the bar count still to pass. Decremented once
     * per bar, and the instruction that armed it re-runs until it reaches 0. */
    int  wait_measures;
    unsigned int pc;                /* the running thread's PC */
    int  cur;                       /* the running thread id */
    int  stopping;                  /* re-entry guard for the exit handler */
    unsigned int rng;
    /* THE PLAY-REACTIVE HALF. A generic background's group-1 thread only sets
     * the scene up; its animation lives in groups 2 and 3, which the original
     * advances on every note HIT and MISS (FUN_80044338 / FUN_800444b4). Fed
     * nothing, such a scene sets itself up and then sits perfectly still -
     * which is most of the library, since 239 of the 269 songs draw a generic
     * background rather than one of their own. */
    int  cur2, cur3;                /* the live group-2 / group-3 thread */
    int  keymask;                   /* opcode 0x1d - which keys count */
    int  allow_cut;                 /* opcode 0x0d - group-2 advance enabled */
    int  allow_alt;                 /* opcode 0x0e - group-3 advance enabled */
    int  last_key;                  /* opcode 0x33 reads this */
    /* Opcode 0x0c (FUN_800454ac -> FUN_8003b2b8): the full-canvas colour the
     * scene is cleared to, as ARGB1555 with the opacity bit already set, or
     * -1 for no backdrop at all. Without it a scene that paints its sky once
     * and then animates over it comes out on black. */
    int  backdrop;
} ez2_bm3_vm;

void ez2_bm3_vm_init(ez2_bm3_vm *vm, const ez2_bm3 *sc, int variant);
/* One 60 Hz frame. */
void ez2_bm3_vm_tick(ez2_bm3_vm *vm);
/* The bar counter advanced; may move the segment playlist on. */
void ez2_bm3_vm_bar(ez2_bm3_vm *vm, int measure);

/* A note was hit, `lane_mask` saying which lanes: step the "cut" list on to
 * its next thread (FUN_80044338). This is what makes a beatmania background
 * change picture as you play. */
void ez2_bm3_vm_hit(ez2_bm3_vm *vm, unsigned int lane_mask);
/* A note was missed: step the alternate list (FUN_800444b4). */
void ez2_bm3_vm_miss(ez2_bm3_vm *vm);

/* Fill `out` with the indices of live objects in layer order; returns how
 * many, capped at `max`. */
int  ez2_bm3_vm_draw_list(const ez2_bm3_vm *vm, int *out, int max);

#ifdef __cplusplus
}
#endif

#endif
