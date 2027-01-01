"""The app's pictures, made from nothing: a city at night from above, a turntable, and a
crystal for each colour of the rank.

SPDX-License-Identifier: GPL-3.0-or-later. Part of EZ2PORT. See ../../../LICENSE.

    blender -b -P build.py -- OUT city|deck|arm|gems [SAMPLES]      then pack.py OUT

They follow the look of the song select and are not taken from it: no picture of the
game's is opened here. One unit is a storey or so."""
import bpy, math, os, random, sys
from mathutils import Vector

out, what = sys.argv[sys.argv.index("--") + 1:][:2]
TIERS = ["f2fbff", "ff8f2a", "ffd21a", "52e06a", "4d9bff", "c07bff", "ff5a6a", "d08a52", "c9d6e2", "ffc53a", "40c4ff"]
lin = lambda h: tuple((int(h[i:i + 2], 16) / 255) ** 2.2 for i in (0, 2, 4)) + (1,)

bpy.ops.wm.read_factory_settings(use_empty=True)
sc = bpy.context.scene
sc.render.engine = "CYCLES"
sc.cycles.samples = 48
sc.cycles.use_denoising = True
sc.render.image_settings.file_format = "PNG"
sc.render.image_settings.color_mode = "RGBA"
sc.view_settings.view_transform = "Standard"
world = sc.world = bpy.data.worlds.new("w")
world.use_nodes = True
wn = world.node_tree.nodes
wbg = next(n for n in wn if n.type == "BACKGROUND")


def mat(name, base, metal=0.0, rough=0.5, glow=None, power=0.0):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    p = next(n for n in m.node_tree.nodes if n.type == "BSDF_PRINCIPLED")
    p.inputs["Base Color"].default_value = base
    p.inputs["Metallic"].default_value = metal
    p.inputs["Roughness"].default_value = rough
    if glow:
        p.inputs["Emission Color"].default_value = glow
        p.inputs["Emission Strength"].default_value = power
    return m


def camera(at, to, lens=None, ortho=None, size=(720, 1280)):
    c = bpy.data.cameras.new("c")
    o = bpy.data.objects.new("c", c)
    sc.collection.objects.link(o)
    o.location = at
    o.rotation_euler = (Vector(to) - Vector(at)).to_track_quat("-Z", "Y").to_euler()
    if ortho:
        c.type, c.ortho_scale = "ORTHO", ortho
    else:
        c.lens = lens
    sc.camera = o
    sc.render.resolution_x, sc.render.resolution_y = size


def area(at, to, size, power, colour=(1, 1, 1)):
    l = bpy.data.lights.new("l", "AREA")
    l.size, l.energy, l.color = size, power, colour
    o = bpy.data.objects.new("l", l)
    sc.collection.objects.link(o)
    o.location = at
    o.rotation_euler = (Vector(to) - Vector(at)).to_track_quat("-Z", "Y").to_euler()


def ring(r0, r1, z0, z1, m, seg=192, bevel=0.0):
    """A band of a lathe: inside r0, outside r1."""
    prof = [(r0, z0), (r0, z1 - bevel), (r0 + bevel, z1), (r1 - bevel, z1), (r1, z1 - bevel), (r1, z0)]
    v, f = [], []
    for i in range(seg):
        a = 2 * math.pi * i / seg
        v += [(r * math.cos(a), r * math.sin(a), z) for r, z in prof]
    k = len(prof)
    for i in range(seg):
        for j in range(k - 1):
            p, q = i * k, (i + 1) % seg * k
            f.append((p + j, q + j, q + j + 1, p + j + 1))
    me = bpy.data.meshes.new("ring")
    me.from_pydata(v, [], f)
    o = bpy.data.objects.new("ring", me)
    sc.collection.objects.link(o)
    me.materials.append(m)
    for p in me.polygons:
        p.use_smooth = bevel == 0
    return o


def box(at, size, m, rot=0.0, bevel=0.0):
    bpy.ops.mesh.primitive_cube_add(size=1, location=at, rotation=(0, 0, rot))
    o = bpy.context.object
    o.scale = size
    bpy.ops.object.transform_apply(location=False, rotation=False)
    o.data.materials.append(m)
    if bevel:
        b = o.modifiers.new("b", "BEVEL")
        b.width, b.segments = bevel, 4
    return o


