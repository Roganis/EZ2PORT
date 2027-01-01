/* SPDX-License-Identifier: GPL-3.0-or-later
 * Part of EZ2PORT. See ../../LICENSE. */
#pragma once
/* The reader's drawing, made for a wire that carries half a screen in a 60th of
 * a second. The interface lists everything it shows, every time; the list is
 * held against the last one, and only the 8x8 tiles under what differs are drawn
 * and sent. A picture that needs more than the wire can carry gets the rest in
 * the next one: the rate never drops.
 *
 * Nothing here knows the ESP32: art/sim runs it on a PC. */
#include <cstddef>
#include <cstdint>

#define GW 240
#define GH 320

struct Sprite { uint16_t w, h; uint32_t px, al; };                    /* al 0: opaque */
struct Glyph  { int8_t x, y; uint8_t w, h; uint16_t adv; uint32_t off; };  /* adv in 1/16 */
struct Font   { const Glyph *g; uint8_t cap, size; };

constexpr uint16_t rgb(uint32_t c) { return (c >> 8 & 0xF800) | (c >> 5 & 0x7E0) | (c >> 3 & 0x1F); }
uint16_t gfx_mix(uint16_t from, uint16_t to, int a32);

struct Rect { int16_t x, y, w, h; };

enum Align { LEFT, CENTRE, RIGHT };
#define NO_SHINE (-9999)

void gfx_init(const uint8_t *assets);        /* assets.bin */

/* ---- one picture's list ---- */
void gfx_begin(void);
void gfx_id(int id);                         /* what comes next counts on from here: the
                                              * same thing must have the same number in
                                              * every picture, whatever comes and goes */
Rect gfx_clip(Rect r);                       /* narrows; answers the old one, for gfx_unclip */
void gfx_unclip(Rect old);
void gfx_alpha(int a32);                     /* over all that follows; 32 = as it is */

void gfx_sprite(const Sprite &s, int x, int y, int a32 = 32);
void gfx_wide(const Sprite &s, int x, int y, int w, int a32 = 32, int shine = NO_SHINE);  /* ends kept, middle column repeated */
void gfx_text(const Font &f, const char *s, int x, int w, int mid, Align al, uint16_t c, int a32 = 32, int shine = NO_SHINE);
int  gfx_text_width(const Font &f, const char *s);
void gfx_rect(int x, int y, int w, int h, uint16_t c, int a32 = 32);
void gfx_panel(int x, int y, int w, int h);
void gfx_qr(const uint64_t *rows, int serial, int x, int y, int side, int scale);      /* black modules; another picture has another `serial` */
void gfx_band(int x, int y, int w, int h);
void gfx_ring(int x, int y, int r, int thick, uint16_t c, int a32);
void gfx_record(int x, int y, int turn);     /* the player's record, 92 across, on its plate; turn 0..255 */

/* ---- to the panel ---- */
struct GfxStats { int px, rects, late; };    /* late: tiles left for the next picture */

/* Ends the list. `send` gets every changed piece, top to bottom, composed in the
 * buffer `buf` gives for it, the high byte first. `buf` answers
 * null when the picture's time is up: the rest goes with the next one. */
#define GFX_BLOCK (GW * 16)
GfxStats gfx_end(uint16_t *(*buf)(int pixels), void (*send)(int x, int y, int w, int h, const uint16_t *px));
int      gfx_left(void);                     /* pixels still to send in this picture, at most */
void     gfx_all(void);                      /* everything is to be sent again */
void     gfx_compose(Rect r, uint16_t *out); /* the current list, low byte first */
