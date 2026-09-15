-- As probe.lua, and also fingerprint the LOADED SCENE so it can be matched to
-- a file on the disc. The cell table is the fingerprint: a list of rectangles
-- that is effectively unique per scene, and the engine keeps a decoded copy at
-- `cell base + scene * 0x2000`.
local mem = manager.machine.devices[":maincpu"].spaces["program"]
local OPTABLE, LIST_HEAD, SCENE_ID = 0x800e560c, 0x801000cc, 0x802566dc
local CELL_BASE = 0x80118690
-- the per-scene ANIM TABLE pointer array; a run of records is far more
-- discriminating than a cell table, several of which are shared between scenes
local ANIM_PTR  = 0x80130720
local out = io.open(os.getenv("PROBE_OUT") or "/tmp/bm3probe2.txt", "w")
local checked, frame = false, 0
local dumped = {}

local function u32(a) return mem:read_u32(a) end
local function u16(a) return mem:read_u16(a) end
local function s16(a) local v = mem:read_u16(a); if v >= 0x8000 then v = v - 0x10000 end; return v end

-- RE-FINGERPRINT WHEN A SLOT'S CONTENT CHANGES. There are only four scene
-- slots and a song cycles new backgrounds through them several times over
-- (../../BM3-BGA.md 8.3), so fingerprinting a slot once names only the first
-- scene that ever sat in it - which is how a screenshot ended up compared
-- against the wrong file.
local function fingerprint(scene, frame)
    local b0 = CELL_BASE + scene * 0x2000
    local sig = 0
    for i = 0, 7 do
        sig = (sig * 31 + u16(b0 + i * 8) + u16(b0 + i * 8 + 4)) % 0x7fffffff
    end
    if dumped[scene] == sig then return end
    dumped[scene] = sig
    local b = CELL_BASE + scene * 0x2000
    local t = {}
    for i = 0, 23 do
        t[#t+1] = string.format("%d:%d:%d:%d", u16(b+i*8), u16(b+i*8+2),
                                u16(b+i*8+4), u16(b+i*8+6))
    end
    out:write(string.format("CELLS f%d scene=%d %s\n", frame, scene,
                            table.concat(t, " ")))
    local ab = u32(ANIM_PTR + scene * 4)
    if ab >= 0x80000000 then
        local a = {}
        for i = 0, 15 do
            local o = ab + i * 0x20
            a[#a+1] = string.format("%d:%d:%d:%d", s16(o), s16(o+2), s16(o+8), s16(o+10))
        end
        out:write(string.format("ANIMS f%d scene=%d %s\n", frame, scene,
                                table.concat(a, " ")))
    end
    out:flush()
end

local function tick()
    frame = frame + 1
    if not checked then
        if u32(OPTABLE) == 0x80044dbc then checked = true end
        return
    end
    if frame % 15 ~= 0 then return end
    local head = u32(LIST_HEAD)
    if head == 0 or head < 0x80000000 then return end
    local n, p, rows = 0, head, {}
    while p ~= 0 and p >= 0x80000000 and n < 128 do
        local scene = s16(p+0x08)
        fingerprint(scene, frame)
        rows[#rows+1] = string.format("%d/%d/%d/%d/%d/%d/%d/%d/%d/%x",
            scene, s16(p+0x0a), s16(p+0x0e), s16(p+0x10),
            s16(p+0x12), s16(p+0x14), s16(p+0x16), s16(p+0x1a),
            s16(p+0x1e), u16(p+0x24))
        p = u32(p); n = n + 1
    end
    if n > 0 then
        out:write(string.format("F %d %d %s\n", frame, n, table.concat(rows, " ")))
        out:flush()
    end
end
emu.register_frame_done(tick, "probe")
print("probe.lua armed")
