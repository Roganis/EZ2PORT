# SPDX-License-Identifier: GPL-3.0-or-later
"""
Wedge-style NFC card reader for the side towers of an arcade cabinet.
  - QDtech / LCDwiki 2.8" ESP32-S3 display (ES3C28P touch / ES3N28P), 50 x 86 mm PCB
  - PN532 NFC V3 module (42.7 x 40.4 mm)
  - 2030-type speaker (default 30 x 20 x 5 mm) behind a grille in the front face

Two printed parts:
  body  : base + walls, open on the slanted side. Prints base-down, no supports.
  panel : the slanted top with screen window + NFC tap zone. Prints face-down.

World coordinates: X = left/right (0 = centre), Y = front -> back (0 = front face),
Z = up (0 = underside of the base).
Panel coordinates (used for everything on the slanted panel):
  x = across (+x is the viewer's LEFT), v = up the slope (0 = front edge),
  w = depth into the box (0 = outer surface of the panel).

The screen board is mounted rotated 180 deg so its USB-C points up the slope and the
plug exits through the back wall -> set the display & touch rotation to 180 deg in code.

Run:  python3 nfc_reader_wedge.py     (needs: pip install cadquery)
"""
import math
import cadquery as cq

# ---------------- main parameters (mm, degrees) ----------------
ANGLE     = 30.0    # slope of the panel from horizontal
FRONT_H   = 30.0    # height of the vertical front face
WALL      = 2.0
BASE      = 3.0     # base plate thickness
PANEL_T   = 1.6     # slanted panel thickness (thin over the NFC antenna)
R_OUT     = 4.0     # corner radius of the footprint

# ESP32-S3 2.8" board (ES3C28P drawing + STEP model)
B_W, B_H     = 50.0, 86.0
B_HOLES      = [(4, 4), (4, 82), (46, 4), (46, 82)]   # board coords, seen from the front
B_FRONT_STACK = 4.3     # glass front -> PCB front
B_PCB_T      = 1.6
GLASS_GAP    = 0.2
SIDE_GAP     = 6.5      # room for the 1.25 mm JST plugs on the board edges
VA_X0, VA_X1 = 3.2, 46.8
VA_Y0, VA_Y1 = 16.81, 74.86
WIN_MARGIN   = 0.4
WIN_CHAMFER  = 1.0
MIC_XY       = (40.1, 81.9)
USB_Z_BELOW_PCB_FRONT = 2.675
USB_DEEPEST  = 4.85     # USB shell depth below PCB front
USB_PROTRUDE = 0.37
USB_SLOT_W, USB_SLOT_H = 12.6, 7.2

# PN532 V3
N_W, N_H     = 42.7, 40.4   # across, along the slope
N_CLR        = 0.5
N_STANDOFF   = 2.5
N_PCB_T      = 1.6
N_FRONT      = 6.0          # panel front edge -> PN532 pocket
N_GAP        = 6.0          # PN532 pocket -> screen board

# Speaker in the front face
SPK_L, SPK_H, SPK_T = 30.0, 20.0, 5.0
SPK_CLR = 0.6

# Screws
M3_PILOT, M3_CLEAR, M3_CSK_D = 2.5, 3.4, 6.4
BOSS_D   = 6.0
PANEL_BOSS_T = 2.0          # extra thickness under the panel at the screw points
BASE_SCREW_D, BASE_CSK_D = 4.5, 9.0   # base -> cabinet (4 mm wood screws)

# ---------------- derived ----------------
A = math.radians(ANGLE)
c, s = math.cos(A), math.sin(A)
IN_W = B_W + 2 * SIDE_GAP
OUT_W = IN_W + 2 * WALL
n_pw, n_ph = N_W + N_CLR, N_H + N_CLR
v_n0 = N_FRONT
v_bot = v_n0 + n_ph + N_GAP          # lower edge of the screen PCB (its MIC edge)
v_top = v_bot + B_H                  # upper edge of the screen PCB (its USB edge)

w_glass = PANEL_T + GLASS_GAP
w_pcb_front = w_glass + B_FRONT_STACK
w_pcb_back = w_pcb_front + B_PCB_T
w_usb = w_pcb_front + USB_Z_BELOW_PCB_FRONT
w_usb_deep = w_pcb_front + USB_DEEPEST
n_pcb_front = PANEL_T + N_STANDOFF
n_pcb_back = n_pcb_front + N_PCB_T

