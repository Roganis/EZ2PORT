/* beatmania III BGA - reader, GCZ decoder and animation VM. See bm3.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * Transcribed from HIKARU.EXE (PowerPC, base 0x80000000):
 *   FUN_80044bb0  thread interpreter     FUN_80044cf0  operand evaluator
 *   FUN_800448c8  per-frame scheduler    FUN_80044134  segment loader
 *   FUN_80044a18  thread start           FUN_80044af8  thread stop
 *   FUN_8004428c  next segment           FUN_80043968  bar tick
 *   FUN_80008434 / FUN_80009340          anim object create / tick
 *   FUN_80007028 / FUN_8000746c          cell object create / draw
 *   FUN_800075b8 / FUN_80007fd4          seq object create / tick
 * plus the 60-entry opcode table at 0x800E5620.
 */
#include "bm3.h"

#include <stdlib.h>
#include <string.h>

/* ---- big-endian scalar reads -------------------------------------------- */

static unsigned int be32(const unsigned char *d, size_t o)
{
    return ((unsigned int)d[o] << 24) | ((unsigned int)d[o + 1] << 16) |
           ((unsigned int)d[o + 2] << 8) | (unsigned int)d[o + 3];
}

static unsigned int be16(const unsigned char *d, size_t o)
{
    return ((unsigned int)d[o] << 8) | (unsigned int)d[o + 1];
}

static int sbe16(const unsigned char *d, size_t o)
{
    int v = (int)be16(d, o);
    return v >= 0x8000 ? v - 0x10000 : v;
}

/* The engine stores object x/y/scale/alpha into 16-bit fields, so a 24-bit
 * negative immediate from the evaluator must truncate rather than stay a huge
 * negative. Skipping this throws every such sprite millions of pixels
 * off-canvas: the scene renders black while the member counts look healthy. */
static int trunc16(int v)
{
    unsigned int u = ((unsigned int)v) & 0xffffu;
    return u >= 0x8000u ? (int)u - 0x10000 : (int)u;
}

/* ---- the Bemani LZSS stream --------------------------------------------- */

static unsigned char *lzss_decompress(const unsigned char *in, size_t n,
                                      size_t want, size_t *got)
{
    unsigned char *out;
    unsigned char win[0x1000];
    size_t ip = 0, op = 0;
    unsigned int wp = 0xFEE, flags = 0;

    out = (unsigned char *)malloc(want ? want : 1);
    if (out == 0)
        return 0;
    memset(win, 0, sizeof win);

    for (;;) {
        unsigned int bit;

        if ((flags & 0x100u) == 0) {
            if (ip >= n)
                break;
            flags = (unsigned int)in[ip++] | 0xFF00u;
        }
        bit = flags & 1u;
        flags >>= 1;

        if (bit) {                          /* literal */
            unsigned char c;

            if (ip >= n)
                break;
            c = in[ip++];
            if (op < want)
                out[op] = c;
            op++;
            win[wp] = c;
            wp = (wp + 1) & 0xFFF;
        } else {                            /* back-reference */
            unsigned int hi, lo, len, pos, i;

            if (ip + 1 >= n)
                break;
            hi = in[ip];
            lo = in[ip + 1];
            if (hi == 0 && lo == 0 && ip + 2 == n)
                break;                      /* the stream's own terminator */
            ip += 2;
            len = (lo & 0x0Fu) + 3u;
            pos = hi | ((lo << 4) & 0xF00u);
            for (i = 0; i < len; i++) {
                unsigned char c = win[pos];

                if (op < want)
                    out[op] = c;
                op++;
                win[wp] = c;
                pos = (pos + 1) & 0xFFF;
                wp = (wp + 1) & 0xFFF;
            }
        }
        if (want && op >= want)
            break;
    }
    if (got)
        *got = op < want ? op : want;
    return out;
}

/* ---- the GCZ sprite page ------------------------------------------------ */

int ez2_bm3_gcz_decode(const unsigned char *in, size_t n,
                       unsigned char **rgba, int *w, int *h)
{
    unsigned char *raw;
    unsigned char *px;
    size_t want, got = 0;
    int width, height;
    long i, count;

    if (in == 0 || n < 8 || rgba == 0)
        return 0;
    *rgba = 0;
    /* the container's size word is LITTLE-endian; everything inside is big */
    want = (size_t)in[0] | ((size_t)in[1] << 8) | ((size_t)in[2] << 16) |
           ((size_t)in[3] << 24);
    if (want < 24 || want > (64u << 20))
        return 0;
    raw = lzss_decompress(in + 4, n - 4, want, &got);
    if (raw == 0)
        return 0;
    if (got < 24 || raw[0] != 'G' || raw[1] != 'C') {
        free(raw);
        return 0;
    }
    width = (int)be16(raw, 12);
    height = (int)be16(raw, 14);
    if (width <= 0 || height <= 0 ||
        (size_t)width * (size_t)height * 2u + 24u > got) {
        /* the header can disagree; fall back to a square page */
        long pixels = (long)((got - 24) / 2);
        long side = 1;

        while (side * side < pixels)
            side++;
        if (side * side != pixels || side <= 0) {
            free(raw);
            return 0;
        }
        width = height = (int)side;
    }
    count = (long)width * (long)height;
    px = (unsigned char *)malloc((size_t)count * 4u);
    if (px == 0) {
        free(raw);
        return 0;
    }
    for (i = 0; i < count; i++) {
        unsigned int v = be16(raw, 24 + (size_t)i * 2u);
        unsigned int r = (v >> 10) & 0x1Fu;
        unsigned int g = (v >> 5) & 0x1Fu;
        unsigned int bl = v & 0x1Fu;

        px[i * 4 + 0] = (unsigned char)(r * 255u / 31u);
        px[i * 4 + 1] = (unsigned char)(g * 255u / 31u);
        px[i * 4 + 2] = (unsigned char)(bl * 255u / 31u);
        px[i * 4 + 3] = (v & 0x8000u) ? 255 : 0;
    }
    free(raw);
    *rgba = px;
    if (w) *w = width;
    if (h) *h = height;
    return 1;
}

/* ---- the INDEX.IDX ------------------------------------------------------ */

int ez2_bm3_looks_like(const unsigned char *d, size_t n)
{
    unsigned int script, pages, s0, s3;

    if (d == 0 || n < 424)
        return 0;
    script = be32(d, 0);
    pages = be32(d, 4);
    s0 = be32(d, 8);
    s3 = be32(d, 20);
    if (script < 32 || script > n || pages == 0 || pages > EZ2_BM3_PAGES)
        return 0;
    /* section[3] is ZERO in the forty-one scenes that hold no anim table at
     * all - the CORE reaction clips are built from cells alone - so an empty
     * anim section is a valid scene, not a rejected one. */
    if (s0 < 24 || s0 > script || s3 > script || (s3 != 0 && s3 < s0))
        return 0;
    /* the page-name table sits right before section[0] and is ASCII */
    return d[24] == '/' || d[24] == '\\' ||
           (d[24] >= 'A' && d[24] <= 'Z') || (d[24] >= 'a' && d[24] <= 'z');
}