def render(name):
    sc.render.filepath = os.path.join(out, name)
    bpy.ops.render.render(write_still=True)


def windows():
    """Lit panes on a wall: a grid, most of them dark, the lit ones blue to white."""
    m = bpy.data.materials.new("windows")
    m.use_nodes = True
    t = m.node_tree
    n, link = t.nodes, t.links.new
    p = next(x for x in n if x.type == "BSDF_PRINCIPLED")
    p.inputs["Base Color"].default_value = (.004, .012, .03, 1)
    p.inputs["Roughness"].default_value = .35
    geo = n.new("ShaderNodeNewGeometry")
    up = n.new("ShaderNodeSeparateXYZ"); link(geo.outputs["Normal"], up.inputs[0])
    pos = n.new("ShaderNodeSeparateXYZ"); link(geo.outputs["Position"], pos.inputs[0])

    def math_(op, a, b=None, c=None):
        x = n.new("ShaderNodeMath"); x.operation = op
        for i, v in enumerate((a, b, c)):
            if v is None: continue
            if isinstance(v, (int, float)): x.inputs[i].default_value = v
            else: link(v, x.inputs[i])
        return x.outputs[0]
    along = math_("ADD", math_("MULTIPLY", pos.outputs[0], math_("ABSOLUTE", up.outputs[1])),
                  math_("MULTIPLY", pos.outputs[1], math_("ABSOLUTE", up.outputs[0])))
    roof = math_("GREATER_THAN", up.outputs[2], .5)
    u = math_("MULTIPLY", along, 2.6)
    v = math_("MULTIPLY", pos.outputs[2], 1.7)
    cell = n.new("ShaderNodeCombineXYZ")
    link(math_("FLOOR", u), cell.inputs[0]); link(math_("FLOOR", v), cell.inputs[1])
    rnd = n.new("ShaderNodeObjectInfo"); link(rnd.outputs["Random"], cell.inputs[2])
    noise = n.new("ShaderNodeTexWhiteNoise"); link(cell.outputs[0], noise.inputs[0])
    fu, fv = math_("FRACT", u), math_("FRACT", v)
    pane = math_("MULTIPLY", math_("MULTIPLY", math_("GREATER_THAN", fu, .18), math_("LESS_THAN", fu, .82)),
                 math_("MULTIPLY", math_("GREATER_THAN", fv, .2), math_("LESS_THAN", fv, .8)))
    lit = math_("GREATER_THAN", noise.outputs["Value"], math_("ADD", .34, math_("MULTIPLY", rnd.outputs["Random"], .5)))
    ramp = n.new("ShaderNodeValToRGB"); link(noise.outputs["Value"], ramp.inputs[0])
    e = ramp.color_ramp.elements
    e[0].position, e[0].color = .35, lin("0a4f9a")
    e[1].position, e[1].color = 1, lin("d8f4ff")
    e.new(.78).color = lin("27a7f5")
    on = math_("MULTIPLY", math_("MULTIPLY", pane, lit), math_("SUBTRACT", 1, roof))
    link(ramp.outputs[0], p.inputs["Emission Color"])
    link(math_("MULTIPLY", on, math_("ADD", .6, math_("MULTIPLY", noise.outputs["Value"], 3.4))), p.inputs["Emission Strength"])
    return m


def city():
    rng = random.Random(11)
    wbg.inputs[0].default_value = lin("0a2a55")
    wbg.inputs[1].default_value = .22
    w = windows()
    road = mat("road", (.002, .006, .016, 1), 0, .3)
    box((0, 0, -.5), (400, 400, 1), road)
    roof = mat("roof", (.006, .02, .05, 1), .2, .5)
    beam = mat("beam", (0, 0, 0, 1), 0, 1, lin("48cdff"), 5)
    tail = mat("tail", (0, 0, 0, 1), 0, 1, lin("bfeaff"), 9)
    x = -60
    while x < 60:
        sx = rng.choice((5, 6, 7, 9))
        y = -60
        while y < 75:
            sy = rng.choice((5, 7, 8, 11))
            h = rng.choice((3, 4, 6, 8, 10, 12, 16, 22)) * rng.uniform(.8, 1.2)
            if rng.random() < .9:
                box((x + sx / 2, y + sy / 2, h / 2), (sx, sy, h), w)
                if rng.random() < .7:
                    box((x + sx * rng.uniform(.35, .65), y + sy * rng.uniform(.35, .65), h + .4),
                        (sx * .35, sy * .3, .8), roof)
                if rng.random() < .16:
                    for a, b, c, d in ((0, -.5, 1, .02), (0, .5, 1, .02), (-.5, 0, .02, 1), (.5, 0, .02, 1)):
                        box((x + sx / 2 + a * sx, y + sy / 2 + b * sy, h + .05), (max(sx * c, .1), max(sy * d, .1), .1), beam)
            y += sy + 1.3
        for k in range(14):                     # the traffic of the street beside them
            box((x + sx + rng.choice((.9, 1.5)), rng.uniform(-60, 75), .15), (.12, rng.uniform(.4, 2.5), .05), tail)
        x += sx + 2.4
    camera((6, -34, 62), (0, 4, 0), lens=30)
    sc.camera.rotation_euler.z += math.radians(14)
    sc.cycles.samples = 40
    render("city.png")