# depth so that the deepest point of the USB shell clears the back wall by 0.3 mm
DEPTH = round((v_top + USB_PROTRUDE) * c + w_usb_deep * s + WALL + 0.3, 2)
L_PANEL = DEPTH / c
H_BACK = FRONT_H + DEPTH * math.tan(A)

# panel frame -> world (proper rotation)
M = cq.Matrix([[-1, 0, 0, 0],
               [0, c, s, 0],
               [0, s, -c, FRONT_H]])


def _xf(shp):
    # same mapping as M: 180 deg about Y, then ANGLE about X, then lift to the front edge
    return (shp.rotate(cq.Vector(0, 0, 0), cq.Vector(0, 1, 0), 180)
               .rotate(cq.Vector(0, 0, 0), cq.Vector(1, 0, 0), ANGLE)
               .translate(cq.Vector(0, 0, FRONT_H)))


def _xf_inv(shp):
    return (shp.translate(cq.Vector(0, 0, -FRONT_H))
               .rotate(cq.Vector(0, 0, 0), cq.Vector(1, 0, 0), -ANGLE)
               .rotate(cq.Vector(0, 0, 0), cq.Vector(0, 1, 0), 180))


def to_world(wp):
    shp = wp.val() if isinstance(wp, cq.Workplane) else wp
    return cq.Workplane("XY").add(_xf(shp))


def b2e(x, y):
    """screen-board coords (seen from the front, USB edge = y 0) -> panel (x, v).
    The board is rotated 180 deg on the panel."""
    return (x - B_W / 2, v_top - y)


def rrect(w, h, r, z0, z1, cx=0.0, cy=0.0):
    sh = cq.Workplane("XY").workplane(offset=z0).center(cx, cy).rect(w, h).extrude(z1 - z0)
    return sh.edges("|Z").fillet(r) if r > 0 else sh


def cyl(d, z0, z1, x, y):
    return cq.Workplane("XY").workplane(offset=z0).center(x, y).circle(d / 2).extrude(z1 - z0)


def arc_band(cx, cy, r, width, a0, a1, z0, z1, n=24):
    pts = []
    for i in range(n + 1):
        a = math.radians(a0 + (a1 - a0) * i / n)
        pts.append((cx + (r + width / 2) * math.cos(a), cy + (r + width / 2) * math.sin(a)))
    for i in range(n, -1, -1):
        a = math.radians(a0 + (a1 - a0) * i / n)
        pts.append((cx + (r - width / 2) * math.cos(a), cy + (r - width / 2) * math.sin(a)))
    return cq.Workplane("XY").workplane(offset=z0).polyline(pts).close().extrude(z1 - z0)


def footprint(z0=-50, z1=400):
    return rrect(OUT_W, DEPTH, R_OUT, z0, z1, 0, DEPTH / 2)


def side_profile(pts):
    """polygon in the (Y, Z) plane extruded across the full width"""
    return (cq.Workplane("YZ").workplane(offset=-OUT_W / 2 - 1)
            .polyline(pts).close().extrude(OUT_W + 2))


# panel screw points (panel coords): front pair and back pair, clear of the walls
def _screw_points():
    x = IN_W / 2 - BOSS_D / 2 - 0.3
    v_front = (WALL - PANEL_T * s) / c + BOSS_D / 2 + 0.4
    w_low = PANEL_T + PANEL_BOSS_T
    v_back = (DEPTH - WALL - w_low * s) / c - BOSS_D / 2 - 0.4
    return [(sx * x, v) for sx in (-1, 1) for v in (v_front, v_back)]


SCREWS = _screw_points()


# ======================= BODY =======================
def body_outer():
    top_off = PANEL_T / c
    wedge = side_profile([(0, 0), (DEPTH, 0), (DEPTH, H_BACK - top_off), (0, FRONT_H - top_off)])
    return wedge.intersect(footprint())