int ez2_bm3_parse(unsigned char *data, size_t size, ez2_bm3 *out)
{
    unsigned int i;
    size_t o;
    int n;

    if (data == 0 || out == 0 || size < 424)
        return 0;
    memset(out, 0, sizeof *out);
    out->data = data;
    out->size = size;
    out->script = be32(data, 0);
    out->npages = be32(data, 4);
    for (i = 0; i < 4; i++)
        out->sec[i] = be32(data, 8 + i * 4);
    if (out->script > size || out->npages > EZ2_BM3_PAGES)
        return 0;
    for (i = 0; i < 4; i++)
        if (out->sec[i] > size)
            return 0;
    /* A ZERO section[3] MEANS NO ANIM TABLE, not a broken file: the CORE
     * reaction clips are built from cells alone. Only an ordered, non-zero
     * offset has to sit between its neighbours. */
    if (out->sec[0] > out->sec[1] || out->sec[1] > out->sec[2] ||
        out->sec[2] > out->script)
        return 0;
    if (out->sec[3] != 0 &&
        (out->sec[3] < out->sec[2] || out->sec[3] > out->script))
        return 0;

    /* page names: 32-byte slots from +24, which is also what puts section[0]
     * at 24 + 12*32 = 408 in a typical scene */
    out->npage_names = 0;
    for (i = 0; i < EZ2_BM3_PAGES; i++) {
        o = 24 + (size_t)i * 32u;
        if (o + 32 > size || o + 32 > out->sec[0])
            break;
        memcpy(out->page[i], data + o, 31);
        out->page[i][31] = 0;
        if (out->page[i][0])
            out->npage_names = (int)i + 1;
    }

    /* cells: section[0] + 4, 8 bytes each */
    if (out->sec[1] > out->sec[0] + 4) {
        n = (int)((out->sec[1] - out->sec[0] - 4) / 8);
        if (n > 0) {
            out->cells = (ez2_bm3_cell *)calloc((size_t)n, sizeof *out->cells);
            if (out->cells == 0)
                return 0;
            for (i = 0; i < (unsigned int)n; i++) {
                o = out->sec[0] + 4 + (size_t)i * 8u;
                out->cells[i].x = (unsigned short)be16(data, o);
                out->cells[i].y = (unsigned short)be16(data, o + 2);
                out->cells[i].w = (unsigned short)be16(data, o + 4);
                out->cells[i].h = (unsigned short)be16(data, o + 6);
            }
            out->ncells = n;
        }
    }

    /* anims: section[3] + 4, 0x20 each; tracks are byte offsets from section[2] */
    out->anim_base = out->sec[3] + 4;
    /* TRACK OFFSETS ARE FILE-ABSOLUTE, NOT RELATIVE TO section[2]. The loader
     * copies the whole scene into its 64 KB slot and hands the compositor a
     * pointer four bytes into it, so a record's `tpos`/`tscale`/`talpha` is a
     * byte offset from the start of the FILE plus four. The check that settles
     * it: read that way, a flipbook member's key times come out equal to its
     * own frame window - `win(0,2)` with keys at t=0 and t=2, `win(2,4)` with
     * keys at t=2 and t=4 - and the smallest offset in 448 of the 457 scenes
     * with an anim table is exactly `section[2] + 8`, where the pool starts. */
    out->track_base = 4;
    out->nanims = (out->sec[3] != 0 && out->script > out->anim_base)
                    ? (int)((out->script - out->anim_base) / 0x20u) : 0;

    /* run starts: run 0 at record 0, run n after the n-th terminator */
    if (out->nanims > 0) {
        int cap = out->nanims + 2, k = 0;

        out->run_start = (int *)calloc((size_t)cap, sizeof(int));
        if (out->run_start == 0) {
            ez2_bm3_free(out);
            return 0;
        }
        out->run_start[k++] = 0;
        for (i = 0; i < (unsigned int)out->nanims && k < cap; i++) {
            if (sbe16(data, out->anim_base + (size_t)i * 0x20u) < 0)
                out->run_start[k++] = (int)i + 1;
        }
        out->nruns = k;
    }
    return 1;
}

void ez2_bm3_free(ez2_bm3 *b)
{
    if (b == 0)
        return;
    free(b->cells);
    free(b->run_start);
    b->cells = 0;
    b->run_start = 0;
    b->ncells = b->nanims = b->nruns = 0;
}

int ez2_bm3_anim_at(const ez2_bm3 *b, int index, ez2_bm3_anim *out)
{
    size_t o;

    if (b == 0 || out == 0 || index < 0 || index >= b->nanims)
        return 0;
    o = b->anim_base + (size_t)index * 0x20u;
    if (o + 0x20 > b->size)
        return 0;
    out->type  = (short)sbe16(b->data, o);
    out->cell  = (short)sbe16(b->data, o + 2);
    out->dur   = (short)sbe16(b->data, o + 6);
    out->start = (short)sbe16(b->data, o + 8);
    out->end   = (short)sbe16(b->data, o + 10);
    out->bias  = (short)sbe16(b->data, o + 12);
    out->p6    = (short)sbe16(b->data, o + 16);
    out->p7    = (short)sbe16(b->data, o + 18);
    out->tpos   = (int)be32(b->data, o + 20);
    out->tscale = (int)be32(b->data, o + 24);
    out->talpha = (int)be32(b->data, o + 28);
    return 1;
}

int ez2_bm3_run_index(const ez2_bm3 *b, int run_id)
{
    if (b == 0 || run_id < 0 || run_id >= b->nruns)
        return -1;
    return b->run_start[run_id];
}

int ez2_bm3_run_end(const ez2_bm3 *b, int start)
{
    ez2_bm3_anim a;
    int i = start;

    if (b == 0 || start < 0)
        return start;
    while (i < b->nanims && ez2_bm3_anim_at(b, i, &a) && a.type >= 0)
        i++;
    return i;
}

int ez2_bm3_run_frames(const ez2_bm3 *b, int start)
{
    ez2_bm3_anim a;
    int end = ez2_bm3_run_end(b, start);

    if (b == 0 || end >= b->nanims || !ez2_bm3_anim_at(b, end, &a))
        return 1;
    return a.end > 0 ? a.end : 1;
}

/* ---- keyframe tracks ---------------------------------------------------- */

/* SAMPLE A KEYFRAME TRACK exactly as FUN_80008a9c walks one.
 *
 * Two cursors: `prev` trails `cur` while `cur`'s time is non-negative and not
 * past `t`. Then there are three cases and the original takes them in this
 * order - `cur` never moved, so `t` is before the first key and the FIRST
 * key's value is held; `cur` ran onto the terminator, so the LAST key's value
 * is held; otherwise interpolate between the two. A track whose very first
 * key has a negative time contributes nothing at all, which is how the format
 * says "no track" for an offset that is not zero.
 *
 * There is NO "the track ends where the times stop increasing" rule. That was
 * a guess, and it truncated tracks that legitimately share the pool with their
 * neighbours. */