def deck(arm):
    """Straight from above: the song's disc is laid on it by the page, in a circle of .39
    of the picture's width, and the arm is another picture over that."""
    sc.render.film_transparent = True
    wbg.inputs[0].default_value = lin("2a5f8f")
    wbg.inputs[1].default_value = .35
    camera((0, 0, 20), (0, 0, 0), ortho=10, size=(720, 720))
    area((-5, 6, 7), (0, 0, 0), 4, 650, (.75, .9, 1))
    area((6, -3, 5), (0, 0, 0), 2, 260, (.3, .7, 1))
    dark = mat("dark", lin("1a2836"), .9, .32)
    steel = mat("steel", lin("9fb6c8"), 1, .24)
    glow = mat("glow", (0, 0, 0, 1), 0, 1, lin("2fc4ff"), 7)
    if not arm:
        ring(3.95, 4.5, 0, .5, dark, bevel=.12)
        ring(3.9, 3.95, .1, .42, glow)
        ring(4.54, 4.58, 0, .2, glow)
        bpy.ops.mesh.primitive_cylinder_add(vertices=128, radius=3.92, depth=.1)
        bpy.context.object.data.materials.append(mat("mat", lin("0b1118"), 0, .6))
        for i in range(90):                     # the strobe's dots
            a = 2 * math.pi * i / 90
            bpy.ops.mesh.primitive_uv_sphere_add(segments=12, ring_count=8, radius=.055,
                                                 location=(4.22 * math.cos(a), 4.22 * math.sin(a), .5))
            bpy.context.object.data.materials.append(steel)
    else:
        px, py = 4.1, 3.9
        ring(0, .62, .5, 1.1, dark, bevel=.1).location = (px, py, 0)
        ring(.3, .44, 1.1, 1.5, steel, bevel=.06).location = (px, py, 0)
        ring(.64, .68, .5, .6, glow).location = (px, py, 0)
        a = Vector((px, py, 1.7))
        b = Vector((2.55, .9, 1.5))
        d = b - a
        cu = bpy.data.curves.new("arm", "CURVE")
        cu.dimensions, cu.bevel_depth, cu.bevel_resolution = "3D", .085, 6
        s = cu.splines.new("BEZIER")
        s.bezier_points.add(2)
        side = Vector((-d.y, d.x, 0)).normalized()
        for q, at in zip(s.bezier_points, (a - d * .16, a + d * .55 + side * .22, b)):
            q.co, q.handle_left_type, q.handle_right_type = at, "AUTO", "AUTO"
        cu.materials.append(steel)
        sc.collection.objects.link(bpy.data.objects.new("arm", cu))
        ang = math.atan2(d.y, d.x)
        box(a - d * .2, (.62, .44, .44), dark, ang, .08)
        box(b + d.normalized() * .22, (.72, .3, .26), dark, ang - .28, .06)
        box(b + d.normalized() * .5 + Vector((.02, .04, .15)), (.1, .2, .04), glow, ang - .28)
    sc.cycles.samples = 64
    render("arm.png" if arm else "deck.png")


