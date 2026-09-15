-- Read the BACKGROUND CHANGE SCHEDULES out of the running machine.
--
-- Every song carries either one authored scene path or a SCHEDULE: a list the
-- engine walks as the measure counter climbs, replacing the background each
-- time it passes an entry (FUN_80079ed0). 274 of the 312 song-table entries
-- have one, and they live at 0x801089ac..0x8010cf84 - just past the end of the
-- 1 MiB RAM dump everything else was reverse-engineered from, which is why
-- nothing knew they existed.
local mem = manager.machine.devices[":maincpu"].spaces["program"]
local FROM, TO = 0x80108000, 0x8010d000
local OPTABLE = 0x800e560c
local out = io.open(os.getenv("PROBE_OUT") or "/tmp/bm3sched.bin", "wb")
local done, frame = false, 0

emu.register_frame_done(function()
    frame = frame + 1
    if done then return end
    if mem:read_u32(OPTABLE) ~= 0x80044dbc then return end   -- not unpacked yet
    -- WAIT UNTIL A SONG IS ACTUALLY PLAYING. The region is empty at boot: the
    -- schedules are loaded with the song, not built into the executable, which
    -- is the other reason nothing knew they were there.
    if frame < tonumber(os.getenv("DUMP_AT") or "30000") then return end
    local t = {}
    for a = FROM, TO - 1 do
        t[#t+1] = string.char(mem:read_u8(a))
        if #t > 4096 then out:write(table.concat(t)); t = {} end
    end
    out:write(table.concat(t))
    out:close()
    done = true
    print(string.format("dumped %#x..%#x at frame %d", FROM, TO, frame))
    manager.machine:exit()
end, "dump")
print("dumpsched.lua armed")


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