static int track_sample(const ez2_bm3 *b, int offset, int t, int stride,
                        int wide, int *pa, int *pb)
{
    size_t prev, cur;
    int n = 0;

    if (b == 0 || offset <= 0)
        return 0;
    prev = cur = (size_t)b->track_base + (size_t)offset;
    if (cur + (size_t)stride > b->size)
        return 0;

    while (cur + (size_t)stride <= b->size && n < 4096) {
        int kt = sbe16(b->data, cur);

        if (kt < 0 || kt > t)
            break;
        prev = cur;
        cur += (size_t)stride;
        n++;
    }
    if (sbe16(b->data, prev) < 0)
        return 0;

    {
        size_t use = prev;
        int interp = 0;

        if (cur == prev) {
            use = cur;                      /* before the first key */
        } else if (cur + (size_t)stride > b->size ||
                   sbe16(b->data, cur) < 0) {
            use = prev;                     /* past the last key */
        } else {
            interp = 1;
        }
        if (!interp) {
            if (pa) *pa = wide ? sbe16(b->data, use + 2) : b->data[use + 2];
            if (pb) *pb = wide ? sbe16(b->data, use + 4) : b->data[use + 3];
            return 1;
        }
        {
            int t0 = sbe16(b->data, prev), t1 = sbe16(b->data, cur);
            int a0 = wide ? sbe16(b->data, prev + 2) : b->data[prev + 2];
            int a1 = wide ? sbe16(b->data, cur + 2)  : b->data[cur + 2];
            int b0 = wide ? sbe16(b->data, prev + 4) : b->data[prev + 3];
            int b1 = wide ? sbe16(b->data, cur + 4)  : b->data[cur + 3];
            int d = t1 - t0;

            if (d == 0)
                d = 1;
            if (pa) *pa = a0 + (a1 - a0) * (t - t0) / d;
            if (pb) *pb = b0 + (b1 - b0) * (t - t0) / d;
            return 1;
        }
    }
}

int ez2_bm3_track8(const ez2_bm3 *b, int offset, int t, int *a, int *bo)
{
    return track_sample(b, offset, t, 8, 1, a, bo);
}

int ez2_bm3_track4(const ez2_bm3 *b, int offset, int t, int *a, int *bo)
{
    return track_sample(b, offset, t, 4, 0, a, bo);
}

/* ---- the VM ------------------------------------------------------------- */

static const int GROUP_BASE[3] = { 0, 0xc, 0x14 };
static const int GROUP_MAX[3]  = { 0xc, 0x8, 0x6 };

static unsigned int vm_rand(ez2_bm3_vm *vm)
{
    vm->rng = vm->rng * 1103515245u + 12345u;
    return (vm->rng >> 16) & 0x7fffu;
}

static int vm_range(ez2_bm3_vm *vm, int lo, int hi)
{
    if (hi < lo) { int t = lo; lo = hi; hi = t; }
    if (hi == lo)
        return lo;
    return lo + (int)(vm_rand(vm) % (unsigned int)(hi - lo + 1));
}

/* FUN_80044cf0: every 32-bit operand is tagged. */
static int vm_eval(ez2_bm3_vm *vm, unsigned int v)
{
    if (v & 0x40000000u) {
        unsigned int i = v & 0xffffu;

        if (i == 0x22)
            return vm->variant;
        return i < EZ2_BM3_NVARS ? vm->var[i] : 0;
    }
    if (v & 0x80000000u)
        return vm_range(vm, (int)(v & 0x3fffu), (int)((v >> 16) & 0x3fffu));
    if (v & 0x20000000u) {
        int a = vm->var[(v & 0xffu) % EZ2_BM3_NVARS];
        int b = vm->var[((v >> 16) & 0xffu) % EZ2_BM3_NVARS];

        return vm_range(vm, a, b);
    }
    if (v & 0x1000000u)
        return (int)(v | 0xfe000000u);
    return (int)(v & 0xffffffu);
}

static unsigned int vm_u32(const ez2_bm3_vm *vm, size_t o)
{
    if (o + 4 > vm->sc->size)
        return 0;
    return be32(vm->sc->data, o);
}

static int vm_opnd(ez2_bm3_vm *vm, int off)
{
    size_t o = (size_t)vm->pc + (size_t)off;

    if (o + 4 > vm->sc->size)
        return 0;
    return vm_eval(vm, be32(vm->sc->data, o));
}

static void vm_start_thread(ez2_bm3_vm *vm, int tid);
static void vm_stop_thread(ez2_bm3_vm *vm, int tid);
static int  vm_run_thread(ez2_bm3_vm *vm, int tid);

/* FUN_80044134: load the segment the cursor points at. */
static void vm_load_segment(ez2_bm3_vm *vm)
{
    const ez2_bm3 *sc = vm->sc;
    size_t p = vm->cursor;
    int g, i;

    if (p + 4 > sc->size || be32(sc->data, p) == 0)
        p = vm->base;                      /* a zero count rewinds */
    for (g = 0; g < 3; g++)
        vm->ngid[g] = 0;
    for (g = 0; g < 3; g++) {
        unsigned int n;

        if (p + 4 > sc->size)
            return;
        n = be32(sc->data, p);
        p += 4;
        if (n > EZ2_BM3_NTHREAD)
            return;
        for (i = 0; i < (int)n; i++) {
            int tid;

            if (p + 8 > sc->size)
                return;
            tid = GROUP_BASE[g] + i;
            if (tid < EZ2_BM3_NTHREAD && i < GROUP_MAX[g]) {
                vm->thread[tid].a = be32(sc->data, p);
                vm->thread[tid].b = be32(sc->data, p + 4);
                vm->gid[g][vm->ngid[g]++] = tid;
            }
            p += 8;
        }
    }
    if (p + 4 > sc->size)
        return;
    vm->until = be32(sc->data, p);
    p += 4;
    vm->cursor = (unsigned int)p;

    /* FUN_80043ef0 leaves the cut index at -1 so the first hit selects 0;
     * FUN_80043fd4 picks the alternate at random; FUN_80044134 enables both
     * gates and clears the key mask. */
    vm->cur2 = -1;
    vm->cur3 = vm->ngid[2] > 0 ? (int)(vm_rand(vm) % (unsigned int)vm->ngid[2]) : -1;
    vm->allow_cut = 1;
    vm->allow_alt = 1;
    vm->keymask = 0;
    /* FUN_80044134 sets _DAT_802566b6 = 0xffff, which as a short is -1 and
     * means "no bar wait armed"; opcode 0x19 arms it. */
    vm->wait_measures = -1;
    vm->last_key = 0;

    vm->running = 0;
    vm->masked = 0;
    memset(vm->var, 0, sizeof vm->var);
    for (i = 0; i < vm->ngid[0]; i++)
        vm_start_thread(vm, vm->gid[0][i]);
}

