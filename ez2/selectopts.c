/* The song select's option layer. See selectopts.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "selectopts.h"

#include "noteorder.h"

static int auto_on_fx4(ez2_mode mode)
{
    /* docs/PORT-DELTAS.md, song-select behaviour 2 */
    if (mode == EZ2_MODE_7STREET || mode == EZ2_MODE_STREET ||
        mode == EZ2_MODE_CLUB || mode == EZ2_MODE_SPACE)
        return 1;
    /* and the four radio handlers' default arms: input5RadioMix,
     * inputRadioMix, input10RadioMix, input14RadioMix */
    return mode == EZ2_MODE_5RADIO || mode == EZ2_MODE_RADIO ||
           mode == EZ2_MODE_10RADIO || mode == EZ2_MODE_14RADIO;
}

ez2_optrow ez2_select_fx_row(ez2_mode mode, int page, int fx)
{
    if (mode == EZ2_MODE_SCRATCH) {
        /* inputScratchMix @0x43ad10: the default arm 0x43b45c..0x43b508
         * (7 -> g_37dcec8, 8 -> g_37dcecc, 9 -> g_1b2e7d0), case 1
         * 0x43b50d..0x43b596 (7 -> g_1b2ea18, 8 -> g_37dcee4,
         * 9 -> g_37dced0). */
        static const ez2_optrow k[2][3] = {
            { EZ2_OPTROW_FADER, EZ2_OPTROW_ORDER, EZ2_OPTROW_SWITCH },
            { EZ2_OPTROW_DIM,   EZ2_OPTROW_PANEL, EZ2_OPTROW_BGA    },
        };
        if (page < 1 || page > 2 || fx < 2 || fx > 4)
            return EZ2_OPTROW_NONE;
        return k[page - 1][fx - 2];
    }
    if (mode == EZ2_MODE_CATCH) {
        /* inputEZ2Catch @0x43a150: the default arm steps g_37dcecc (the
         * order ring, 3..6 -> 7 and 8.. -> 0), g_37dceb0 (catcher, 7) and
         * g_37dceac (note skin, 10); case 1 g_37dcec8 (fader, 4),
         * g_37dceb4 (turntable reverse, 2) and g_1b2ef60 (4D, 2). */
        static const ez2_optrow k[2][3] = {
            { EZ2_OPTROW_ORDER, EZ2_OPTROW_CATCHER, EZ2_OPTROW_CATCHSKIN },
            { EZ2_OPTROW_FADER, EZ2_OPTROW_TURN,    EZ2_OPTROW_CATCH4D   },
        };
        if (page < 1 || page > 2 || fx < 2 || fx > 4)
            return EZ2_OPTROW_NONE;
        return k[page - 1][fx - 2];
    }
    if (mode == EZ2_MODE_RUBY) {
        /* inputRubyMix @0x43b8d0 is flat - one page */
        if (page != 1)
            return EZ2_OPTROW_NONE;
        return fx == 2 ? EZ2_OPTROW_ORDER : fx == 3 ? EZ2_OPTROW_AUTO
             : fx == 4 ? EZ2_OPTROW_BGA : EZ2_OPTROW_NONE;
    }
    if (page == 1)
        return fx == 2 ? EZ2_OPTROW_ORDER : fx == 3 ? EZ2_OPTROW_SKIN
             : (fx == 4 && auto_on_fx4(mode)) ? EZ2_OPTROW_AUTO
             : EZ2_OPTROW_NONE;
    if (page == 2)
        return fx == 2 ? EZ2_OPTROW_FADER : fx == 3 ? EZ2_OPTROW_PANEL
             : fx == 4 ? EZ2_OPTROW_BGA : EZ2_OPTROW_NONE;
    return EZ2_OPTROW_NONE;
}

