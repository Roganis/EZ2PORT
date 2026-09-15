-- Play the machine AND read its background engine, in one run.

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


-- ==== the coin slot ====

-- Coin up PROPERLY and start a song.
--
-- Five runs sat on the option panel because the machine was never in credit:
-- the screen says "1P PLAY 2 coin(s)", and one coin buys nothing. Insert
-- several, with a gap between them so each is counted as a separate coin, and
-- only then press Start.
local S = {
    coin_at  = tonumber(os.getenv("COIN_AT")   or "2400"),
    coins    = tonumber(os.getenv("COINS")     or "6"),
    coin_gap = tonumber(os.getenv("COIN_GAP")  or "30"),
    stop_at  = tonumber(os.getenv("STOP_AT")   or "72000"),
    shot_from  = tonumber(os.getenv("SHOT_FROM")  or "3000"),
    shot_every = tonumber(os.getenv("SHOT_EVERY") or "180"),
}
local mach, frame, F, held = manager.machine, 0, nil, {}
local coins_in = 0

local function press(name, n)
    if F == nil then
        F = {}
        for _, p in pairs(mach.ioport.ports) do
            for nm, f in pairs(p.fields) do F[nm] = f end
        end
    end
    if F[name] then F[name]:set_value(1); held[name] = frame + (n or 8) end
end

emu.register_frame_done(function()
    frame = frame + 1
    for nm, u in pairs(held) do
        if frame >= u then F[nm]:set_value(0); held[nm] = nil end
    end
    if frame >= S.coin_at and coins_in < S.coins and
       (frame - S.coin_at) % S.coin_gap == 0 then
        press("Coin 1", 8)
        coins_in = coins_in + 1
    end
    local after = S.coin_at + S.coins * S.coin_gap + 120
    if frame > after and frame % 240 == 0 then
        press("1 Player Start", 12)
    end
    if frame >= S.shot_from and frame % S.shot_every == 0 then
        mach.video:snapshot()
    end
    if frame >= S.stop_at then mach:exit() end
end, "play")
print("play.lua: " .. S.coins .. " coins from frame " .. S.coin_at)