static void vm_start_thread(ez2_bm3_vm *vm, int tid)
{
    ez2_bm3_thread *t;

    if (tid < 0 || tid >= EZ2_BM3_NTHREAD)
        return;
    if (vm->running & (1u << tid))
        vm_stop_thread(vm, tid);
    t = &vm->thread[tid];
    if (t->a && (size_t)vm->base + t->a + 4 <= vm->sc->size) {
        t->pc = vm->base + t->a;
        t->depth = 0;
        vm->running |= 1u << tid;
        vm->wait[tid] = 0;
    }
}

static void vm_stop_thread(ez2_bm3_vm *vm, int tid)
{
    ez2_bm3_thread *t;

    if (tid < 0 || tid >= EZ2_BM3_NTHREAD)
        return;
    if (vm->stopping & (1 << (tid & 31))) {
        vm->running &= ~(1u << tid);
        return;
    }
    vm->stopping |= 1 << (tid & 31);
    t = &vm->thread[tid];
    if (t->b && (vm->running & (1u << tid)) &&
        (size_t)vm->base + t->b + 4 <= vm->sc->size) {
        t->pc = vm->base + t->b;
        vm_run_thread(vm, tid);            /* the exit entry runs to completion */
        vm->running &= ~(1u << tid);
    }
    vm->stopping &= ~(1 << (tid & 31));
}

/* ---- object helpers ----------------------------------------------------- */

static int obj_new(ez2_bm3_vm *vm, int kind, int index, int x, int y, int layer,
                   int flags)
{
    int i, slot = -1;

    for (i = 0; i < vm->nobj; i++)
        if (!vm->obj[i].alive) { slot = i; break; }
    if (slot < 0) {
        if (vm->nobj >= EZ2_BM3_MAXOBJ)
            return -1;
        slot = vm->nobj++;
    }
    memset(&vm->obj[slot], 0, sizeof vm->obj[slot]);
    vm->obj[slot].kind = kind;
    vm->obj[slot].index = index;
    vm->obj[slot].x = x;
    vm->obj[slot].y = y;
    vm->obj[slot].sx = vm->obj[slot].sy = 0x40;
    vm->obj[slot].speed = 100;
    vm->obj[slot].endframe = 1;
    vm->obj[slot].alpha = 0x10;
    vm->obj[slot].flags = flags;
    vm->obj[slot].layer = layer;
    vm->obj[slot].alive = 1;
    vm->obj[slot].seq = slot;
    return slot;
}

static void slot_set(ez2_bm3_vm *vm, int *tab, int slot, int oi)
{
    if (slot < 0 || slot >= EZ2_BM3_NSLOT)
        return;
    if (tab[slot] >= 0 && tab[slot] < EZ2_BM3_MAXOBJ)
        vm->obj[tab[slot]].alive = 0;
    tab[slot] = oi;
}

static void slot_del(ez2_bm3_vm *vm, int *tab, int slot)
{
    if (slot < 0 || slot >= EZ2_BM3_NSLOT)
        return;
    if (tab[slot] >= 0 && tab[slot] < EZ2_BM3_MAXOBJ)
        vm->obj[tab[slot]].alive = 0;
    tab[slot] = -1;
}

static ez2_bm3_obj *slot_get(ez2_bm3_vm *vm, int *tab, int slot)
{
    if (slot < 0 || slot >= EZ2_BM3_NSLOT)
        return 0;
    if (tab[slot] < 0 || tab[slot] >= EZ2_BM3_MAXOBJ)
        return 0;
    if (!vm->obj[tab[slot]].alive)
        return 0;
    return &vm->obj[tab[slot]];
}

/* command sizes; 0 means the handler sets the PC itself */
/* THE OPCODE TABLE HAS 0x41 ENTRIES AND IT STARTS FIVE SLOTS EARLIER THAN THE
 * ONE THAT IS EASY TO FIND. FUN_80044bb0 dispatches through a table whose
 * first entry is the thread terminator; the obvious run of sixty handlers in
 * the image begins at the SIXTH entry, so reading the table from there
 * renumbers every opcode by five and desynchronises the walk at the first
 * instruction whose length then comes out wrong. The five that were missing
 * are 0x00 end, 0x01 nop, 0x02 jump, 0x03 count-down loop and 0x04 hold, and
 * with them in place a thread body ends exactly on the next entry point.
 *
 * Each length here is the increment the handler applies to the program
 * counter (`_DAT_802566c8 += n` at its tail). A zero means the handler sets
 * the counter itself: 0x00/0x04 leave it alone, 0x02/0x03/0x11/0x1b jump, and
 * 0x1d/0x1e/0x1f (the group tables) and 0x21 (the shuffle) are
 * variable-length and compute their own end. */
static int cmd_size(int op)
{
    static const unsigned char sz[0x41] = {
        /* 00 */ 0x00,0x04,0x00,0x00,0x00,
        /* 05 */ 0x14,0x08,0x08,0x14,0x08,0x14,0x08,0x04,0x08,0x0c,0x08,0x04,
        /* 11 */ 0x00,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x08,0x08,0x00,0x10,
        /* 1d */ 0x00,0x00,0x00,0x0c,0x00,0x04,0x08,0x08,0x08,0x10,0x10,0x10,
        /* 29 */ 0x0c,0x0c,0x0c,0x0c,0x0c,0x10,0x10,0x10,0x08,0x08,0x04,0x04,
        /* 35 */ 0x08,0x54,0x04,0x04,0x08,0x0c,0x08,0x04,0x04,0x08,0x24,0x18
    };
    return (op >= 0 && op <= 0x40) ? (int)sz[op] : -1;
}

/* Opcodes 0x18/0x19/0x1a: a 24-byte record whose last two words are a
 * (main, exit) entry pair for one thread in group 1/2/3. Reading
 * FUN_80046018 literally as a {count, pairs} re-read never matched the bytes;
 * GIRL's three consecutive 0x1a name three real bodies sharing one teardown. */
/* Opcodes 0x18 / 0x19 / 0x1a - FUN_80045e68, FUN_80045f58, FUN_80046018.
 *
 * NOT a fixed record. Each one REPLACES A WHOLE GROUP'S THREAD TABLE, and the
 * table is read inline out of the instruction stream by FUN_80043e1c /
 * FUN_80043ef0 / FUN_80043fd4: a u32 count, then that many (main, exit)
 * offset pairs - the very same shape `vm_load_segment` reads out of the
 * segment playlist. The instruction is therefore `8 + 8 * count` bytes long
 * and nothing shorter, so modelling it as a fixed 24-byte spawn desynchronised
 * the walk at the first one it met and every object created afterwards landed
 * at a garbage slot and a garbage position.
 *
 * Group 1 stops its old threads (running each one's exit entry) and starts the
 * new ones immediately; groups 2 and 3 only stop theirs, because their threads
 * are started by the note stepper. Group 3 also picks its live thread at
 * random, group 2 leaves none selected until the first hit. */