ez2_optrow ez2_select_cell_row(ez2_mode mode, int page, int cell)
{
    if (mode == EZ2_MODE_SCRATCH) {
        /* 0x43b69b on: page one sets cells 4/5/6 from f_bfed4[g_37dcec8],
         * f_bfee8[g_37dcecc], f_bff18[g_1b2e7d0]; page two from
         * f_bff20[g_1b2ea18], f_bfe5c[g_37dcee4], f_bff58[g_37dced0] - the
         * rows the keys step, in key order. */
        return ez2_select_fx_row(mode, page, cell - 2);
    }
    if (mode == EZ2_MODE_CATCH) {
        /* inputEZ2Catch's tail: page one sets cells 4/5/6 from
         * f_bfee8[g_37dcecc], f_bfe18[g_37dceb0], f_bfdf0[g_37dceac]; page
         * two from f_bfed4[g_37dcec8], f_bfe34[g_37dceb4],
         * f_bfe3c[g_1b2ef60] - again the rows the keys step. */
        return ez2_select_fx_row(mode, page, cell - 2);
    }
    /* The rest show the rows their keys step too: page one's last cell is
     * the auto assist where FX4 steps it (f_bff64 / f_bff34[g_37dcee8]) and
     * the fixed AUTO_DISABLE in 5KeyMix alone, and RubyMix's one page is
     * arrangement, auto assist, BGA. */
    return ez2_select_fx_row(mode, page, cell - 2);
}

int ez2_select_opt_next(ez2_mode mode, ez2_optrow row, int v)
{
    switch (row) {
    case EZ2_OPTROW_ORDER:
        return (int)ez2_order_option_next(mode, (ez2_order_option)v);
    case EZ2_OPTROW_SKIN:
        return (v + 1) % 12;              /* `>= 0xc -> 0` */
    case EZ2_OPTROW_FADER:
    case EZ2_OPTROW_AUTO:
        return (v + 1) % 4;
    case EZ2_OPTROW_PANEL:
        /* ScratchMix's is REVERSE only: `== 2 -> 0` at 0x43b549 (and
         * g_1b2e588 = 0 beside it). The keys pages' 0..3 is the port's. */
        return mode == EZ2_MODE_SCRATCH ? (v + 1) % 2 : (v + 1) % 4;
    case EZ2_OPTROW_BGA:
        return (v + 1) % 3;
    case EZ2_OPTROW_SWITCH:
        return (v + 1) % 2;               /* `>= 2 -> 0` at 0x43b4f4 */
    case EZ2_OPTROW_DIM:
        /* `== 2 -> 0` at 0x43b51f: 4D OFF / 4D ON. The ctor loads a third
         * texture (EFFECTOR_5D_on) that this key never reaches. */
        return (v + 1) % 2;
    case EZ2_OPTROW_CATCHER:
        return (v + 1) % 7;               /* `== 7 -> 0` */
    case EZ2_OPTROW_CATCHSKIN:
        return (v + 1) % 10;              /* `== 0xa -> 0` */
    case EZ2_OPTROW_TURN:
    case EZ2_OPTROW_CATCH4D:
        return (v + 1) % 2;               /* `== 2 -> 0` */
    default:
        return v;
    }
}

int ez2_auto_assist_key(ez2_mode mode, int assist, int key)
{
    int hands = mode == EZ2_MODE_SPACE || mode == EZ2_MODE_14RADIO;

    switch (key) {
    case 0x0f: case 0x10:                          /* g_1b2f050 */
        return assist == 1 || assist == 3;
    case 0x17: case 0x18:                          /* g_1b2ef80 */
        return assist == 3 || assist == (hands ? 2 : 1);
    case 0x11: case 0x19:                          /* g_1b2efbc */
        return (assist == 2 && !hands) ||
               (assist == 3 && mode != EZ2_MODE_SPACE);
    default:
        return 0;
    }
}

int ez2_select_fx3_repeats(ez2_mode mode, int skin)
{
    switch (mode) {
    case EZ2_MODE_5KEY:    case EZ2_MODE_STREET:  case EZ2_MODE_7STREET:
    case EZ2_MODE_CLUB:    case EZ2_MODE_SPACE:   case EZ2_MODE_RADIO:
    case EZ2_MODE_5RADIO:  case EZ2_MODE_10RADIO: case EZ2_MODE_14RADIO:
        return skin != 7;
    default:
        return 0;          /* Ruby, Scratch, Catch, CV2: no heldFor(8) */
    }
}

int ez2_cv2_opts_tick(int kind, int ambit, int *speed, int *note)
{
    int s0 = *speed, n0 = *note;

    if (ambit && *speed <= 1)                       /* 0x442672 */
        *speed = 2;
    if (kind == 8)                                  /* 0x442685 */
        *note = 0;
    if (kind == 7 && *speed != 0xa && *speed != 6 && /* 0x4426a7 */
        *speed != 2 && *speed != 0)
        *speed = 0;
    return *speed != s0 || *note != n0;
}