def body():
    outer = body_outer()
    cavity = rrect(IN_W, DEPTH - 2 * WALL, max(R_OUT - WALL, 0.5), BASE, 400, 0, DEPTH / 2)
    b = outer.cut(cavity)

    # screw columns, perpendicular to the panel, running down to the base / walls
    w_top = PANEL_T + PANEL_BOSS_T
    cols = None
    for (x, v) in SCREWS:
        cl = cyl(BOSS_D, w_top, 300, x, v)
        cols = cl if cols is None else cols.union(cl)
    b = b.union(to_world(cols).intersect(outer))
    for (x, v) in SCREWS:
        b = b.cut(to_world(cyl(M3_PILOT, w_top - 0.5, w_top + 12, x, v)))

    # USB-C plug passage through the back wall (along the slope, on the plug axis)
    v0 = v_top + USB_PROTRUDE
    slot = (cq.Workplane("XZ", origin=(0, v0, 0))      # XZ normal = -v; local y = w
            .center(0, w_usb).slot2D(USB_SLOT_W, USB_SLOT_H).extrude(-(L_PANEL + 40 - v0)))
    b = b.cut(to_world(slot))

    # speaker: two L-shaped rails on the inside of the front face + grille
    sl = SPK_L + SPK_CLR
    st = SPK_T + SPK_CLR
    for sx in (-1, 1):
        rail = (cq.Workplane("XY").workplane(offset=BASE - 0.01)
                .center(sx * (sl / 2 + 0.8), WALL + (st + 1.2) / 2 - 0.01)
                .rect(1.6, st + 1.2).extrude(SPK_H + 1.0))
        lip = (cq.Workplane("XY").workplane(offset=BASE - 0.01)
               .center(sx * (sl / 2 - 1.0 + 0.8), WALL + st + 0.6)
               .rect(3.6, 1.2).extrude(SPK_H + 1.0))
        b = b.union(rail).union(lip)
    pitch = 2.7
    zc = BASE + SPK_H / 2
    for i in range(-6, 7):
        for j in range(-4, 5):
            x = i * pitch + (pitch / 2 if j % 2 else 0)
            z = zc + j * pitch * 0.866
            if abs(x) < SPK_L / 2 - 3 and abs(z - zc) < SPK_H / 2 - 2.5:
                hole = (cq.Workplane("XZ", origin=(0, WALL + 1, 0)).center(x, z)
                        .circle(0.9).extrude(WALL + 3))   # from inside, out through the front face
                b = b.cut(hole)

    # countersunk holes in the base for screwing onto the cabinet
    for x in (-18, 18):
        for y in (32.0, DEPTH - 22.0):
            b = b.cut(cyl(BASE_SCREW_D, -1, BASE + 1, x, y))
            csk = (cq.Workplane("XY").workplane(offset=BASE - (BASE_CSK_D - BASE_SCREW_D) / 2)
                   .center(x, y).circle(BASE_SCREW_D / 2)
                   .workplane(offset=(BASE_CSK_D - BASE_SCREW_D) / 2 + 0.01)
                   .circle(BASE_CSK_D / 2).loft())
            b = b.cut(csk)
    return b