static int op_group(ez2_bm3_vm *vm, int group)
{
    const unsigned char *d = vm->sc->data;
    size_t pc = vm->pc;
    unsigned int cnt;
    int i, save = vm->cur, keep;

    if (pc + 8 > vm->sc->size) {
        vm->pc = (unsigned int)vm->sc->size;
        return -1;
    }
    cnt = be32(d, pc + 4);
    if (cnt > 0x100u || pc + 8 + (size_t)cnt * 8u > vm->sc->size) {
        vm->pc = (unsigned int)vm->sc->size;
        return -1;
    }

    for (i = 0; i < vm->ngid[group]; i++) {
        int tid = vm->gid[group][i];

        vm_stop_thread(vm, tid);
        vm->running &= ~(1u << tid);
    }
    vm->cur = save;

    keep = (int)cnt;
    if (keep > GROUP_MAX[group])
        keep = GROUP_MAX[group];
    vm->ngid[group] = 0;
    for (i = 0; i < keep; i++) {
        int tid = GROUP_BASE[group] + i;

        vm->thread[tid].a = be32(d, pc + 8 + (size_t)i * 8u);
        vm->thread[tid].b = be32(d, pc + 12 + (size_t)i * 8u);
        vm->gid[group][vm->ngid[group]++] = tid;
    }
    vm->pc = (unsigned int)(pc + 8 + (size_t)cnt * 8u);

    if (group == 0) {
        for (i = 0; i < vm->ngid[0]; i++)
            vm_start_thread(vm, vm->gid[0][i]);
        vm->cur = save;
    } else if (group == 1) {
        vm->cur2 = -1;
    } else {
        vm->cur3 = vm->ngid[2] > 0
                 ? (int)(vm_rand(vm) % (unsigned int)vm->ngid[2]) : -1;
    }
    return 0;
}

