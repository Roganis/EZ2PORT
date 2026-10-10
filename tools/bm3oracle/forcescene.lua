-- Make the real game play ONE CHOSEN background, and photograph it.
--
--   FORCE_SCENE=KANBAN tools/bm3oracle/run.sh forcescene
--
-- The arcade picks a song's backgrounds itself - a schedule of changes, each
-- resolved by FUN_80079b04 from the 123-entry pool at 0x8007a85c or named in
-- the schedule record - so there is no menu that shows a given scene. This
-- rewrites the picker the moment the program is unpacked, before anything has
-- called it, to `return <that scene's path>`: every background the first song
-- loads is then the one under test, played by the real engine and drawn by
-- the real GPU. The pool's path pointers are redirected too, in case the
-- recompiler kept an old copy of the function.
--
-- FORCE_SCENE is matched against the pool's own strings ("/MEM/KANBAN/..."),
-- so only pool scenes can be forced. Start alone plays the tutorial song,
-- whose own scene is replaced too. Each snapshot is logged with the frame
-- and the measure counter (0x80103674, BM3-BGA.md 8.3) to PROBE_OUT.
local mem   = manager.machine.devices[":maincpu"].spaces["program"]
local mach  = manager.machine
local OPTABLE, PICK, POOL, COUNT = 0x800e560c, 0x80079b04, 0x8007a85c, 0x80103674
local SONGS = 0x8006c298            -- the song table's first title pointer
local want  = os.getenv("FORCE_SCENE") or ""
local log   = io.open(os.getenv("PROBE_OUT") or "/tmp/forcescene.txt", "w")
local S = {
    coin_at    = tonumber(os.getenv("COIN_AT")    or "2400"),
    shot_from  = tonumber(os.getenv("SHOT_FROM")  or "20000"),
    shot_every = tonumber(os.getenv("SHOT_EVERY") or "120"),
    stop_at    = tonumber(os.getenv("STOP_AT")    or "40000"),
}
local frame, patched, F, held, coins_in = 0, false, nil, {}, 0

local function say(fmt, ...)
    local s = string.format(fmt, ...)
    print(s)
    log:write(s .. "\n")
    log:flush()
end

local function cstr(a)
    local t = {}
    for i = 0, 63 do
        local c = mem:read_u8(a + i)
        if c == 0 then break end
        t[#t + 1] = string.char(c)
    end
    return table.concat(t)
end

local function patch()
    local target
    for i = 0, 122 do
        local p = mem:read_u32(POOL + 8 * i)
        if cstr(p):find("/" .. want .. "/", 1, true) then target = p break end
    end
    if not target then
        say("FORCE_SCENE %q is not in the pool - nothing patched", want)
        return
    end
    -- lis r3,hi ; ori r3,r3,lo ; blr
    mem:write_u32(PICK + 0, 0x3c600000 | (target >> 16))
    mem:write_u32(PICK + 4, 0x60630000 | (target & 0xffff))
    mem:write_u32(PICK + 8, 0x4e800020)
    for i = 0, 122 do mem:write_u32(POOL + 8 * i, target) end
    -- AND THE SONG START LANDS ON: Start alone picks entry 1, the tutorial
    -- Instant Love, which names its own scene (BG/DJKONAMI) in the song table
    -- (record + 0x20, bm3.py TABLE_BASE) and never asks the picker.
    for n = 1, 2 do mem:write_u32(SONGS - 8 + n * 0x3c + 0x20, target) end
    say("frame %d: picker returns %#x %s", frame, target, cstr(target))
end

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
    if not patched and mem:read_u32(OPTABLE) == 0x80044dbc then
        patched = true
        patch()
    end
    -- TWO COINS PER PLAY (README.md), counted one at a time, then Start
    -- every few seconds until a song is running.
    if frame >= S.coin_at and coins_in < 6 and (frame - S.coin_at) % 30 == 0 then
        press("Coin 1", 8)
        coins_in = coins_in + 1
    end
    if frame > S.coin_at + 300 and frame % 240 == 0 then
        press("1 Player Start", 12)
    end
    if frame >= S.shot_from and frame % S.shot_every == 0 then
        mach.video:snapshot()
        say("shot frame %d measure %d", frame, mem:read_i16(COUNT))
    end
    if frame >= S.stop_at then
        log:close()
        mach:exit()
    end
end, "forcescene")
print("forcescene.lua: forcing " .. want)
