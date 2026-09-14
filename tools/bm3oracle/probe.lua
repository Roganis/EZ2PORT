-- As probe.lua, and also fingerprint the LOADED SCENE so it can be matched to
-- a file on the disc. The cell table is the fingerprint: a list of rectangles
-- that is effectively unique per scene, and the engine keeps a decoded copy at
-- `cell base + scene * 0x2000`.
local mem = manager.machine.devices[":maincpu"].spaces["program"]
local OPTABLE, LIST_HEAD, SCENE_ID = 0x800e560c, 0x801000cc, 0x802566dc
local CELL_BASE = 0x80118690
local out = io.open(os.getenv("PROBE_OUT") or "/tmp/bm3probe2.txt", "w")
local checked, frame = false, 0
local dumped = {}

local function u32(a) return mem:read_u32(a) end
local function u16(a) return mem:read_u16(a) end
local function s16(a) local v = mem:read_u16(a); if v >= 0x8000 then v = v - 0x10000 end; return v end

local function fingerprint(scene)
    if dumped[scene] then return end
    dumped[scene] = true
    local b = CELL_BASE + scene * 0x2000
    local t = {}
    for i = 0, 23 do
        t[#t+1] = string.format("%d:%d:%d:%d", u16(b+i*8), u16(b+i*8+2),
                                u16(b+i*8+4), u16(b+i*8+6))
    end
    out:write(string.format("CELLS scene=%d %s\n", scene, table.concat(t, " ")))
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
        fingerprint(scene)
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