/* One command. Returns the handler's value: -1 pops the call stack. */
static int vm_step(ez2_bm3_vm *vm, int op)
{
    const unsigned char *d = vm->sc->data;
    size_t pc = vm->pc;
    int sz = cmd_size(op);
    int slot, res, x, y, a, b, idx;
    ez2_bm3_obj *o;

    switch (op) {
    /* FUN_80044dbc - END. Returns without touching the program counter; the
     * dispatcher takes that as a return, popping the call stack or, at depth
     * zero, ending the thread. Every thread body in the library finishes on
     * one, exactly where the next entry point begins. */
    case 0x00: return -1;

    /* FUN_80044ddc - NOP. */
    case 0x01: vm->pc += 4; return 0;

    /* FUN_80044e10 - JUMP, to `base + word`. */
    case 0x02:
        if (pc + 8 > vm->sc->size) { vm->pc = (unsigned int)vm->sc->size; return -1; }
        vm->pc = vm->base + vm_u32(vm, pc + 4);
        return 0;

    /* FUN_80044e58 - COUNT-DOWN LOOP. Decrements the variable named by the
     * byte at +2 (never below zero) and jumps back to `base + word` until it
     * reaches zero, then falls through. */
    case 0x03: {
        int i = d[pc + 2] % EZ2_BM3_NVARS;

        if (pc + 8 > vm->sc->size) { vm->pc = (unsigned int)vm->sc->size; return -1; }
        if (vm->var[i] > 0)
            vm->var[i]--;
        if (vm->var[i] == 0)
            vm->pc += 8;
        else
            vm->pc = vm->base + vm_u32(vm, pc + 4);
        return 0;
    }

    /* FUN_80044f18 - HOLD. Does nothing and does not advance, so the thread
     * re-runs it every frame and stays where it is. The original relies on the
     * instruction's own wait byte to yield; returning 1 here says the same
     * thing without letting a zero wait spin the interpreter. */
    case 0x04: return 1;

    case 0x05:                              /* anim.new */
        slot = vm_opnd(vm, 4);
        res = vm_opnd(vm, 8);
        x = trunc16(vm_opnd(vm, 0xc));
        y = trunc16(vm_opnd(vm, 0x10));
        /* THE REFERENCE IS A RECORD INDEX, NOT A RUN NUMBER. FUN_80006144
         * packs the low 16 bits of the operand straight into the handle as
         * the record to start at, and FUN_800083b0 reads the run's length
         * from there; FUN_80008248, which does convert a run number, is not
         * reached from any opcode. */
        idx = res & 0xffff;
        if (idx >= 0 && idx < vm->sc->nanims) {
            int oi = obj_new(vm, EZ2_BM3_ANIM, idx, x, y,
                             10 - d[pc + 3] > 0 ? 10 - d[pc + 3] : 0, d[pc + 2]);
            if (oi >= 0) {
                vm->obj[oi].endframe = ez2_bm3_run_frames(vm->sc, idx);
                slot_set(vm, vm->anim, slot, oi);
            }
        }
        vm->pc += 0x14;
        return 0;
    case 0x06: slot_del(vm, vm->anim, vm_opnd(vm, 4)); vm->pc += 8; return 0;
    case 0x07:                              /* skip the next until it finished */
        o = slot_get(vm, vm->anim, vm_opnd(vm, 4));
        if (o == 0 || (o->flags & 8))
            vm->pc += 8;
        return 0;
    case 0x08:                              /* cell.new */
        slot = vm_opnd(vm, 4);
        res = vm_opnd(vm, 8);
        x = trunc16(vm_opnd(vm, 0xc));
        y = trunc16(vm_opnd(vm, 0x10));
        {
            int oi = obj_new(vm, EZ2_BM3_CELL, res & 0xffff, x, y,
                             10 - d[pc + 3] > 0 ? 10 - d[pc + 3] : 0, 0);
            if (oi >= 0)
                slot_set(vm, vm->cell, slot, oi);
        }
        vm->pc += 0x14;
        return 0;
    case 0x09: slot_del(vm, vm->cell, vm_opnd(vm, 4)); vm->pc += 8; return 0;
    case 0x0a:                              /* seq.new */
        slot = vm_opnd(vm, 4);
        res = vm_opnd(vm, 8);
        x = trunc16(vm_opnd(vm, 0xc));
        y = trunc16(vm_opnd(vm, 0x10));
        {
            int oi = obj_new(vm, EZ2_BM3_SEQ, res & 0xffff, x, y,
                             10 - d[pc + 3] > 0 ? 10 - d[pc + 3] : 0, 0);
            if (oi >= 0)
                slot_set(vm, vm->seqs, slot, oi);
        }
        vm->pc += 0x14;
        return 0;
    case 0x0b: slot_del(vm, vm->seqs, vm_opnd(vm, 4)); vm->pc += 8; return 0;

    /* FUN_800454ac - THE BACKDROP. The halfword at +2 is an ARGB1555 colour
     * the whole canvas is cleared to before anything else draws (FUN_8003b2b8
     * stores it with the opacity bit forced on, and FUN_800376bc fills
     * 640x480 with it).
     *
     * ONLY EXACTLY 0xFFFF TURNS IT OFF, and the value is UNSIGNED. The handler
     * compares the halfword against -1 but hands the setter the unsigned one,
     * so a colour with its top bit already set - which is most of them, since
     * a saturated one carries the opacity flag - is a colour, not a switch.
     * Treating every negative halfword as "no backdrop" threw away the ground
     * these scenes stand on, and left their sprites as bare rectangles of
     * whatever flat colour the artist keyed them against. */
    case 0x0c: {
        unsigned int v = be16(d, pc + 2);

        vm->backdrop = (v == 0xffffu) ? -1 : (int)(v | 0x8000u);
        vm->pc += 4;
        return 0;
    }

    case 0x0d: vm->var[d[pc + 2] % EZ2_BM3_NVARS] = vm_opnd(vm, 4);
               vm->pc += 8; return 0;
    case 0x0e: {                            /* add, wrapping in [lo,hi] */
        int i = d[pc + 2] % EZ2_BM3_NVARS;
        int lo = sbe16(d, pc + 4), hi = sbe16(d, pc + 6);

        vm->var[i] += vm_opnd(vm, 8);
        if (hi > lo) {
            if (vm->var[i] > hi) vm->var[i] -= (hi - lo) + 1;
            if (vm->var[i] < lo) vm->var[i] += (hi - lo) + 1;
        }
        vm->pc += 0xc;
        return 0;
    }
    case 0x0f: vm->var[d[pc + 2] % EZ2_BM3_NVARS] *= vm_opnd(vm, 4);
               vm->pc += 8; return 0;
    case 0x10: { int i = d[pc + 2] % EZ2_BM3_NVARS;
                 vm->var[i] = ~vm->var[i]; vm->pc += 4; return 0; }
    case 0x3e: vm->var[d[pc + 2] % EZ2_BM3_NVARS] += vm_opnd(vm, 4);
               vm->pc += 8; return 0;
    case 0x3d: vm->var[be16(d, pc + 2) % EZ2_BM3_NVARS] =
                   (int)(vm_rand(vm) & 0xffffu);
               vm->pc += 4; return 0;
    case 0x21: {                            /* shuffle a set of variables */
        int n = d[pc + 2], i, sz2;

        if (pc + 3 + (size_t)n > vm->sc->size) { vm->pc = (unsigned int)vm->sc->size; return -1; }
        for (i = n - 1; i > 0; i--) {
            int j = (int)(vm_rand(vm) % (unsigned int)(i + 1));
            int ia = d[pc + 3 + i] % EZ2_BM3_NVARS;
            int ib = d[pc + 3 + j] % EZ2_BM3_NVARS;
            int t = vm->var[ia];

            vm->var[ia] = vm->var[ib];
            vm->var[ib] = t;
        }
        sz2 = 3 + n;
        while (sz2 % 4)
            sz2++;
        vm->pc += (unsigned int)sz2;
        return 0;
    }

    case 0x11: {                            /* switch */
        int n = d[pc + 3], i;
        int v = vm->var[d[pc + 2] % EZ2_BM3_NVARS];
        unsigned int tgt = 0;
        int found = 0;

        if (pc + 4 + (size_t)n * 8u > vm->sc->size) { vm->pc = (unsigned int)vm->sc->size; return -1; }
        for (i = 0; i < n; i++) {
            if ((int)be32(d, pc + 4 + (size_t)i * 8u) == v) {
                tgt = be32(d, pc + 8 + (size_t)i * 8u);
                found = 1;
                break;
            }
        }
        if (!found && n)
            tgt = be32(d, pc + 8);
        vm->pc = vm->base + tgt;
        return 0;
    }
    case 0x1b: {                            /* call */
        ez2_bm3_thread *t = &vm->thread[vm->cur];

        if (pc + 8 > vm->sc->size) { vm->pc = (unsigned int)vm->sc->size; return -1; }
        if (t->depth < EZ2_BM3_STACK)
            t->stack[t->depth++] = (unsigned int)(pc + 8);
        vm->pc = vm->base + be32(d, pc + 4);
        return 0;
    }
    case 0x1a: { int v = vm_opnd(vm, 4); vm->pc += 8; return v; }
    case 0x19: {                            /* wait until a bar count */
        /* FUN_80045bcc. THE INSTRUCTION IS RE-EXECUTED UNTIL THE BAR COUNTER
         * REACHES THE VALUE IT NAMED, and it names it only once: on the first
         * pass it stores the operand and does NOT advance the program counter;
         * FUN_80043968 decrements the stored value once per bar; when it
         * reaches zero the instruction clears the state and falls through.
         * Advancing straight past it - which this did - runs a thread's
         * per-bar animation at full speed instead of bar by bar. 204 uses in
         * the library. Yielding a frame is how a handler that does not move
         * the counter must behave here: `hold` (0x04) does the same. */
        if (vm->wait_measures < 0) {
            vm->wait_measures = vm_opnd(vm, 4);
        } else if (vm->wait_measures == 0) {
            vm->wait_measures = -1;
            vm->pc += 8;
            return 0;
        }
        return 1;
    }
    case 0x1c: {                            /* spawn a child group-1 thread */
        int v, save = vm->cur;

        if (pc + 0x10 > vm->sc->size) { vm->pc = (unsigned int)vm->sc->size; return -1; }
        v = vm_opnd(vm, 4);
        vm->pc += 0x10;
        if (v >= 0 && v < vm->ngid[0]) {
            int tid = vm->gid[0][v];

            vm_stop_thread(vm, tid);
            vm->thread[tid].a = be32(d, pc + 8);
            vm->thread[tid].b = be32(d, pc + 0xc);
            vm_start_thread(vm, tid);
            vm->cur = save;
        }
        return 0;
    }
    case 0x1d: return op_group(vm, 0);
    case 0x1e: return op_group(vm, 1);
    case 0x1f: return op_group(vm, 2);

    case 0x12: vm->allow_cut = sbe16(d, pc + 2); vm->pc += 4; return 0;
    case 0x13: vm->allow_alt = sbe16(d, pc + 2); vm->pc += 4; return 0;
    case 0x22: vm->keymask = sbe16(d, pc + 2); vm->pc += 4; return 0;
    case 0x33: vm->var[be16(d, pc + 2) % EZ2_BM3_NVARS] = vm->last_key;
               vm->pc += 4; return 0;
    case 0x14: vm->saved_mask = vm->masked; vm->pc += 4; return 0;
    case 0x15: vm->masked = vm->saved_mask; vm->pc += 4; return 0;
    case 0x16: vm->masked |= 0xfffu; vm->pc += 4; return 0;
    case 0x31: vm->masked |= vm_u32(vm, pc + 4); vm->pc += 8; return 0;
    case 0x32: vm->masked &= ~vm_u32(vm, pc + 4); vm->pc += 8; return 0;
    case 0x17: { int i; for (i = 0; i < vm->nobj; i++) vm->obj[i].flags |= 4; }
               vm->pc += 4; return 0;
    case 0x18: { int i; for (i = 0; i < vm->nobj; i++) vm->obj[i].flags &= ~4; }
               vm->pc += 4; return 0;

    /* WHICH SLOT TABLE A `<kind>.<verb>` OPCODE ADDRESSES IS THE OPCODE'S OWN
     * LABEL, AND NOTHING ELSE. Every ternary below used to test the PRE-SHIFT
     * numbering (0x1e for anim.show, 0x21 for anim.pos, ...) while the `case`
     * labels were the real ones, so all five fell through to `vm->cell` and
     * every anim.* and seq.* instruction in the library was a silent no-op:
     * measured over the disc, 0 of 642,935 `anim.show` lookups hit and 74
     * million `anim.pos` applications landed on empty cell slots. The mapping
     * is not a guess - it is the table base each original handler touches,
     * with the +5 the opcode table's real start implies (FUN_80046334 reads
     * -0x7fda9e48 for old 0x1e, FUN_800463bc reads -0x7fda9c48 for old 0x1f,
     * FUN_80046444 reads -0x7fda9d48 for old 0x20, and the same three bases
     * repeat for pos, speed, alpha and scale in that order). */
    case 0x23: case 0x24: case 0x25: {      /* show / hide one object */
        int *tab = (op == 0x23) ? vm->anim : (op == 0x24) ? vm->seqs : vm->cell;

        o = slot_get(vm, tab, vm_opnd(vm, 4));
        if (o) {
            if (sbe16(d, pc + 2) == 0) o->flags |= 4;
            else                       o->flags &= ~4;
        }
        vm->pc += 8;
        return 0;
    }
    case 0x26: case 0x27: case 0x28: {      /* position */
        int *tab = (op == 0x26) ? vm->anim : (op == 0x27) ? vm->seqs : vm->cell;

        o = slot_get(vm, tab, vm_opnd(vm, 4));
        x = trunc16(vm_opnd(vm, 8));
        y = trunc16(vm_opnd(vm, 0xc));
        if (o) { o->x = x; o->y = y; }
        vm->pc += 0x10;
        return 0;
    }
    case 0x2e: case 0x2f: case 0x30: {      /* scale */
        int *tab = (op == 0x2e) ? vm->anim : (op == 0x2f) ? vm->seqs : vm->cell;

        o = slot_get(vm, tab, vm_opnd(vm, 4));
        a = trunc16(vm_opnd(vm, 8));
        b = trunc16(vm_opnd(vm, 0xc));
        if (o) { o->sx = a ? a : 0x40; o->sy = b ? b : 0x40; }
        vm->pc += 0x10;
        return 0;
    }
    case 0x2b: case 0x2c: case 0x2d: {      /* alpha */
        int *tab = (op == 0x2b) ? vm->anim : (op == 0x2c) ? vm->seqs : vm->cell;

        o = slot_get(vm, tab, vm_opnd(vm, 4));
        a = trunc16(vm_opnd(vm, 8));
        if (o) o->alpha = a < 0 ? 0 : (a > 16 ? 16 : a);
        vm->pc += 0xc;
        return 0;
    }
    case 0x29: case 0x2a: {                 /* playback speed */
        int *tab = (op == 0x29) ? vm->anim : vm->seqs;

        o = slot_get(vm, tab, vm_opnd(vm, 4));
        a = trunc16(vm_opnd(vm, 8));
        if (o) o->speed = a;
        vm->pc += 0xc;
        return 0;
    }
    case 0x20:                              /* set an anim's frame counter */
        o = slot_get(vm, vm->anim, vm_opnd(vm, 4));
        a = trunc16(vm_opnd(vm, 8));
        if (o) o->frame = a;
        vm->pc += 0xc;
        return 0;
    case 0x35: {                            /* cell.new, short form */
        /* LAYER 10, WHICH IS THE BACK - not 0. FUN_80046de4 calls
         * FUN_80007028(uVar2, 1, 0, 0, 0, &DAT_802566a8, 10) for this opcode,
         * the one place a create passes a layer as a literal rather than
         * `10 - the byte at +3`. The layer is the display list's priority and
         * a HIGHER number is further away, so a short-form cell belongs behind
         * everything; at layer 0 it was painted over the sprites it is the
         * backdrop for. 890 uses in the library, and 419 of the 498 scenes
         * change when it moves. */
        int oi = obj_new(vm, EZ2_BM3_CELL, (int)be16(d, pc + 4), 0, 0, 10, 0);

        if (oi >= 0)
            slot_set(vm, vm->cell, (int)be16(d, pc + 2), oi);
        vm->pc += 8;
        return 0;
    }
    default:
        break;
    }
    if (sz <= 0) {
        vm->pc = (unsigned int)vm->sc->size;
        return -1;
    }
    vm->pc += (unsigned int)sz;
    return 0;
}