# ======================= PANEL =======================
def panel_local():
    p = rrect(OUT_W + 10, L_PANEL + 20, 0, 0, PANEL_T, 0, L_PANEL / 2)

    # screen window + chamfer
    wx0, wv1 = b2e(VA_X0 - WIN_MARGIN, VA_Y0 - WIN_MARGIN)
    wx1, wv0 = b2e(VA_X1 + WIN_MARGIN, VA_Y1 + WIN_MARGIN)
    ww, wh = wx1 - wx0, wv1 - wv0
    wcx, wcv = (wx0 + wx1) / 2, (wv0 + wv1) / 2
    p = p.cut(rrect(ww, wh, 0.8, -1, PANEL_T + 1, wcx, wcv))
    cham = (cq.Workplane("XY").workplane(offset=-0.01).center(wcx, wcv)
            .rect(ww + 2 * WIN_CHAMFER, wh + 2 * WIN_CHAMFER)
            .workplane(offset=WIN_CHAMFER + 0.01).rect(ww, wh).loft())
    p = p.cut(cham)

    # mic port
    mx, mv = b2e(*MIC_XY)
    p = p.cut(cyl(1.4, -1, PANEL_T + 1, mx, mv))

    # screen standoffs (M3 self-tapping from behind the PCB)
    for hx, hy in B_HOLES:
        x, v = b2e(hx, hy)
        p = p.union(cyl(5.4, PANEL_T - 0.01, w_pcb_front, x, v))
        p = p.cut(cyl(M3_PILOT, 1.0, w_pcb_front + 0.1, x, v))

    # panel screw bosses + countersunk holes
    for (x, v) in SCREWS:
        p = p.union(cyl(BOSS_D, PANEL_T - 0.01, PANEL_T + PANEL_BOSS_T, x, v))
        p = p.cut(cyl(M3_CLEAR, -1, PANEL_T + PANEL_BOSS_T + 1, x, v))
        csk = (cq.Workplane("XY").workplane(offset=-0.01).center(x, v).circle(M3_CSK_D / 2)
               .workplane(offset=(M3_CSK_D - M3_CLEAR) / 2 + 0.01).circle(M3_CLEAR / 2).loft())
        p = p.cut(csk)

    # PN532 pocket: corner brackets, support ledges, small snap hooks
    px0, px1 = -n_pw / 2, n_pw / 2
    pv0, pv1 = v_n0, v_n0 + n_ph
    fence_top = n_pcb_back + 1.6
    leg, t = 7.0, 1.2
    for sx, cx in ((-1, px0), (1, px1)):
        for sv, cv in ((-1, pv0), (1, pv1)):
            p = p.union(rrect(t, leg, 0, PANEL_T - 0.01, fence_top, cx + sx * t / 2, cv - sv * (leg / 2 - t)))
            p = p.union(rrect(leg, t, 0, PANEL_T - 0.01, fence_top, cx - sx * (leg / 2 - t), cv + sv * t / 2))
            p = p.union(rrect(3.5, 3.5, 0, PANEL_T - 0.01, n_pcb_front, cx - sx * 1.75, cv - sv * 1.75))
            # hook on the side leg: 0.4 mm over the PCB back, with a lead-in slope
            hv = cv - sv * (leg / 2 - t)
            w0 = n_pcb_back + 0.05
            hook = (cq.Workplane("XZ", origin=(0, hv - 2.0, 0))
                    .polyline([(cx - 0.01 * sx, w0), (cx - sx * 0.4, w0), (cx - sx * 0.4, w0 + 0.3),
                               (cx - 0.01 * sx, w0 + 1.3)]).close().extrude(-4.0))
            p = p.union(hook)

    # engraved contactless symbol + tap-zone outline
    icx, icv = 0.0, v_n0 + n_ph / 2
    eng = None
    for r in (4.0, 8.0, 12.0, 16.0):
        band = arc_band(icx + 8, icv, r, 1.4, 140, 220, -1, 0.4)
        eng = band if eng is None else eng.union(band)
    eng = eng.union(cyl(2.0, -1, 0.4, icx + 8, icv))
    outer = rrect(n_pw + 2, n_ph + 2, 5, -1, 0.4, 0, icv)
    inner = rrect(n_pw - 0.4, n_ph - 0.4, 4, -2, 1, 0, icv)
    eng = eng.union(outer.cut(inner))
    return p.cut(eng)


def panel():
    p = to_world(panel_local()).intersect(footprint())
    # locating lip that drops inside the walls
    clr = 0.25
    ring = rrect(IN_W - 2 * clr, DEPTH - 2 * WALL - 2 * clr, max(R_OUT - WALL - clr, 0.5),
                 -50, 400, 0, DEPTH / 2)
    ring = ring.cut(rrect(IN_W - 2 * clr - 2.4, DEPTH - 2 * WALL - 2 * clr - 2.4, 0.5,
                          -60, 410, 0, DEPTH / 2))
    band = to_world(rrect(OUT_W + 10, L_PANEL + 20, 0, PANEL_T - 0.01, PANEL_T + 1.5, 0, L_PANEL / 2))
    ring = ring.intersect(band)
    for (x, v) in SCREWS:
        ring = ring.cut(to_world(cyl(BOSS_D + 3, 0, 10, x, v)))
    return p.union(ring)


def panel_for_print(p_world):
    """inverse transform: panel back to its own frame, outer face on the bed (z = w)"""
    return cq.Workplane("XY").add(_xf_inv(p_world.val()))


if __name__ == "__main__":
    import os
    out = "out"
    os.makedirs(out, exist_ok=True)
    bd = body()
    pn = panel()
    print(f"Outer size: {OUT_W:.1f} W x {DEPTH:.1f} D x {H_BACK:.1f} H mm, "
          f"slope {ANGLE} deg, panel length {L_PANEL:.1f}")
    cq.exporters.export(bd, f"{out}/wedge_body.step")
    cq.exporters.export(pn, f"{out}/wedge_panel.step")
    cq.exporters.export(bd, f"{out}/wedge_body.stl", tolerance=0.02, angularTolerance=0.1)
    cq.exporters.export(panel_for_print(pn), f"{out}/wedge_panel.stl", tolerance=0.02, angularTolerance=0.1)