def gems():
    """A cut stone, twelve sided: one twelfth of a turn in FRAMES pictures, which is all of it."""
    FRAMES, N = 20, 12
    sc.render.film_transparent = True
    camera((0, -10, 2.4), (0, 0, .1), ortho=2.5, size=(160, 160))
    # A room of bright strips, for the facets to have something to show.
    link = world.node_tree.links.new
    co, wave = wn.new("ShaderNodeTexCoord"), wn.new("ShaderNodeTexWave")
    wave.inputs["Scale"].default_value, wave.inputs["Distortion"].default_value = 1.1, 2.5
    wave.bands_direction = "DIAGONAL"
    ramp = wn.new("ShaderNodeValToRGB")
    ramp.color_ramp.elements[0].position, ramp.color_ramp.elements[0].color = .55, (.015, .03, .06, 1)
    ramp.color_ramp.elements[1].position, ramp.color_ramp.elements[1].color = .8, (.85, .95, 1, 1)
    link(co.outputs["Generated"], wave.inputs[0]); link(wave.outputs["Color"], ramp.inputs[0])
    link(ramp.outputs[0], wbg.inputs[0])
    wbg.inputs[1].default_value = 1.3
    for at, size, p in (((-3, -5, 5), 1.2, 300), ((4, -4, 2), .5, 150), ((0, -3, -5), 1.5, 60)):
        area(at, (0, 0, 0), size, p)
    half = math.pi / N
    prof = [(.52, .62, 0), (.9, .3, half), (1.08, .02, 0), (1.08, -.07, 0), (.62, -.62, half), (.0, -1.12, 0)]
    v, f = [(0, 0, .62)], []
    for r, z, tw in prof[:-1]:
        v += [(r * math.cos(2 * math.pi * i / N + tw), r * math.sin(2 * math.pi * i / N + tw), z) for i in range(N)]
    v.append((0, 0, prof[-1][1]))
    at = lambda k, i: 1 + k * N + i % N
    for i in range(N):
        f += [(0, at(0, i), at(0, i + 1)),
              (at(0, i), at(1, i), at(0, i + 1)), (at(0, i + 1), at(1, i), at(1, i + 1)),
              (at(1, i), at(2, i), at(2, i + 1)), (at(1, i), at(2, i + 1), at(1, i + 1)),
              (at(2, i), at(3, i), at(3, i + 1), at(2, i + 1)),
              (at(3, i), at(4, i), at(3, i + 1)), (at(3, i + 1), at(4, i), at(4, i + 1)),
              (at(4, i), len(v) - 1, at(4, i + 1))]
    me = bpy.data.meshes.new("gem")
    me.from_pydata(v, [], f)
    gem = bpy.data.objects.new("gem", me)
    sc.collection.objects.link(gem)
    gem.rotation_euler.x = math.radians(4)
    sc.cycles.samples = 24
    for t, h in enumerate(TIERS):
        metal = 7 <= t <= 9
        m = mat("gem%d" % t, lin(h), 1.0 if metal else .92, .16 if metal else .05, lin(h), .03 if metal else .09)
        if t == 10:                             # all the colours, by where a facet looks
            n, link = m.node_tree.nodes, m.node_tree.links.new
            p = next(x for x in n if x.type == "BSDF_PRINCIPLED")
            geo, sep, ramp = n.new("ShaderNodeNewGeometry"), n.new("ShaderNodeSeparateXYZ"), n.new("ShaderNodeValToRGB")
            mix = n.new("ShaderNodeMath"); mix.operation = "MULTIPLY_ADD"
            mix.inputs[1].default_value, mix.inputs[2].default_value = .5, .5
            link(geo.outputs["Normal"], sep.inputs[0]); link(sep.outputs[0], mix.inputs[0]); link(mix.outputs[0], ramp.inputs[0])
            e = ramp.color_ramp.elements
            e[0].color, e[1].color = lin("ff5a6a"), lin("c98cff")
            for k, c in ((.2, "ffa030"), (.4, "ffe640"), (.6, "5dffa8"), (.8, "40c4ff")):
                e.new(k).color = lin(c)
            link(ramp.outputs[0], p.inputs["Base Color"]); link(ramp.outputs[0], p.inputs["Emission Color"])
        me.materials.clear()
        me.materials.append(m)
        for i in range(FRAMES):
            gem.rotation_euler.z = 2 * math.pi / N * i / FRAMES
            render("gem%02d_%02d.png" % (t, i))


{"city": city, "deck": lambda: deck(0), "arm": lambda: deck(1), "gems": gems}[what]()