/* FUN_80044bb0: run one thread until it yields a frame wait. */
static int vm_run_thread(ez2_bm3_vm *vm, int tid)
{
    int wait = 0, guard = 0;

    vm->cur = tid;
    vm->pc = vm->thread[tid].pc;
    for (;;) {
        int op, wb, r;

        if (++guard > 20000)
            return -1;                      /* runaway script */
        if (wait != 0) {
            vm->thread[tid].pc = vm->pc;
            return wait;
        }
        if (vm->pc + 4 > vm->sc->size)
            return -1;
        op = vm->sc->data[vm->pc];
        if (op > 0x40)
            return -1;
        {
            int need = cmd_size(op);

            if (need > 0 && vm->pc + (unsigned int)need > vm->sc->size)
                return -1;
        }
        wb = vm->sc->data[vm->pc + 1];
        r = vm_step(vm, op);
        wait = wb;
        if (r != -1) {
            if (r > 0)
                wait = r;
            continue;
        }
        if (vm->thread[tid].depth < 1)
            return -1;
        vm->thread[tid].depth--;
        vm->pc = vm->thread[tid].stack[vm->thread[tid].depth];
    }
}

void ez2_bm3_vm_init(ez2_bm3_vm *vm, const ez2_bm3 *sc, int variant)
{
    int i;

    if (vm == 0 || sc == 0)
        return;
    memset(vm, 0, sizeof *vm);
    vm->sc = sc;
    vm->variant = variant;
    vm->rng = 0x12345678u;
    vm->backdrop = -1;
    vm->base = sc->script + 8;
    vm->cursor = vm->base;
    for (i = 0; i < EZ2_BM3_NSLOT; i++)
        vm->anim[i] = vm->cell[i] = vm->seqs[i] = -1;
    vm_load_segment(vm);
}

/* FUN_80009340: advance every anim object's frame counter. */
/* FUN_80009340's object step, transcribed.
 *
 * Two things here are easy to get wrong and both were. The frame handed to the
 * compositor is taken BEFORE the counter advances, so the stored counter is
 * always one ahead of the picture - comparing the two against the running
 * arcade is what showed it. And a REVERSED object does not count down: the
 * counter still climbs and the drawn index is mirrored, `endframe - frame - 1`,
 * which reaches the same pictures in the opposite order but keeps the
 * end-of-run test the same for both directions. */
static void vm_tick_objects(ez2_bm3_vm *vm)
{
    int i;

    for (i = 0; i < vm->nobj; i++) {
        ez2_bm3_obj *o = &vm->obj[i];
        int sp, before;

        if (!o->alive || o->kind != EZ2_BM3_ANIM)
            continue;
        if (o->flags & 4)
            continue;
        if ((o->flags & 0x1b) == 8)
            continue;
        before = o->frame;
        sp = o->speed;
        if (sp == 100) {
            o->draw_frame = o->frame;
            o->frame++;
        } else if (sp < 0) {
            o->draw_frame = (o->endframe - o->frame) - 1;
            o->frac += (-sp) % 100;
            o->frame += o->frac / 100 + (-sp) / 100;
            o->frac %= 100;
        } else {
            o->draw_frame = o->frame;
            o->frac += sp % 100;
            o->frame += o->frac / 100 + sp / 100;
            o->frac %= 100;
        }
        if (o->frame >= o->endframe) {
            o->flags |= 8;
            if (o->flags & 2)       { o->frame = 0; o->speed = -o->speed; }
            else if (o->flags & 1)  { o->frame = 0; }
            else if (o->flags & 0x10) {
                o->frame = o->endframe > 0 ? o->endframe - 1 : 0;
            } else if (o->flags & 0x20) {
                o->frame = before;          /* hold on the frame it reached */
            }
        }
        if (o->frame < 0)
            o->frame = 0;
        if (o->draw_frame < 0)
            o->draw_frame = 0;
    }
}

/* FUN_800448c8: one 60 Hz tick over every running, unmasked thread. */
void ez2_bm3_vm_tick(ez2_bm3_vm *vm)
{
    int tid;

    if (vm == 0 || vm->sc == 0)
        return;
    for (tid = EZ2_BM3_NTHREAD - 1; tid >= 0; tid--) {
        unsigned int bit = 1u << tid;

        if (!(vm->running & bit) || (vm->masked & bit))
            continue;
        if (vm->wait[tid] > 0)
            vm->wait[tid]--;
        if (vm->wait[tid] == 0) {
            int w = vm_run_thread(vm, tid);

            vm->wait[tid] = w;
            if (w == -1) {
                vm_stop_thread(vm, tid);
                vm->running &= ~bit;
            }
        }
    }
    vm_tick_objects(vm);
}

/* FUN_80043968 / FUN_8004428c: the bar counter may pull in the next segment. */
void ez2_bm3_vm_bar(ez2_bm3_vm *vm, int measure)
{
    int tid;

    if (vm == 0 || vm->sc == 0)
        return;
    vm->measure = measure;
    /* FUN_80043968 decrements the bar wait once per bar, before the segment
     * test, and only while it is positive. */
    if (vm->wait_measures > 0)
        vm->wait_measures--;
    if (vm->until && (unsigned int)measure >= vm->until) {
        for (tid = EZ2_BM3_NTHREAD - 1; tid >= 0; tid--)
            if (vm->running & (1u << tid))
                vm_stop_thread(vm, tid);
        vm->running = 0;
        vm_load_segment(vm);
    }
}

/* FUN_80044448 / FUN_8004453c: stop whichever thread of a group is live. */
static void stop_group_current(ez2_bm3_vm *vm, int group, int idx)
{
    if (idx >= 0 && idx < vm->ngid[group])
        vm_stop_thread(vm, vm->gid[group][idx]);
}

/* FUN_80044338: a note was hit - step the cut list on by one and start it.
 * This is the change-the-picture-as-you-play behaviour every beatmania
 * background has, and for a generic scene it is the whole animation. */
void ez2_bm3_vm_hit(ez2_bm3_vm *vm, unsigned int lane_mask)
{
    int i;

    if (vm == 0 || vm->sc == 0 || vm->ngid[1] <= 0)
        return;
    for (i = 0; i < 8; i++)
        if (lane_mask & (1u << i))
            vm->last_key = i;
    /* the mask opcode 0x1d can veto lanes; a zero mask vetoes nothing */
    if (vm->keymask && (lane_mask & ~(unsigned int)vm->keymask) == 0)
        return;
    if (!vm->allow_cut)
        return;
    stop_group_current(vm, 1, vm->cur2);
    vm->cur2++;
    if (vm->cur2 >= vm->ngid[1])
        vm->cur2 = 0;
    stop_group_current(vm, 2, vm->cur3);
    vm_start_thread(vm, vm->gid[1][vm->cur2]);
}

/* FUN_800444b4: a note was missed - restart the alternate list's thread. */
void ez2_bm3_vm_miss(ez2_bm3_vm *vm)
{
    if (vm == 0 || vm->sc == 0 || vm->ngid[2] <= 0)
        return;
    if (!vm->allow_alt)
        return;
    stop_group_current(vm, 2, vm->cur3);
    if (vm->cur3 < 0 || vm->cur3 >= vm->ngid[2])
        return;
    stop_group_current(vm, 1, vm->cur2);
    vm_start_thread(vm, vm->gid[2][vm->cur3]);
}

int ez2_bm3_vm_draw_list(const ez2_bm3_vm *vm, int *out, int max)
{
    int i, n = 0, j;

    if (vm == 0 || out == 0)
        return 0;
    for (i = 0; i < vm->nobj && n < max; i++) {
        const ez2_bm3_obj *o = &vm->obj[i];

        if (!o->alive || (o->flags & 4))
            continue;
        /* THE HIGHEST LAYER IS THE FURTHEST BACK, so the list runs from high
         * to low and the last one drawn is the front.
         *
         * `layer` is `10 - the byte at +3` of the create instruction, which is
         * what the original hands the display list as a priority, and the
         * direction is not a guess: `BG/KICK` - the background of `12.4` -
         * spends its second half with a full-screen fire at layer 10 and two
         * dancers at 8 and 9. Sorted the other way the fire is painted last
         * and the song loses both dancers behind a wall of flame, which is
         * exactly what the owner reported.
         *
         * Creation order is kept inside a layer. */
        for (j = n; j > 0; j--) {
            if (vm->obj[out[j - 1]].layer >= o->layer)
                break;
            out[j] = out[j - 1];
        }
        out[j] = i;
        n++;
    }
    return n;
}
